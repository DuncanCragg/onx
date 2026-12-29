/*
 * Assumptions:
 *
 *   - radio_read()/radio_write()/radio_sleep()/radio_wake()/radio_loop() are
 *     all called from the one main context, never from an interrupt.
 *
 * On-air protocol:
 *
 *   - Nordic proprietary 1 Mbit/s mode, 8-bit LENGTH field, payload <= 252.
 *   - Address BASE0 + PREFIX0.AP0, logical address zero.
 *   - 16-bit CRC, whitening enabled.
 *   - radio_write() frames via chunkbuf (checksum + newline delimiter),
 *     radio_read() validates/removes that framing.
 *
 * Concurrency model:
 *
 *   - Only the RADIO interrupt and the main context touch driver state, the
 *     two chunkbufs and the RADIO registers. Main takes the "lock" by masking
 *     just RADIO_IRQn (not PRIMASK), so other interrupts such as USB are never
 *     delayed. The RADIO ISR runs at higher priority than main and so needs no
 *     lock of its own.
 *
 *   - radio_read() and radio_available() take no lock. radio_read_buf has
 *     exactly one producer (the ISR) and one consumer (main), and chunkbuf is
 *     safe in that arrangement: the producer only writes into free space,
 *     the consumer only frees space, and each index has a single writer.
 *     Taking the lock there would mask RADIO for the ~100us+ it takes to scan
 *     and copy a frame, during which END events (and so RX re-arming) wait.
 *     radio_write_buf is the other way round (main produces, ISR consumes)
 *     and is lock-free too: radio_write() appends unmasked, and takes the lock
 *     only for the state decision afterwards.
 *
 *   - The ISR never calls application code; callbacks and logging happen
 *     in radio_loop().
 *
 *   - "_locked" functions below must be called with the lock held, or from
 *     the RADIO ISR.
 */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include <nrf.h>

#include <onx/time.h>
#include <onx/log.h>
#include <lib/chunkbuf.h>
#include <onx/channels.h>

#include <onx/radio.h>

#define RADIO_READ_BUFFER_SIZE       2048u
#define RADIO_WRITE_BUFFER_SIZE      2048u

#define RADIO_TXPOWER                RADIO_TXPOWER_TXPOWER_0dBm
#define RADIO_FREQUENCY              7u       /* 2407 MHz */
#define RADIO_BASE_ADDRESS           0x75626974u
#define RADIO_DEFAULT_GROUP          0u
#define RADIO_MAX_PACKET_SIZE        252u /* <= 255 */
#define RADIO_PACKET_BUFFER_SIZE     ((1u + RADIO_MAX_PACKET_SIZE + 3u) & ~3u)

#define RADIO_RX_SHORTS              (RADIO_SHORTS_READY_START_Msk | \
                                      RADIO_SHORTS_ADDRESS_RSSISTART_Msk)
#define RADIO_TX_SHORTS              RADIO_SHORTS_READY_START_Msk
#define RADIO_IRQ_PRIORITY           3u

#define RADIO_NL_DELIM               '\n'

#define RADIO_SPIN_LIMIT             200000u  /* bound on every busy-wait */
#define RADIO_CALLBACKS_PER_LOOP     32u      /* recv_cb calls per radio_loop() */
#define RADIO_WATCHDOG_MS            100u     /* 0 disables the watchdog */

/* A write waits for an incoming message to finish rather than talking over it.
   A full-length packet is one fragment of a longer message and the sender
   follows up within ~0.1ms, so after one we wait for the air to be quiet this
   long (the ms clock makes it 1-2ms)... */
#define RADIO_QUIET_MS               2u
/* ...but never defer a write longer than this. */
#define RADIO_HOLD_MAX_MS            30u

typedef enum {
    RADIO_STATE_UNINITIALISED = 0,
    RADIO_STATE_RX,
    RADIO_STATE_TX,
    RADIO_STATE_SWITCH_TO_TX,
    RADIO_STATE_SWITCH_TO_RX,
    RADIO_STATE_SWITCH_TO_SLEEP,
    RADIO_STATE_SLEEP
} radio_state_t;

