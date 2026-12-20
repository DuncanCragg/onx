
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

#if defined(ESP_PLATFORM)
#include <esp_attr.h>
#define LOG_TIMER_IRAM_ATTR IRAM_ATTR
#else
#define LOG_TIMER_IRAM_ATTR
#endif

#include <sync-and-mem.h>

#include <lib/lib.h>
#include <onx/boot.h>
#include <onx/mem.h>
#include <onx/time.h>
#include <onx/log.h>
#include <onx/gpio.h>
#include <onx/user-io.h>
#include <onx/serial.h>

#include <onn.h>

extern bool log_arch_init();  // call down from onl/log.c
extern bool log_arch_loop();  // call down from onl/log.c
extern bool log_arch_connected();  // call down from onl/log.c
extern void log_arch_rtt_init();
extern void log_arch_rtt_log(const char *fmt, ...);
extern void log_arch_rtt_flush();

#define LOG_BUF_SIZE 2048
static volatile char log_buffer[LOG_BUF_SIZE];
static volatile list* saved_messages = 0;
       volatile list* g2d_log_buffer = 0;

static volatile bool initialised=false;

/* Formatting or buffering a log message in an ISR is not safe. Count such
   attempts here and report them later from log_loop(). */
static uint32_t irq_log_calls=0;
static uint32_t irq_log_calls_reported=0;
static uint32_t irq_mem_violations_reported=0;

static CRITICAL_SECTION cs;

static log_usb_cb the_log_usb_cb=0;

void log_set_usb_cb(log_usb_cb cb){
  the_log_usb_cb = cb;
}

static volatile char char_recvd=0;

void log_char_recvd(uint8_t ch) {
  char_recvd=ch;
  if(in_interrupt_context()) return;
  if(the_log_usb_cb){
    the_log_usb_cb(char_recvd);
    char_recvd=0;
  }
}

void log_init() {

  if(initialised) return;

  CRITICAL_SECTION_INIT(cs);

  if(!saved_messages) saved_messages = list_new();

  if(!log_arch_init()) return;

  if(log_to_rtt){
    log_arch_rtt_init();
  }

  if(log_to_g2d){
    g2d_log_buffer = list_new();
  }

  if(log_to_led){
    user_io_init(0);
    log_flash(0,1,0);
  }

  initialised=true;
}

#define LOG_EARLY_MS 800

#define FLUSH_TO_STD  1
#define FLUSH_TO_RTT  2
#define FLUSH_TO_G2D  3

static bool already_in_log_write = false;

// no logging in here obvs
static char* get_reason_to_save_logs(){
  if(!initialised)                        return "INI ";
  if(log_to_std && !log_arch_connected()) return "CON ";
//if(time_ms() < LOG_EARLY_MS)            return "ERL ";
  if(in_interrupt_context())              return "INT ";
  if(already_in_log_write)                return "LOG ";
  return 0;
}

static void flush_saved_messages(uint8_t to){

  if(get_reason_to_save_logs()) return;

  CRITICAL_SECTION_ENTER(cs);
  uint16_t ls=list_size(saved_messages);
  list* saved_messages_copy;
  if(ls){
    saved_messages_copy = list_copy(saved_messages);
    list_clear(saved_messages, false);
  }
  CRITICAL_SECTION_EXIT(cs);
  if(!ls) return;
  for(uint8_t i=1; i<=ls; i++){

    bool free_msg=true;
    char* msg = list_get_n(saved_messages_copy, i);

    if(to==FLUSH_TO_STD){
      if(i==1)  printf("+---- saved messages --------------\n");
      static bool within_line=false;
      if(!within_line) printf("| ");
      printf("%s", msg);
      if(i==ls) printf("+----------------------------------\n");
      within_line=!strchr(msg,'\n');
    }
    if(to==FLUSH_TO_RTT){
      if(i==1)  log_arch_rtt_log("+---- saved messages --------------");
      replace_char_in_place(msg, "\r\n", ' ');
      log_arch_rtt_log("| %s", msg);
      if(i==ls) log_arch_rtt_log("+----------------------------------");
      log_arch_rtt_flush();
    }
    if(to==FLUSH_TO_G2D){
      free_msg = !list_add(g2d_log_buffer, msg);
    }
    if(free_msg) free(msg);
  }
  list_free(saved_messages_copy, false);
}

_Pragma(__STRING(weak log_user_key_cb))

void log_user_key_cb() {
  log_write("log_user_key_cb()\n");
}

