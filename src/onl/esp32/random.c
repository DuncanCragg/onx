
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <esp_random.h>
#include <bootloader_random.h>

#include <onx/random.h>
#include <onx/log.h>

static bool initialised=false;

// see https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/random.html

static uint32_t get_rand() {
  if(!initialised){ log_flash(1,0,0); return 0; }
  log_write("Enabling true random, ADC must not be in use!\n");
  bootloader_random_enable();
  uint32_t r = esp_random();
  bootloader_random_disable();
  return r;
}

uint8_t random_byte() {
  return get_rand() & 0xFF;
}

static uint32_t rand_m_w = 0xDEADBEEF;
static uint32_t rand_m_z = 0xCAFEBABE;

static void seed_rand(uint32_t seed) {
  rand_m_w = (seed&0xFFFF) | (seed<<16);
  rand_m_z = (seed&0xFFFF0000) | (seed>>16);
}

static int gen_rand() {
  rand_m_z = 36969 * (rand_m_z & 65535) + (rand_m_z >> 16);
  rand_m_w = 18000 * (rand_m_w & 65535) + (rand_m_w >> 16);
  return (int)RAND_MAX & (int)((rand_m_z << 16) + rand_m_w);
}

void random_init() {

  if(initialised) return;
  initialised=true;

  seed_rand(get_rand());
}

uint8_t random_ish_byte() {
  return gen_rand() & 0xFF;
}

value* random_uid(char* uid_prefix){
  char b[24];
  if(uid_prefix && strlen(uid_prefix) >= 4){
    snprintf(b, 24, "uid-%.4s-%02x%02x-%02x%02x-%02x%02x",
      uid_prefix,
      random_ish_byte(), random_ish_byte(),
      random_ish_byte(), random_ish_byte(),
      random_ish_byte(), random_ish_byte()
    );
  } else {
    snprintf(b, 24, "uid-%02x%02x-%02x%02x-%02x%02x-%02x%02x",
      random_ish_byte(), random_ish_byte(),
      random_ish_byte(), random_ish_byte(),
      random_ish_byte(), random_ish_byte(),
      random_ish_byte(), random_ish_byte()
    );
  }
  return value_new(b);
}

value* random_device_uid(char* uid_prefix){
  return random_uid(uid_prefix);
}