/* EasyDMA buffers must reside in Data RAM and are word-aligned. */
static uint8_t rx_packet_buffer[2][RADIO_PACKET_BUFFER_SIZE] __attribute__((aligned(4)));
static volatile uint8_t rx_cur = 0; /* the buffer the radio is (or will next be) receiving into */
static uint8_t tx_packet_buffer[RADIO_PACKET_BUFFER_SIZE] __attribute__((aligned(4)));

static chunkbuf *radio_read_buf = NULL;
static chunkbuf *radio_write_buf = NULL;

static channel_recv_cb recv_cb = NULL;

static volatile bool initialised = false;
static volatile bool sleeping = false;
static volatile radio_state_t radio_state = RADIO_STATE_UNINITIALISED;
static volatile int8_t last_rssi = -127;

/* True while a DISABLE that interrupted RX is in flight: an END that is still
   pending then belongs to a complete received packet, not to the old mode. */
static volatile bool disabling_from_rx = false;

/* radio_write() found a packet part-way through being received and chose to let
   it finish: the ISR switches to TX once its END arrives. */
static volatile bool tx_deferred = false;

/* The ISR notes whether more of the same message is likely to follow the packet
   it just received (full length, or corrupted) and counts RX packets; main uses
   them to decide how long to hold off transmitting. */
static volatile bool     rx_cont_likely = false;
static volatile uint16_t rx_end_count = 0;
static uint16_t seen_end_count = 0;   /* main only */
static uint32_t quiet_since_ms = 0;   /* main only */
static uint32_t defer_since_ms = 0;   /* main only */

/* Packets stored by the ISR that radio_loop() hasn't yet announced. */
static volatile uint16_t rx_packets_pending = 0;

/* Diagnostics: counted in the ISR, reported from radio_loop(). */
static volatile uint16_t rx_dropped_full = 0;
static volatile uint16_t rx_dropped_bad = 0;
static volatile uint16_t radio_watchdog_resets = 0;

/* Bumped on every interrupt and state change, for the watchdog. */
static volatile uint32_t radio_progress = 0;

/* ------------------------------------------------------------------------ */
/* Locking: mask RADIO_IRQn only. Returns whether it was enabled beforehand. */

static inline uint32_t radio_lock(void)
{
    uint32_t was_enabled =
        (NVIC->ISER[(uint32_t)RADIO_IRQn >> 5] >> ((uint32_t)RADIO_IRQn & 31u)) & 1u;
    NVIC_DisableIRQ(RADIO_IRQn);
    __DSB();
    __ISB();
    return was_enabled;
}

static inline void radio_unlock(uint32_t was_enabled)
{
    if (was_enabled){
        NVIC_EnableIRQ(RADIO_IRQn);
    }
}

static inline void radio_set_state(radio_state_t s)
{
    radio_state = s;
    radio_progress++;
}

static inline void radio_clear_rx_events(void)
{
    NRF_RADIO->EVENTS_END = 0;
    NRF_RADIO->EVENTS_READY = 0;
    NRF_RADIO->EVENTS_RSSIEND = 0;
    NRF_RADIO->EVENTS_ADDRESS = 0;
    NRF_RADIO->EVENTS_PAYLOAD = 0;
}

/*
 * True if a packet is part-way through being received: its address has matched
 * (so it's one of ours) but END hasn't happened yet. Lock held, or ISR. Doesn't
 * see a packet whose preamble/address is still arriving (~50us window).
 */
static inline bool radio_rx_in_flight(void)
{
    return NRF_RADIO->EVENTS_ADDRESS && !NRF_RADIO->EVENTS_END;
}

/* Main context, lock held: note when we first see that RX has received a packet */
static void radio_note_rx_end(void)
{
    if (rx_end_count != seen_end_count) {
        seen_end_count = rx_end_count;
        quiet_since_ms = time_ms();
    }
}

/* Main context, lock held: was the last packet probably not the end of its
   message, and has the air not yet been quiet for long enough to be sure? */
static bool radio_continuation_expected(void)
{
    radio_note_rx_end();
    return rx_cont_likely && (uint32_t)(time_ms() - quiet_since_ms) < RADIO_QUIET_MS;
}

/* ------------------------------------------------------------------------ */
/* State machine helpers (lock held, or in the ISR) */