static void flash_loop(void);

bool log_loop() {

  if(in_interrupt_context()){
    __atomic_fetch_add(&irq_log_calls, 1u, __ATOMIC_RELAXED);
    return true;
  }
  if(!initialised) return true;

  uint32_t irq_logs=__atomic_load_n(&irq_log_calls, __ATOMIC_RELAXED);
  if(irq_logs!=irq_log_calls_reported){
    uint32_t dropped=irq_logs-irq_log_calls_reported;
    irq_log_calls_reported=irq_logs;
    log_write("log: suppressed %lu interrupt-context log call(s) (total %lu)\n",
              (unsigned long)dropped, (unsigned long)irq_logs);
  }

  uint32_t irq_mem=mem_irq_violations();
  if(irq_mem!=irq_mem_violations_reported){
    uint32_t violations=irq_mem-irq_mem_violations_reported;
    irq_mem_violations_reported=irq_mem;
    log_write("memory: rejected %lu interrupt-context heap operation(s) (total %lu)\n",
              (unsigned long)violations, (unsigned long)irq_mem);
  }

  /* Timer ISR only sets this flag; process it outside interrupt context. */
  flash_loop();

  if(!log_arch_loop()) return false;

  if(char_recvd){
    log_write(">%c<----------\n", char_recvd);
    if(char_recvd=='u') log_user_key_cb();
    if(char_recvd=='c') onn_show_cache();
    if(char_recvd=='n') onn_show_notify();
    if(char_recvd=='v') value_dump_small();
    if(char_recvd=='V') value_dump();
    if(char_recvd=='f') onn_persist_show();
    if(char_recvd=='F') onn_persist_wipe();
    if(char_recvd=='m') mem_show_allocated(true);
    if(char_recvd=='e') log_write("epoch time: %llds\n", time_es());
//  if(char_recvd=='p') gpio_show_power_status(); // PORT
    if(char_recvd=='r') boot_reset(false);
    if(char_recvd=='b') boot_reset(true);
    if(char_recvd=='*') log_flash(1,1,1);
    if(char_recvd=='h') log_write("u.ser key, object c.ache, n.otifies, Vv.alues, f.lash, F.ormat, m.em, e.poch, p.ower, r.eset, b.ootloader\n");
    char_recvd=0;
  }

  if(log_to_std) flush_saved_messages(FLUSH_TO_STD);
  if(log_to_rtt) flush_saved_messages(FLUSH_TO_RTT);
  if(log_to_g2d) flush_saved_messages(FLUSH_TO_G2D);

  return false;
}

#define LOGCHK if(r >= LOG_BUF_SIZE){ log_flash(1,0,0); return 0; }

static int16_t log_write_mode_main(uint8_t mode, char* file, uint32_t line, const char* fmt, va_list args);

int16_t log_write_mode(uint8_t mode, char* file, uint32_t line, const char* fmt, ...){

  /* Never format or buffer arbitrary messages in interrupt context.
     printf implementations may use allocator state internally. */
  if(in_interrupt_context()){
    __atomic_fetch_add(&irq_log_calls, 1u, __ATOMIC_RELAXED);
    return 0;
  }

  int16_t r=0;

  va_list args;
  va_start(args, fmt);

  bool fl=(mode==1 || mode==3);
#ifdef NARROW_LOGGING
  bool nw=(mode==2 || mode==3);
  if(!nw) { va_end(args); return 0; } // narrow down logging to only modes 2/3 REVISIT: have log levels
#endif

  char* save_reason=get_reason_to_save_logs();
  if(save_reason){
    static bool within_line=false;
    if(!within_line){
      r+=    snprintf(log_buffer+r, LOG_BUF_SIZE-r, save_reason);                                          LOGCHK
      r+=fl? snprintf(log_buffer+r, LOG_BUF_SIZE-r, "[%ld](%s:%ld) ", (uint32_t)time_ms(), file, line): 0; LOGCHK
    }
    r+=     vsnprintf(log_buffer+r, LOG_BUF_SIZE-r, fmt, args);                                            LOGCHK
    within_line=!strchr(log_buffer,'\n');
    char* msg=strdup(log_buffer);
    if(!saved_messages) saved_messages = list_new();
    CRITICAL_SECTION_ENTER(cs);
    if(!list_add(saved_messages, msg)) free(msg);
    CRITICAL_SECTION_EXIT(cs);
    return 0;
  }

  already_in_log_write = true;
  r = log_write_mode_main(mode, file, line, fmt, args);
  already_in_log_write = false;

  va_end(args);

  return r;
}

