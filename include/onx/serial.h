#ifndef SERIAL_H
#define SERIAL_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>

#include <lib/items.h>

#include <onx/channels.h>

// serial shouldn't know about ONN's business; this must be >= MAX_OBJ_TEXT_LEN
#define MAX_TEXT_LEN 2048

#define SERIAL_READ_BUFFER_SIZE  MAX_TEXT_LEN
#define SERIAL_WRITE_BUFFER_SIZE MAX_TEXT_LEN
#define INPUT_BUF_SIZE           MAX_TEXT_LEN
#define PRINT_BUF_SIZE           MAX_TEXT_LEN

/* typedef void (*channel_recv_cb)(bool connect, char* channel); */
/* When first connected: cb(true,  "serial"),  */
/* else data if you got: cb(false, "serial"), probably in interrupt context */
/* can then call serial_read() */
/* ttys not used yet, baudrate not used yet: */
bool     serial_init(list* ttys, uint32_t baudrate, channel_recv_cb cb);

bool     serial_loop();

/* serial_status() and serial_ready_state() return: */
#define SERIAL_STARTING 0
#define SERIAL_NOT_POWERED_OR_READY 1
#define SERIAL_POWERED_NOT_READY 2
#define SERIAL_READY 3

uint8_t  serial_status();

/* wait 100ms for SERIAL_READY before reporting */
uint8_t  serial_ready_state();

/* get_ready_state() == SERIAL_READY */
bool     serial_connected();

/* how much data available in the buffer */
uint16_t serial_available();

int16_t  serial_read(char* buf, uint16_t len);

/* tty not used yet */
uint16_t serial_write(char* tty, char* buf, uint16_t len);

#if defined(NRF5) // ugh REVISIT; ifndef printf would do
// following are used by log.c:
#define printf  serial_printf
#define vprintf serial_vprintf
#endif

int16_t  serial_printf(const char* fmt, ...);
int16_t  serial_vprintf(const char* fmt, va_list args);

#endif
