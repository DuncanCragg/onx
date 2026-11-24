
#include <stdbool.h>

#include <nrf_log.h>
#include <nrf_log_ctrl.h>
#include <nrf_log_default_backends.h>

#include <onx/serial.h>

#include <onx/log.h>

void serial_cb(bool connect, char* tty){

  if(connect) return;

  static char chars[256];
  int16_t r=serial_read(chars, 256);

  if(r > 1 && chars[0]=='#') log_char_recvd(chars[1]); // call up to onl/log.c
}

bool log_arch_init(){  // call down from onl/log.c
  if(log_to_std){
    serial_init(0,0,serial_cb); // overridden later if onp_channels ~= "serial";
    serial_ready_state();
  }
  return true;
}

bool log_arch_loop(){  // call down from onl/log.c
  if(log_to_std){
    // both logging and ONP use the same USB device serial
    serial_loop();
  }
  return true;
}

bool log_arch_connected(){  // call down from onl/log.c
  if(log_to_std){
    return serial_connected();
  }
  return false;
}

// ----------- RTT ---------------

void log_arch_rtt_init(){
  NRF_LOG_INIT(0);
  NRF_LOG_DEFAULT_BACKENDS_INIT();
  NRF_LOG_INFO("--------- NRF Logging started ---------------");
  NRF_LOG_FLUSH();
  NRF_LOG_PROCESS();
}

#define MAX_RTT_LOG_LEN 512

void log_arch_rtt_log(const char *fmt, ...) {

  char text[MAX_RTT_LOG_LEN];

  va_list args;
  va_start(args, fmt);
  int r = vsnprintf(text, sizeof text, fmt, args);
  va_end(args);

  if (r < 0) {
    NRF_LOG_INFO("[log format error]");
    return;
  }

  /* NRF_LOG_PUSH copies the string into the logger's own buffer, so the
     stack buffer can safely go out of scope before the log is processed. */
  NRF_LOG_INFO("%s", NRF_LOG_PUSH(text));

  if (r >= (int)sizeof text) {
    // NRF_LOG_INFO("[previous message truncated]");
  }
}

void log_arch_rtt_flush(){
  NRF_LOG_FLUSH();
  NRF_LOG_PROCESS();
}


