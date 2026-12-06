
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <boards.h>

#include <onx/log.h>
#include <onx/qspi-flash.h>

#define SPI_NOR_CMD_RSTEN    0x66    /* reset enable */
#define SPI_NOR_CMD_RST      0x99    /* reset */
#define SPI_NOR_CMD_RDID     0x9F    /* read JEDEC ID */
#define SPI_NOR_CMD_REMS     0x90    /* read manuf IDs */
#define SPI_NOR_CMD_WRSR     0x01    /* write status register */
#define SPI_NOR_CMD_RDSR_LO  0x05    /* read status register low byte */
#define SPI_NOR_CMD_RDSR_HI  0x35    /* read status register high byte */
#define SPI_NOR_CMD_DPD      0xB9    /* deep power down */
#define SPI_NOR_CMD_RDPD     0xAB    /* release from deep power down */

static volatile bool busy=false;

static void (*qspi_flash_done_cb)();

static void qspi_handler(nrfx_qspi_evt_t event, void * p_context) {
  if(event==NRFX_QSPI_EVENT_DONE && qspi_flash_done_cb){
    qspi_flash_done_cb();
    qspi_flash_done_cb=0;
  }
  busy=false;
}

bool qspi_flash_busy(){
  return busy;
}

static bool initialised=false;