int16_t log_write_mode_main(uint8_t mode, char* file, uint32_t line, const char* fmt, va_list args){

  if(!initialised) return 0;

  bool fl=(mode==1 || mode==3);
#ifdef NARROW_LOGGING
  bool nw=(mode==2 || mode==3);
#endif

  if(log_to_std){
    flush_saved_messages(FLUSH_TO_STD);
    int16_t r=0;
    r+=fl? printf("[%ld](%s:%ld) ", (uint32_t)time_ms(), file, line): 0;
    r+=    vprintf(fmt, args);
  }
  if(log_to_g2d){
    flush_saved_messages(FLUSH_TO_G2D);
    int16_t r=0;
    r+=fl? snprintf(log_buffer+r, LOG_BUF_SIZE-r, "[%ld](%s:%ld) ", (uint32_t)time_ms(), file, line): 0; LOGCHK
    r+=   vsnprintf(log_buffer+r, LOG_BUF_SIZE-r, fmt, args);                                            LOGCHK
    if(string_is_blank(log_buffer)){
      r=0;
      r+=snprintf(log_buffer+r, LOG_BUF_SIZE-r, "[%ld](%s:%ld) [blank]", (uint32_t)time_ms(), file, line); LOGCHK
    }
    char* msg=strdup(log_buffer);
    if(!list_add(g2d_log_buffer, msg)) free(msg);
  }
  if(log_to_rtt){
    flush_saved_messages(FLUSH_TO_RTT);
    int16_t r=0;
    r+=fl? snprintf(log_buffer+r, LOG_BUF_SIZE-r, "[%ld](%s:%ld) ", (uint32_t)time_ms(), file, line): 0; LOGCHK
    r+=   vsnprintf(log_buffer+r, LOG_BUF_SIZE-r, fmt, args);                                            LOGCHK
    if(string_is_blank(log_buffer)){
      r=0;
      r+=snprintf(log_buffer+r, LOG_BUF_SIZE-r, "[%ld](%s:%ld) [blank]", (uint32_t)time_ms(), file, line); LOGCHK
    }
    replace_char_in_place(log_buffer, "\r\n", ' ');
    log_arch_rtt_log("%s", log_buffer);
    time_delay_ms(2); // REVISIT
    log_arch_rtt_flush();
    time_delay_ms(2); // REVISIT
  }

  return 0; // why return the random chars written to a random channel?
}

static volatile bool    flash_on=false;
static volatile uint8_t flash_nm=0;
static volatile uint8_t flash_r=0;
static volatile uint8_t flash_g=0;
static volatile uint8_t flash_b=0;
static uint32_t flash_tick_pending=0;

static void set_flash_state(){
  uint8_t n=user_io_led_number();
  user_io_led_set(n, flash_on && flash_r, flash_on && flash_g, flash_on && flash_b);
}

#define FLASHES_NUM 3
#define FLASHES_TMS 100

static void LOG_TIMER_IRAM_ATTR flash_time_cb(void*) {
  __atomic_store_n(&flash_tick_pending, 1u, __ATOMIC_RELEASE);
}

static void flash_loop(void) {
  if(!__atomic_exchange_n(&flash_tick_pending, 0u, __ATOMIC_ACQ_REL)) return;
  flash_on=!flash_on;
  flash_nm++;
  set_flash_state();
  if(flash_nm == 2 * FLASHES_NUM) flash_nm=0;
  else time_once(flash_time_cb, 0, FLASHES_TMS);
}

void log_flash_current_file_line(char* file, uint32_t line, uint8_t r, uint8_t g, uint8_t b){
  if(in_interrupt_context()){
    __atomic_fetch_add(&irq_log_calls, 1u, __ATOMIC_RELAXED);
    return;
  }
#ifdef ONLY_FLASH_111
  if(r+g+b != 3) return;
#endif
  if(!initialised) return;
  if(!strstr(file, "log")){
    log_write_mode(1, file, line, "log_flash\n");
  }
  if(!log_to_led || flash_nm) return;
  flash_r=r; flash_g=g; flash_b=b;
  flash_on=true;
  flash_nm=1;
  set_flash_state();
  time_once(flash_time_cb, 0, FLASHES_TMS);
}

void log_flush() {
  if(!initialised) return;
  if(log_to_rtt) log_arch_rtt_flush();
}

bool log_connected(){ return log_arch_connected(); }


