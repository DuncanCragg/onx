#include <string.h>

#include <onn.h>
#include <onx/serial.h>
#include <onx/radio.h>
#include <onx/ipv6.h>

#include "host-onp.h"

#define HOST_ONP_MAX_TRANSMISSIONS 8

static char receive_buffer[MAX_OBJ_TEXT_LEN];
static uint16_t receive_length;
static char transmissions[HOST_ONP_MAX_TRANSMISSIONS][MAX_OBJ_TEXT_LEN];
static uint16_t transmission_count;
static bool forward_object_sends;

void onp_test_send_object(char* uid, char* device);

void host_onp_forward_object_sends(bool enabled) {
  forward_object_sends = enabled;
}

void host_onp_send_object(char* uid, char* device) {
  if(forward_object_sends) onp_test_send_object(uid, device);
}

const char* onp_channels = "serial";
const char* onp_serial_ttys = "";
const char* onp_ipv6_groups = "";
const char* onp_radio_bands = "";
const bool onp_log = false;

bool host_onp_receive(const char* packet) {
  if(!packet || receive_length) return false;
  size_t length = strlen(packet);
  if(!length || length >= sizeof(receive_buffer)) return false;
  memcpy(receive_buffer, packet, length + 1);
  receive_length = (uint16_t)length;
  return true;
}

void host_onp_clear_transmissions(void) {
  transmission_count = 0;
}

uint16_t host_onp_transmission_count(void) {
  return transmission_count;
}

const char* host_onp_transmission(uint16_t index) {
  return index < transmission_count? transmissions[index]: 0;
}

bool serial_init(list* ttys, uint32_t baudrate, channel_recv_cb cb) {
  (void)ttys;
  (void)baudrate;
  (void)cb;
  return true;
}

uint16_t serial_available(void) {
  return receive_length;
}

int16_t serial_read(char* buffer, uint16_t size) {
  if(!receive_length || !buffer || !size) return 0;
  size_t length = receive_length;
  if(length >= size) length = size - 1;
  memcpy(buffer, receive_buffer, length);
  buffer[length] = 0;
  receive_length = 0;
  return (int16_t)length;
}

uint16_t serial_write(char* tty, char* buffer, uint16_t length) {
  (void)tty;
  if(transmission_count < HOST_ONP_MAX_TRANSMISSIONS) {
    size_t n = length;
    if(n >= sizeof(transmissions[0])) n = sizeof(transmissions[0]) - 1;
    memcpy(transmissions[transmission_count], buffer, n);
    transmissions[transmission_count][n] = 0;
    transmission_count++;
  }
  return length;
}

bool radio_init(channel_recv_cb cb) {
  (void)cb;
  return true;
}

void radio_loop(void) {}

int16_t radio_read(char* buffer, uint16_t size) {
  (void)buffer;
  (void)size;
  return 0;
}

uint16_t radio_write(char* band, char* buffer, uint16_t length) {
  (void)band;
  (void)buffer;
  return length;
}

int8_t radio_last_rssi(void) {
  return 0;
}

uint16_t radio_available(void) {
  return 0;
}

void radio_sleep(void) {}

void radio_wake(void) {}

bool ipv6_init(channel_recv_cb cb) {
  (void)cb;
  return true;
}

uint16_t ipv6_read(char* group, char* buffer, uint16_t size) {
  (void)group;
  (void)buffer;
  (void)size;
  return 0;
}

uint16_t ipv6_write(char* group, char* buffer, uint16_t length) {
  (void)group;
  (void)buffer;
  return length;
}