char* qspi_flash_init(char* allids) {

  *allids=0;

  if(initialised) return 0;

  uint32_t err_code;

  nrfx_qspi_config_t config = NRFX_QSPI_DEFAULT_CONFIG;
  if(nrfx_qspi_init(&config, qspi_handler, 0)) return "init!nrfx";

  /*
  1. Adjust IFTIMING.RXDELAY (Keep 32 MHz)

  Valid values 0-7 in steps of 15.625 ns.

  - Check what rx_delay is currently set to (the nrfx default is usually 2).
  - Try incrementing it to 3 (or testing 1, 2, 3, 4) to shift the nRF52840's sampling point
    slightly later into the valid data eye of the GD25Q16.
  - Note: Verify whether the error occurs during read or write by writing a known pattern
    at 8 MHz / 16 MHz first, then reading it back at 32 MHz.

  2. Drop QSPI Clock to 16 MHz (NRFX_QSPI_CONFIG_FREQUENCY 1)

  Adafruit's own Arduino/CircuitPython BSPs for the Feather nRF52840 family
  routinely cap QSPI at 16 MHz (SCKFREQ = 1) rather than 32 MHz (SCKFREQ = 0)
  because the Feather's 2-layer PCB routing lacks the controlled impedance of
  Nordic's 4-layer DK. At 16 MHz in Quad mode (Read4IO), you still get 64 Mbps (8
  MB/s) raw throughput with massive timing margin.

  3. Test Read4O (0x6B) vs. Read4IO (0xEB)

  Some GD25Q16 revisions have slightly different dummy-cycle or mode-bit (M7-M0)
  expectations on 0xEB (Read4IO) at high frequencies compared to 0x6B (Read4O).
  Switching to Read4O eliminates the 4-pin bus turnaround right before data
  output and only costs ~18 clock cycles per read transaction.
  */
  uint32_t rx_delay = 1;
  NRF_QSPI->IFTIMING = (NRF_QSPI->IFTIMING & ~QSPI_IFTIMING_RXDELAY_Msk) |
                       ((rx_delay << QSPI_IFTIMING_RXDELAY_Pos) & QSPI_IFTIMING_RXDELAY_Msk);

//rx_delay = (NRF_QSPI->IFTIMING & QSPI_IFTIMING_RXDELAY_Msk) >> QSPI_IFTIMING_RXDELAY_Pos;
//log_write("rx_delay = %ld\n", rx_delay);

  // -------------

  initialised=true;

  nrf_qspi_cinstr_conf_t cinstr_cfg = {
      .io2_level = true,
      .io3_level = true,
      .wipwait   = true,
      .wren      = true
  };

  cinstr_cfg.opcode = SPI_NOR_CMD_RSTEN;
  cinstr_cfg.length = 1;
  if(nrfx_qspi_cinstr_xfer(&cinstr_cfg, 0, 0)) return "reset enable!cmd";

  cinstr_cfg.opcode = SPI_NOR_CMD_RST;
  cinstr_cfg.length = 1;
  if(nrfx_qspi_cinstr_xfer(&cinstr_cfg, 0, 0)) return "reset!cmd";

  cinstr_cfg.opcode = SPI_NOR_CMD_RDID;
  cinstr_cfg.length = 1+3;
  uint8_t idnums[3] = {0,0,0};
  if(nrfx_qspi_cinstr_xfer(&cinstr_cfg, 0, idnums)) return "manuf ids!cmd";

  cinstr_cfg.opcode = SPI_NOR_CMD_REMS;
  cinstr_cfg.length = 1+5;
  uint8_t idnums2[5] = {0,0,0,0,0}; // 0,1,2=tx 3,4=rx??
  if(nrfx_qspi_cinstr_xfer(&cinstr_cfg, idnums2, idnums2)) return "manuf ids 2!cmd";

  snprintf(allids, 64, "(%02x,%02x,%02x)(%02x,%02x)",
                       idnums[0], idnums[1], idnums[2],
                       idnums2[3], idnums2[4]);

  // Quad Enable!
  // Magic 3:   bit 9 of two-byte status register = 0x0200 \__ luckily these are my 2
  // Feather S: bit 9 of two-byte status register = 0x0200 /
  // Nordic DK: bit 6 of one-byte status register =   0x40
  // Rock:      none? of one-byte status register .. seems 0x00 OK / 0x02 dropped
  // we have mfr ids so can switch on them to give one byte/0x40 if needed
  cinstr_cfg.opcode = SPI_NOR_CMD_WRSR;
  cinstr_cfg.length = 1+2;
  uint8_t statusw[2] = {0x00,0x02}; // lo then hi
  if(nrfx_qspi_cinstr_xfer(&cinstr_cfg, statusw, 0)) return "quad enable!cmd";

#ifdef READ_STATUS_REGISTER
  cinstr_cfg.opcode = SPI_NOR_CMD_RDSR_LO;
  cinstr_cfg.length = 1+1;
  uint8_t statuslo;
  if(nrfx_qspi_cinstr_xfer(&cinstr_cfg, 0, &statuslo)) return "read lo status!cmd";

  cinstr_cfg.opcode = SPI_NOR_CMD_RDSR_HI;
  cinstr_cfg.length = 1+1;
  uint8_t statushi;
  if(nrfx_qspi_cinstr_xfer(&cinstr_cfg, 0, &statushi)) return "read hi status!cmd";

  snprintf(allids, 64, "sr: %02x %02x", statuslo, statushi);
#endif

  return 0;
}

char* qspi_flash_erase(uint32_t            address,
                       qspi_flash_erase_len len,
                       void (*cb)()){

  if(busy) return "busy!erase";
  busy=true;
  qspi_flash_done_cb=cb;
  if(nrfx_qspi_erase(len, address)) return "erase!nrfx";
  if(!qspi_flash_done_cb) while(busy);
  return 0;
}

char* qspi_flash_write(uint32_t address,
                       uint8_t* buf,
                       uint32_t len,
                       void (*cb)()){

  if(busy) return "busy!write";
  busy=true;
  qspi_flash_done_cb=cb;
  if(nrfx_qspi_write(buf, len, address)) return "write!nrfx";
  if(!qspi_flash_done_cb) while(busy);
  return 0;
}

char* qspi_flash_read(uint32_t address,
                      uint8_t* buf,
                      uint32_t len,
                      void (*cb)()){

  if(busy) return "busy!read";
  busy=true;
  qspi_flash_done_cb=cb;
  if(nrfx_qspi_read(buf, len, address)) return "read!nrfx";
  if(!qspi_flash_done_cb) while(busy);
  return 0;
}