/* Only while RADIO is disabled or in TXIDLE. */
static bool radio_load_tx_packet_locked(void)
{
    int16_t len;

    if (!radio_write_buf){
        return false;
    }

    len = chunkbuf_read(radio_write_buf,
                        (char *)(tx_packet_buffer + 1),
                        RADIO_MAX_PACKET_SIZE,
                        -1);

    if (len <= 0){
        return false;
    }

    tx_packet_buffer[0] = (uint8_t)len;
    NRF_RADIO->PACKETPTR = (uint32_t)(uintptr_t)tx_packet_buffer;
    return true;
}

/* Only when RADIO is disabled. */
static void radio_start_rx_locked(void)
{
    radio_clear_rx_events();
    rx_cont_likely = false;
    NRF_RADIO->PACKETPTR = (uint32_t)(uintptr_t)rx_packet_buffer[rx_cur];
    NRF_RADIO->SHORTS = RADIO_RX_SHORTS;
    radio_set_state(RADIO_STATE_RX);
    __DMB();
    NRF_RADIO->TASKS_RXEN = 1;
}

/* Only when RADIO is disabled. */
static bool radio_start_tx_locked(void)
{
    if (!radio_load_tx_packet_locked()){
        return false;
    }

    radio_clear_rx_events();
    NRF_RADIO->SHORTS = RADIO_TX_SHORTS;
    radio_set_state(RADIO_STATE_TX);
    __DMB();
    NRF_RADIO->TASKS_TXEN = 1;
    return true;
}

/*
 * After EVENTS_DISABLED, or when waking from SLEEP. A queued packet takes
 * precedence over RX. If sleep was requested while a TX transition was already
 * underway, that TX is allowed to drain; a write while asleep clears
 * "sleeping" anyway.
 */
static void radio_resume_from_disabled_locked(bool finish_requested_tx)
{
    bool have_tx = false;

    if (!sleeping || finish_requested_tx){
        have_tx = radio_start_tx_locked();
    }

    if (have_tx){
        return;
    }

    if (sleeping) {
        NRF_RADIO->SHORTS = 0;
        radio_set_state(RADIO_STATE_SLEEP);
        return;
    }

    radio_start_rx_locked();
}

/*
 * Ask the radio to disable. Deliberately does NOT clear EVENTS_END: if we are
 * leaving RX, a pending END can be a complete packet that the ISR hasn't had a
 * chance to read yet (it may be waiting on our lock). The ISR sees
 * disabling_from_rx and still processes it.
 */
static void radio_request_disable_locked(radio_state_t next_state)
{
    disabling_from_rx = (radio_state == RADIO_STATE_RX);
    tx_deferred = false;
    radio_set_state(next_state);
    NRF_RADIO->SHORTS = 0;
    NRF_RADIO->EVENTS_DISABLED = 0;
    NRF_RADIO->TASKS_DISABLE = 1;
}

/* Main context, lock held: if a write is waiting for RX to go quiet, and it
   has (or has waited long enough), switch to TX. */
static void radio_release_deferred_tx_locked(void)
{
    if (!tx_deferred || radio_state != RADIO_STATE_RX){
        return;
    }
    if (radio_rx_in_flight()){
        return;
    }
    if (radio_continuation_expected() &&
        (uint32_t)(time_ms() - defer_since_ms) < RADIO_HOLD_MAX_MS){
        return;
    }
    radio_request_disable_locked(RADIO_STATE_SWITCH_TO_TX);
}

/*
 * Last resort if the state machine stops making progress. Waits on the STATE
 * register rather than EVENTS_DISABLED, so it also works if the radio was
 * already disabled. Returns false, changing nothing else, if the radio won't
 * disable: starting RX/TX on a radio that hasn't stopped would be worse than
 * doing nothing, and the watchdog simply tries again next period.
 */
static bool radio_recover_locked(void)
{
    uint32_t i;

    NRF_RADIO->SHORTS = 0;
    NRF_RADIO->EVENTS_DISABLED = 0;
    NRF_RADIO->TASKS_DISABLE = 1;
    for (i = 0; i < RADIO_SPIN_LIMIT &&
                (NRF_RADIO->STATE & RADIO_STATE_STATE_Msk) != RADIO_STATE_STATE_Disabled; i++) {
    }
    if ((NRF_RADIO->STATE & RADIO_STATE_STATE_Msk) != RADIO_STATE_STATE_Disabled){
        return false;
    }

    NRF_RADIO->EVENTS_DISABLED = 0;
    NRF_RADIO->EVENTS_END = 0;
    disabling_from_rx = false;
    tx_deferred = false;
    radio_watchdog_resets++;
    radio_resume_from_disabled_locked(false);
    return true;
}

