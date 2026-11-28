
#include <stdbool.h>
#include <stdlib.h>

#include <nrf_soc.h>
#include <nrf_crypto.h>

#include <onx/random.h>
#include <onx/log.h>

static bool initialised=false;

static uint32_t get_rand() {
  if(!initialised){ log_flash(1,0,0); return 0; }
  uint32_t r=0;
  uint8_t  n=sizeof(r);
  ret_code_t err_code = nrf_crypto_rng_vector_generate((uint8_t*)&r, n);
  if(err_code != NRF_SUCCESS) log_write("nrf_crypto_rng_vector_generate() failed: %x\n", err_code);
  // code 0x8502 is NRF_ERROR_CRYPTO_CONTEXT_NOT_INITIALIZED (0x8500 + 0x02)
  // ./sdk/components/libraries/crypto/nrf_crypto_error.h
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

  if(initialised) return; initialised=true;

  ret_code_t err_code = nrf_crypto_init();
  if(err_code != NRF_SUCCESS) log_write("nrf_crypto_init() failed: %x\n", err_code);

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
  char b[24];
  uint32_t id1 = NRF_FICR->DEVICEID[1];
  uint32_t id0 = NRF_FICR->DEVICEID[0];
  if(uid_prefix && strlen(uid_prefix) >= 4){
    snprintf(b, 24, "uid-%.4s-%02x%02x-%02x%02x-%02x%02x",
      uid_prefix,
      (uint8_t)(id1 >> 8),  (uint8_t)(id1 >> 0),
      (uint8_t)(id0 >> 24), (uint8_t)(id0 >> 16),
      (uint8_t)(id0 >> 8),  (uint8_t)(id0 >> 0)
    );
  } else {
    snprintf(b, 24, "uid-%02x%02x-%02x%02x-%02x%02x-%02x%02x",
      (uint8_t)(id1 >> 24), (uint8_t)(id1 >> 16),
      (uint8_t)(id1 >> 8),  (uint8_t)(id1 >> 0),
      (uint8_t)(id0 >> 24), (uint8_t)(id0 >> 16),
      (uint8_t)(id0 >> 8),  (uint8_t)(id0 >> 0)
    );
  }
  return value_new(b);
}


