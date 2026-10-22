
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <inttypes.h>

#include <hal/cache_ll.h>
#include <hal/cache_hal.h>

#include <esp_cache.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h>

#include <onx/time.h>
#include <onx/gpio.h>
#include <onx/log.h>
#include <onx/dsi.h>

extern uint16_t screen_width;
extern uint16_t screen_height;

#define NO_FASTNESS_TEST  // DO_FASTNESS_TEST
#define NO_SDF_ANIMATION  // DO_SDF_ANIMATION

#define BPP 3

#define CACHE_LINE_ALIGN_BY 64

#define FULL_WH 640 //  800
#define FULL_HW 360 // 1280

#ifdef DO_FASTNESS_TEST

#define LINES_AT_A_TIME 20

DMA_ATTR
static uint8_t fastness_buf[LINES_AT_A_TIME * FULL_WH * BPP]
__attribute__((aligned(CACHE_LINE_ALIGN_BY)));

static uint8_t* fastness_buf_fb[2];
static uint8_t  draw_buf=1;

#endif

extern void onx_u_init();
extern void onx_u_loop();

static uint8_t* image_1;
static uint8_t* image_2;

#define NUM_BANDS 128
#define PIX_PER_BAND   (sw * sh / NUM_BANDS)

static bool create_and_fill_two_images_in_psram(){

  uint16_t sh=FULL_WH; // screen_height;
  uint16_t sw=FULL_HW; // screen_width;

  uint32_t alignment = cache_hal_get_cache_line_size(CACHE_LL_LEVEL_EXT_MEM, CACHE_TYPE_DATA);
  uint32_t fb_size = sw * sh * BPP;

  image_1 = heap_caps_aligned_calloc(alignment, 1, fb_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  image_2 = heap_caps_aligned_calloc(alignment, 1, fb_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  if(!image_1 || !image_2){
    log_write("couldn't alloc image: 1=%p 2=%p\n", image_1, image_2);
    return false;
  }

  for(uint32_t b = 0; b < NUM_BANDS; b++) {
    uint32_t off = b * PIX_PER_BAND;
    for(uint32_t p = 0; p < PIX_PER_BAND; p++) {
      image_1[(off + p) * BPP + 0] = (b % 3==0)? b * 10 + 15: 0;
      image_1[(off + p) * BPP + 1] = (b % 3==1)? b * 10 + 15: 0;
      image_1[(off + p) * BPP + 2] = (b % 3==2)? b * 10 + 15: 0;
    }
  }
  for(uint32_t b = 0; b < NUM_BANDS; b++) {
    uint32_t off = b * PIX_PER_BAND;
    for(uint32_t p = 0; p < PIX_PER_BAND; p++) {
      image_2[(off + p) * BPP + 0] = (b % 3==0)? (NUM_BANDS-1-b) * 10 + 15: 0;
      image_2[(off + p) * BPP + 1] = (b % 3==1)? (NUM_BANDS-1-b) * 10 + 15: 0;
      image_2[(off + p) * BPP + 2] = (b % 3==2)? (NUM_BANDS-1-b) * 10 + 15: 0;
    }
  }
  esp_cache_msync(image_1, fb_size, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  esp_cache_msync(image_2, fb_size, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  return true;
}

IRAM_ATTR void startup_core0_init(){

  gpio_init();

  dsi_init();

  create_and_fill_two_images_in_psram();

#ifdef DO_FASTNESS_TEST
  fastness_buf_fb[0]=dsi_get_fb(0);
  fastness_buf_fb[1]=dsi_get_fb(1);
#endif

  onx_u_init();
}

#ifdef DO_FASTNESS_TEST
static uint8_t r=0;
static uint8_t g=0;
static uint8_t b=0;

static int8_t ri = +1;
static int8_t gi = -2;
static int8_t bi = +4;

#ifdef DO_SDF_ANIMATION

extern void draw_frame(
    uint8_t *framebuffer,
    int stride,
    float angle
);

IRAM_ATTR static void draw_test_animation_sdf(){

  uint8_t* fbfb = fastness_buf_fb[draw_buf];

  static float angle = 0.0;
  draw_frame(fbfb, screen_height * 3, angle);
  angle += 0.06f;

  dsi_draw_bitmap(fbfb, 0, 0, FULL_HW, screen_height, 0);

  draw_buf = draw_buf==0? 1: 0;
}

#endif

IRAM_ATTR static void draw_test_animation() {

  r += ri; if(r==0) ri = -ri;
  g += gi; if(g==0) gi = -gi;
  b += bi; if(b==0) bi = -bi;

  TIME_BLOCK_START

#define DO_FB_FASTNESS_TEST
#ifndef DO_FB_FASTNESS_TEST

  for(uint32_t l = 0; l< FULL_HW; l+=LINES_AT_A_TIME){
    for(uint32_t p = 0; p< FULL_WH * LINES_AT_A_TIME; p++){
      fastness_buf[p*BPP+0] = r + (l * 255 / FULL_HW);
      fastness_buf[p*BPP+1] = g + (l * 255 / FULL_HW);
      fastness_buf[p*BPP+2] = b + (l * 255 / FULL_HW);
    }
    dsi_draw_bitmap(fastness_buf, 0, l, FULL_WH, LINES_AT_A_TIME, 0);
  }

#else

  uint16_t sh=screen_height; // triple the speed when you read from the stack!?

  static uint64_t tll = 0;

  uint8_t* fbfb = fastness_buf_fb[draw_buf];

  for(uint32_t l = 0; l< FULL_HW; l++){

    uint32_t offpix = (l * sh) * BPP;

    uint64_t s1=time_us();

    uint8_t rr = r + (l * 255 / FULL_HW);
    uint8_t gg = g + (l * 255 / FULL_HW);
    uint8_t bb = b + (l * 255 / FULL_HW);

    uint64_t s2=time_us();

    for(uint32_t p = offpix; p < offpix + FULL_WH * BPP; p+=BPP){
      fbfb[p+0] = rr;
      fbfb[p+1] = gg;
      fbfb[p+2] = bb;
    }
    uint64_t s3=time_us();

    time_delay_us(55);

    uint64_t s4=time_us();

    if(s4 - tll > 500*1000){
      #define CPU_CLOCK_MHZ 360
      uint64_t dcl = s2-s1;
      uint64_t dfb = s3-s2;
      uint64_t dtt = s4-s1;
      log_write("one line: dcl=%lldus dfb=%lldus dtt=%lldus cyc-pp=%.0f\n",
                           dcl,       dfb,       dtt,       ((dtt-dfb)/(FULL_WH*(1.0f/CPU_CLOCK_MHZ))));
              // one line: dcl=1us    dfb=27us   dtt=84us   cyc-pp=32
      tll = s4;
    }
  }
  dsi_draw_bitmap(fastness_buf_fb[draw_buf], 0, 0, FULL_HW, screen_height, 0);
  draw_buf = draw_buf==0? 1: 0;

#endif

  TIME_BLOCK_END("draw_test_animation", 500*1000)
}

#endif

#define NUM_STRIPS   8
#define BAND_WIDTH  (FULL_WH / NUM_STRIPS)

static void draw_right_on_fbs(){

  uint16_t sh = screen_height;
  uint16_t sw = FULL_HW;

  uint8_t* an_fb = dsi_get_fb(0);

  for(int i=0; i < NUM_STRIPS; i++) {
    int x = i * BAND_WIDTH;
    uint8_t r = rand() & 0xff;
    uint8_t g = rand() & 0xff;
    uint8_t b = rand() & 0xff;
    for (int y = 0; y < sw; y++) {
      for (int k = x; k < x + BAND_WIDTH; k++) {
        uint32_t p = (y * sh + k) * BPP;
        an_fb[p + 0] = b;
        an_fb[p + 1] = g;
        an_fb[p + 2] = r;
      }
    }
  }
  esp_cache_msync(an_fb, sh * sw * BPP, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

static void draw_image_from_psram(uint8_t im){

  dsi_draw_bitmap((im==1? image_1: image_2), 0, 0, FULL_WH, FULL_HW, 300 * 128);
}

static volatile bool alternate_image=false;

void log_user_key_cb(){
  alternate_image=!alternate_image;
}

IRAM_ATTR void startup_core0_loop(){

#ifdef DO_FASTNESS_TEST

  static int64_t ct = 0;
  static int64_t lt = 0;
  static int64_t frames = 0;

#ifdef DO_SDF_ANIMATION
  draw_test_animation_sdf();
#else
  draw_test_animation();
#endif

  frames++;

  ct = time_us();
  if((ct-lt) > 1000*1000){
    float secs = (float)(ct-lt) / (1000*1000);
    lt=ct;
    log_write("fastness: %.1ffps\n", frames / secs);
    frames=0;
  }

  return;

#endif

  onx_u_loop();

  dsi_loop();

  static bool was_connected=true;
  static bool was_alternate=true;

  bool connected = log_connected();

  uint64_t s=0;

  if(!connected && was_connected){
    was_connected=false;
  }
  else
  if(connected && alternate_image && !was_alternate){

    was_connected=true;
    was_alternate=true;

    log_write("draw_right_on_fbs\n");

    s=time_us();
    draw_right_on_fbs(); // draw_image_from_psram(1);
  }
  else
  if(connected && !alternate_image && was_alternate) {

    was_connected=true;
    was_alternate=false;

    log_write("draw_image_from_psram\n");

    s=time_us();
    draw_image_from_psram(2);
  }

  if(s){
    uint64_t e=time_us();
    uint64_t d=(e-s);
    float fps = 1000000.0f / d;
    log_write("draw equiv: %lldms %.1ffps\n", d/1000, fps);
  }
}

IRAM_ATTR void startup_core1_init(){}
IRAM_ATTR void startup_core1_loop(){}