/*
 * A packet has been received into rx_packet_buffer[rx_cur] (END is set). ISR only.
 *
 * With rearm set (the normal RX case) the radio is restarted FIRST, into the
 * other buffer, and only then is the packet copied out. Re-arming after the
 * copy leaves the radio deaf for the 50-100us that copying 252 bytes takes,
 * which is about the gap the sender leaves between the packets of a long
 * message, so the second packet could be missed.
 */
static void radio_rx_packet_done(bool rearm)
{
    const uint8_t *done = rx_packet_buffer[rx_cur];
    bool crc_ok;
    uint16_t len;

    NRF_RADIO->EVENTS_END = 0;
    __DMB(); /* read the EasyDMA'd bytes only after END was observed */

    /* Read everything the next packet will overwrite before re-arming */
    crc_ok = (NRF_RADIO->CRCSTATUS & 1u) != 0;
    len = done[0];

    if (NRF_RADIO->EVENTS_RSSIEND) {
        NRF_RADIO->EVENTS_RSSIEND = 0;
        last_rssi = (int8_t)-(int16_t)NRF_RADIO->RSSISAMPLE;
        // REVISIT: "last" in what sense? what if RSSIEND doesn't?
    }

    if (rearm) {
        NRF_RADIO->EVENTS_ADDRESS = 0;
        NRF_RADIO->EVENTS_PAYLOAD = 0;
        rx_cur ^= 1u;
        NRF_RADIO->PACKETPTR = (uint32_t)(uintptr_t)rx_packet_buffer[rx_cur];
        __DMB();
        NRF_RADIO->TASKS_START = 1;
    }

    if (!crc_ok || !len || len > RADIO_MAX_PACKET_SIZE) {
        rx_dropped_bad++;
    }
    else if (!chunkbuf_writable(radio_read_buf, len, -1)) {
        rx_dropped_full++;
    }
    else {
        chunkbuf_write(radio_read_buf, (char *)(done + 1), len, -1);
        if (rx_packets_pending < 0xFFFFu){
            rx_packets_pending++;
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Public API */

bool radio_init(channel_recv_cb cb)
{
    uint32_t irq;

    recv_cb = cb;

    if (initialised){
        return true;
    }

    radio_read_buf = chunkbuf_new(RADIO_READ_BUFFER_SIZE, true);
    if (!radio_read_buf){
        return false;
    }

    radio_write_buf = chunkbuf_new(RADIO_WRITE_BUFFER_SIZE, true);
    if (!radio_write_buf) {
        chunkbuf_free(radio_read_buf);
        radio_read_buf = NULL;
        return false;
    }

    /* This driver requires exclusive ownership of RADIO. */
    NRF_RADIO->POWER = 1;
    NRF_RADIO->INTENCLR = 0xFFFFFFFFu;
    NRF_RADIO->SHORTS = 0;

    NRF_RADIO->MODECNF0 =
        (RADIO_MODECNF0_DTX_B0 << RADIO_MODECNF0_DTX_Pos) |
        (RADIO_MODECNF0_RU_Fast << RADIO_MODECNF0_RU_Pos);

    NRF_RADIO->TXPOWER = RADIO_TXPOWER;
    NRF_RADIO->FREQUENCY = RADIO_FREQUENCY;
    NRF_RADIO->MODE = RADIO_MODE_MODE_Nrf_1Mbit;

    NRF_RADIO->BASE0 = RADIO_BASE_ADDRESS;
    NRF_RADIO->PREFIX0 = RADIO_DEFAULT_GROUP;
    NRF_RADIO->TXADDRESS = 0;
    NRF_RADIO->RXADDRESSES = 1u;

    NRF_RADIO->PCNF0 =
        (RADIO_PCNF0_PLEN_8bit << RADIO_PCNF0_PLEN_Pos) |
        (8u << RADIO_PCNF0_LFLEN_Pos) |
        (0u << RADIO_PCNF0_S0LEN_Pos) |
        (0u << RADIO_PCNF0_S1LEN_Pos);

    NRF_RADIO->PCNF1 =
        (RADIO_MAX_PACKET_SIZE << RADIO_PCNF1_MAXLEN_Pos) |
        (0u << RADIO_PCNF1_STATLEN_Pos) |
        (4u << RADIO_PCNF1_BALEN_Pos) |
        (RADIO_PCNF1_ENDIAN_Little << RADIO_PCNF1_ENDIAN_Pos) |
        (RADIO_PCNF1_WHITEEN_Enabled << RADIO_PCNF1_WHITEEN_Pos);

    /* Preserve the original configuration: CRC covers address and payload. */
    NRF_RADIO->CRCCNF =
        (RADIO_CRCCNF_SKIPADDR_Include << RADIO_CRCCNF_SKIPADDR_Pos) |
        (RADIO_CRCCNF_LEN_Two << RADIO_CRCCNF_LEN_Pos);
    NRF_RADIO->CRCINIT = 0xFFFFu;
    NRF_RADIO->CRCPOLY = 0x11021u;
    NRF_RADIO->DATAWHITEIV = 0x18u;

    NRF_RADIO->EVENTS_DISABLED = 0;

    /* END handles packets; DISABLED completes asynchronous mode changes. */
    NRF_RADIO->INTENSET = RADIO_INTENSET_END_Msk |
                          RADIO_INTENSET_DISABLED_Msk;

    NVIC_SetPriority(RADIO_IRQn, RADIO_IRQ_PRIORITY);
    NVIC_ClearPendingIRQ(RADIO_IRQn);

    irq = radio_lock(); /* IRQ isn't enabled yet, so unlock leaves it that way */
    sleeping = false;
    rx_packets_pending = 0;
    last_rssi = -127;
    disabling_from_rx = false;
    radio_start_rx_locked();
    radio_unlock(irq);

    NVIC_EnableIRQ(RADIO_IRQn);

    /* Wait for RX ramp-up (not for a packet), but don't hang if it never comes. */
    for (uint32_t i = 0; i < RADIO_SPIN_LIMIT && !NRF_RADIO->EVENTS_READY; i++) {
    }
    if (!NRF_RADIO->EVENTS_READY) {
        /* Undo everything. POWER = 0 resets the peripheral (stops it, clears its
           events, interrupts, shorts and config), so a later radio_init() starts
           clean. HFCLK is left running: USB shares it. */
        NVIC_DisableIRQ(RADIO_IRQn);
        NRF_RADIO->POWER = 0;
        NVIC_ClearPendingIRQ(RADIO_IRQn);
        radio_set_state(RADIO_STATE_UNINITIALISED);
        chunkbuf_free(radio_read_buf);
        radio_read_buf = NULL;
        chunkbuf_free(radio_write_buf);
        radio_write_buf = NULL;
        return false;
    }
    NRF_RADIO->EVENTS_READY = 0;

    initialised = true;

    if (recv_cb){
        recv_cb(true, "radio");
    }

    return true;
}

/*
 * Call regularly from the application's main loop. The only place receive
 * callbacks are dispatched and diagnostics are logged. recv_cb is called once
 * per received packet, as the original ISR-based driver did, so a handler that
 * reads one frame per call still keeps up.
 */
void radio_loop(void)
{
    static uint16_t seen_full = 0, seen_bad = 0;
    static uint32_t seen_at = 0;

    uint32_t irq;
    uint16_t n, full, bad;
    channel_recv_cb cb;
    bool watchdog_fired = false, watchdog_failed = false;

    if (!initialised){
        return;
    }

    irq = radio_lock();

    n = rx_packets_pending;
    if (n > RADIO_CALLBACKS_PER_LOOP){
        n = RADIO_CALLBACKS_PER_LOOP;
    }
    rx_packets_pending = (uint16_t)(rx_packets_pending - n);

    cb = recv_cb;
    full = rx_dropped_full;
    bad = rx_dropped_bad;

#if RADIO_WATCHDOG_MS
    {
        static uint32_t wd_progress = 0, wd_since = 0;
        uint32_t now = time_ms();

        /* RX and SLEEP can legitimately sit idle; everything else must keep moving */
        if (radio_progress != wd_progress ||
            (radio_state == RADIO_STATE_RX && !tx_deferred) ||
            radio_state == RADIO_STATE_SLEEP) {
            wd_progress = radio_progress;
            wd_since = now;
        }
        else if (now - wd_since > RADIO_WATCHDOG_MS) {
            if (radio_recover_locked()){
                watchdog_fired = true;
            }
            else{
                watchdog_failed = true;
            }
            wd_progress = radio_progress;
            wd_since = now;
        }
    }
#endif

    radio_note_rx_end();
    radio_release_deferred_tx_locked();

    radio_unlock(irq);

    if (cb) {
        while (n--)
            cb(false, "radio");
    }

    if ((full != seen_full || bad != seen_bad) && time_ms() - seen_at >= 1000u) {
        log_write("radio: dropped %u (read buffer full), %u (bad crc/length)\n",
                  (unsigned)(uint16_t)(full - seen_full),
                  (unsigned)(uint16_t)(bad - seen_bad));
        seen_full = full;
        seen_bad = bad;
        seen_at = time_ms();
    }

    if (watchdog_fired){
        log_write("radio: watchdog restarted the radio\n");
    }
    if (watchdog_failed){
        log_write("radio: watchdog could not disable the radio, will retry\n");
    }
}

int16_t radio_read(char *buf, uint16_t len)
{
    uint16_t readable;
    int16_t result;

    if (!initialised || !buf || !len){
        return 0;
    }

    /* No lock, see the concurrency notes at the top. */
    readable = chunkbuf_readable(radio_read_buf, RADIO_NL_DELIM);

    if (!readable){
        return 0;
    }

    /* readable includes the checksum byte and the delimiter(s), all of which
       chunkbuf_read() writes into buf (as zeroes), so buf must hold them all. */
    if (readable > len) {
        log_flash(1, 0, 0);
        log_write("radio_read: frame needs %u bytes of buffer, supplied %u\n",
                  (unsigned)readable, (unsigned)len);
        return 0;
    }

    result = chunkbuf_read(radio_read_buf, buf, len, RADIO_NL_DELIM);

    /* 0 means "nothing to read" to callers, so an empty frame comes back as -1;
       negative CHUNKBUF_ERR_* codes (eg. checksum failed) pass through */
    return result ? result : -1;
}

uint16_t radio_write(char *band, char *buf, uint16_t len)
{
    uint32_t irq;

    (void)band; /* Reserved for future channel/band selection. */

    if (!initialised || !buf || !len ||
        len > (RADIO_WRITE_BUFFER_SIZE - 3u)){
        return 0;
    }

    /*
     * Append to the queue WITHOUT masking RADIO: copying a few hundred bytes
     * takes 50-100us, and an END landing in that window would have its re-arm
     * delayed past the sender's next packet. This is safe because main is the
     * only producer of radio_write_buf and the ISR the only consumer (see the
     * concurrency notes at the top).
     */
    if (!chunkbuf_writable(radio_write_buf, len, RADIO_NL_DELIM)) {
        log_flash(1, 0, 0);
        return 0;
    }
    chunkbuf_write(radio_write_buf, buf, len, RADIO_NL_DELIM);

    /* The state decision does need the lock. */
    irq = radio_lock();

    sleeping = false; /* A write implicitly wakes the radio. */

    switch (radio_state) {
        case RADIO_STATE_RX:
            if (radio_rx_in_flight() || radio_continuation_expected()) {
                /* Be polite: wait for the packet being received to finish and,
                   if it was a full-length fragment, for the rest of its message.
                   The ISR (after a short packet) or radio_loop() (once the air
                   has been quiet, or after RADIO_HOLD_MAX_MS) switches to TX. */
                if (!tx_deferred) {
                    tx_deferred = true;
                    defer_since_ms = time_ms();
                }
            }
            else {
                /* Idle (or END already pending, which the ISR still keeps):
                   switch asynchronously to TX. */
                radio_request_disable_locked(RADIO_STATE_SWITCH_TO_TX);
            }
            break;

        case RADIO_STATE_SLEEP:
            /* Already disabled: start TX directly without waiting for an event. */
            if (!radio_start_tx_locked()){
                radio_start_rx_locked();
            }
            break;

        case RADIO_STATE_TX:
        case RADIO_STATE_SWITCH_TO_TX:
        case RADIO_STATE_SWITCH_TO_RX:
        case RADIO_STATE_SWITCH_TO_SLEEP:
            /* The current transfer/disable event will pick up the queued data. */
            break;

        case RADIO_STATE_UNINITIALISED:
        default:
            break;
    }

    radio_unlock(irq);
    return len;
}

uint16_t radio_available(void)
{
    if (!initialised){
        return 0;
    }

    return chunkbuf_current_size(radio_read_buf); /* consumer side, no lock needed */
}

int8_t radio_last_rssi(void)
{
    return last_rssi;
}

void radio_sleep(void)
{
    uint32_t irq;

    if (!initialised){
        return;
    }

    irq = radio_lock();
    sleeping = true;

    if (radio_state == RADIO_STATE_RX){
        radio_request_disable_locked(RADIO_STATE_SWITCH_TO_SLEEP);
    }

    /* If transmitting, finish the queued stream, then enter DISABLED. */
    radio_unlock(irq);
}

void radio_wake(void)
{
    uint32_t irq;

    if (!initialised){
        return;
    }

    irq = radio_lock();
    if (sleeping) {
        sleeping = false;
        if (radio_state == RADIO_STATE_SLEEP) {
            if (!radio_start_tx_locked()){
                radio_start_rx_locked();
            }
        }
        /* If a DISABLE transition is underway, its ISR will resume operation. */
    }
    radio_unlock(irq);
}

/* ------------------------------------------------------------------------ */

void RADIO_IRQHandler(void)
{
    radio_progress++;

    if (NRF_RADIO->EVENTS_END) {
        radio_state_t st = radio_state;

        if (st == RADIO_STATE_RX) {
            /* Is more of this message likely to follow? A full-length packet is
               one fragment of a longer message; a corrupted one might have been.
               Look before re-arming, which flips to the other buffer. */
            bool more;

            __DMB();
            more = !(NRF_RADIO->CRCSTATUS & 1u) ||
                   rx_packet_buffer[rx_cur][0] >= RADIO_MAX_PACKET_SIZE;
            rx_cont_likely = more;
            rx_end_count++;

            radio_rx_packet_done(true); /* re-arms before it copies */

            if (tx_deferred && !more && !radio_rx_in_flight()) {
                /* A short packet ends a message, and nothing else is arriving:
                   it's our turn. (After a full-length one, radio_loop() releases
                   the write once the air has been quiet.) */
                radio_request_disable_locked(RADIO_STATE_SWITCH_TO_TX);
            }
        }
        else if (st == RADIO_STATE_TX) {
            NRF_RADIO->EVENTS_END = 0;

            if (radio_load_tx_packet_locked()) {
                __DMB();
                NRF_RADIO->TASKS_START = 1;
            }
            else {
                radio_request_disable_locked(sleeping ?
                    RADIO_STATE_SWITCH_TO_SLEEP : RADIO_STATE_SWITCH_TO_RX);
            }
        }
        else if (disabling_from_rx) {
            /* A packet completed just as RX was being stopped: keep it. */
            radio_rx_packet_done(false);
        }
        else {
            NRF_RADIO->EVENTS_END = 0; /* stale, from the mode being left */
        }
    }

    if (NRF_RADIO->EVENTS_DISABLED) {
        radio_state_t st = radio_state;

        NRF_RADIO->EVENTS_DISABLED = 0;

        /* END can land between the check above and here: don't lose it */
        if (disabling_from_rx && NRF_RADIO->EVENTS_END){
            radio_rx_packet_done(false);
        }
        disabling_from_rx = false;

        if (st == RADIO_STATE_SWITCH_TO_TX ||
            st == RADIO_STATE_SWITCH_TO_RX ||
            st == RADIO_STATE_SWITCH_TO_SLEEP) {
            radio_resume_from_disabled_locked(st == RADIO_STATE_SWITCH_TO_TX);
        }
    }

    /* Read back so the event clears have propagated before we return,
       otherwise the interrupt can re-enter spuriously. */
    (void)NRF_RADIO->EVENTS_DISABLED;
}



