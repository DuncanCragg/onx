
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sync-and-mem.h>

#include <onx/time.h>
#include <onx/mem.h>
#include <onx/log.h>
#include <onx/gpio.h>
#include <lib/items.h>
#include <onx/motion.h>
#include <onx/user-in.h>

#include <onn.h>
#include <onr.h>
#include <ont.h>

#include <onx-u.h>

#include <user-2d.h>

#include <g2d.h>
#include <g3d.h>

#include <io-evaluators.h>

// -----------------------------------------------------

// UIDs used outside this module, needing to be grabbed from persistence
char* useruid;              // eval run on init
char* homeuid;
char* inventoryuid;
char* buttonuid;
char* batteryuid;           // eval run on init

// UIDs used outside initialisation, needing to be grabbed from persistence
static char* responsesuid;
static char* clockuid;      // eval run on init
static char* backlightuid;  // eval run on init
static char* aboutuid;      // eval run on init
static char* motionuid;     // eval run on init
static char* touchuid;

// UIDs only used in the setup part of the init function
static char* deviceuid;
static char* allobjectsuid;
static char* bcsuid;
static char* watchfaceuid;
static char* watchuid;
static char* note1uid;
static char* note2uid;
static char* notesuid;

object* user;
object* responses;

// -----------------------------------------------------

volatile uint8_t  pending_user_event;
volatile uint32_t pending_user_event_time;

#ifdef DO_G3D
bool face_on = false;
#endif

// ------------------------------------------------------------------------

static _Atomic uint32_t num_seconds=0;

static void IRAM_ATTR every_second(void*){
  atomic_fetch_add_explicit(&num_seconds, 1, memory_order_relaxed);
}

// ------------------------------------------------------------------------

static char note_text[] = "the fat cat sat on me";

static char note_text_big[] =
  "xxxxxxxxxxxxxxxxxxx " "xxxxxxxxxxxxxxxxxx " "xxxxxxxxxxxxxxxx " "xxxxxxxxxxxxxxx "
  "xxxxxxxxxxxxxx " "xxxxxxxxxxxxx " "xxxxxxxxxxxx " "xxxxxxxxxxx " "xxxxxxxxxx "
  "xxxxxxxxx " "xxxxxxxx " "xxxxxxx " "xxxxxx " "xxxxx " "xxxx " "xxx " "xx " "x "
  "Welcome to ONX! " "and the Object Network "
  "only see data in HX " "all our data "
  "just stuff - objects " "you can link to and list " "little objects "
  "of all kinds of data " "linked together " "semantic " "on our own devices "
  "hosted by you (including you) " "sewn together " "into a shared fabric "
  "which we can all Link up " "into a shared data fabric " "mesh "
  "see objects inside other devices " "add their objects to your lists "
  "we create a data fabric "
  "from all our objects linked up " "a two-way dynamic data fabric "
  "with behaviour rules you can write yourself "
  "animated by us " "internally-animated " "programmed like a spreadsheet "
  "and animate ourselves with spreadsheet-like rules "
  "objects are live - you see them change " "you have live presence as an object yourself "
  "SS-like PL over objects as objects themselves " "can share rule object set objects "
  "----- ----- ----- ----- -----";

// -----------------------------------------------------

bool evaluate_user(object* usr, void* d) {
  return evaluate_user_2d(usr, d);
}

bool evaluate_default(object* obj, void* d) {
  log_write("evaluate_default d=%p\n", d);
  return true;
}

void init_onx(){

  log_write("Starting ONX.....\n");

#if defined(BOARD_MAGIC3)
  magic3_io_evaluators_init();
#endif

  onn_set_evaluators("eval_default",   evaluate_edit_rule, evaluate_default, 0);
  onn_set_evaluators("eval_editable",  evaluate_edit_rule, 0);
  onn_set_evaluators("eval_clock",     evaluate_clock_sync_logic, evaluate_clock_logic, 0);
  onn_set_evaluators("eval_user",      evaluate_user, 0);
  onn_set_evaluators("eval_notes",     evaluate_edit_rule, 0);
  onn_set_evaluators("eval_battery",   evaluate_battery_in, 0);
  onn_set_evaluators("eval_touch",     evaluate_touch_in, 0);
  onn_set_evaluators("eval_button",    evaluate_button_in, 0);
#if defined(BOARD_MAGIC3)
  onn_set_evaluators("eval_motion",    evaluate_motion_in, 0);
  onn_set_evaluators("eval_backlight", evaluate_edit_rule, evaluate_light_logic, evaluate_backlight_out, 0);
#endif
  onn_set_evaluators("eval_about",     evaluate_about_in, 0);

  object* battery;
  object* touch;
  object* motion;
  object* button;
  object* backlight;
  object* bcs;
  object* oclock;
  object* watchface;
  object* home;
  object* allobjects;
  object* inventory;
  object* watch;
  object* note1;
  object* note2;
  object* notes;
  object* about;

  object* uid_0=onn_get_from_cache("uid-0");
  if(!uid_0){

    user      =object_new(0, "eval_user",      "user", 8);
    responses =object_new(0, "eval_default",   "user responses", 12); // REVISIT "editable"?
    battery   =object_new(0, "eval_battery",   "battery", 4);
    touch     =object_new(0, "eval_touch",     "touch", 6);
    motion    =object_new(0, "eval_motion",    "motion", 8);
    button    =object_new(0, "eval_button",    "button", 4);
    backlight =object_new(0, "eval_backlight", "light editable", 12);
    bcs       =object_new(0, "eval_editable",  "bcs editable", 5);
    oclock    =object_new(0, "eval_clock",     "clock event", 12);
    watchface =object_new(0, "eval_editable",  "watchface editable", 9);
    home      =object_new(0, "eval_editable",  "list editable", 4);
    allobjects=object_new(0, "eval_editable",  "list editable", 4);
    inventory =object_new(0, "eval_editable",  "list editable", 4);
    watch     =object_new(0, "eval_default",   "watch", 8);
    note1     =object_new(0, "eval_notes",     "text editable", 4);
    note2     =object_new(0, "eval_notes",     "text editable", 4);
    notes     =object_new(0, "eval_notes",     "text list editable", 4);
    about     =object_new(0, "eval_about",     "about", 4);

    deviceuid    =object_property(onn_device_object, "UID");
    useruid      =object_property(user, "UID");
    responsesuid =object_property(responses, "UID");
    batteryuid   =object_property(battery, "UID");
    touchuid     =object_property(touch, "UID");
    motionuid    =object_property(motion, "UID");
    buttonuid    =object_property(button, "UID");
    backlightuid =object_property(backlight, "UID");
    bcsuid       =object_property(bcs, "UID");
    clockuid     =object_property(oclock, "UID");
    watchfaceuid =object_property(watchface, "UID");
    homeuid      =object_property(home, "UID");
    allobjectsuid=object_property(allobjects, "UID");
    inventoryuid =object_property(inventory, "UID");
    watchuid     =object_property(watch, "UID");
    note1uid     =object_property(note1, "UID");
    note2uid     =object_property(note2, "UID");
    notesuid     =object_property(notes, "UID");
    aboutuid     =object_property(about, "UID");

    object_property_set(user, "responses", responsesuid);
    object_property_set(user, "inventory", inventoryuid);

    object_property_set(backlight, "light", "on");
    object_property_set(backlight, "level", "high");
    object_property_set(backlight, "timeout", "45000");
    object_property_set(backlight, "touch", touchuid);
    object_property_set(backlight, "motion", motionuid);
    object_property_set(backlight, "button", buttonuid);

    object_property_set(bcs, "brightness", "128");
    object_property_set(bcs, "colour",     "128");
    object_property_set(bcs, "softness",   "128");

    object_set_persist(oclock, "none");
    object_property_set(oclock, "title", "ONX Clock");
    object_property_set(oclock, "ts", "%unknown");
    object_property_set(oclock, "tz", "%unknown");
//  object_property_set(oclock, "device", deviceuid); // REVISIT: peer discovery isn't great

    object_property_set(watchface, "clock", clockuid);
    object_property_set(watchface, "ampm-24hr", "ampm");

    char* strtok_state = 0;
    char* word = strtok_r(note_text, " ", &strtok_state);
    while(word){
      object_property_add(note1, "text", word);
      word = strtok_r(0, " ", &strtok_state);
    }
    strtok_state = 0;
    word = strtok_r(note_text_big, " ", &strtok_state);
    while(word){
      object_property_add(note2, "text", word);
      word = strtok_r(0, " ", &strtok_state);
    }
    object_property_set(notes, "title", "Notes");
    object_property_add(notes, "list", note1uid);
    object_property_add(notes, "list", note2uid);

    object_property_set(home, "title", "Home");
    object_property_add(home, "list", bcsuid);
    object_property_add(home, "list", allobjectsuid);
    object_property_add(home, "list", notesuid);

    object_property_set(allobjects, "title", "All objects");
    object_property_add(allobjects, "list", deviceuid);
    object_property_add(allobjects, "list", homeuid);
    object_property_add(allobjects, "list", inventoryuid);
    object_property_add(allobjects, "list", notesuid);
    object_property_add(allobjects, "list", aboutuid);
    object_property_add(allobjects, "list", watchuid);
    object_property_add(allobjects, "list", clockuid);
    object_property_add(allobjects, "list", batteryuid);
    object_property_add(allobjects, "list", touchuid);
    object_property_add(allobjects, "list", motionuid);
    object_property_add(allobjects, "list", buttonuid);
    object_property_add(allobjects, "list", watchfaceuid);
    object_property_add(allobjects, "list", backlightuid);
    object_property_add(allobjects, "list", useruid);
    object_property_add(allobjects, "list", note1uid);
    object_property_add(allobjects, "list", note2uid);
    object_property_add(allobjects, "list", responsesuid);

    object_property_set(inventory, "title", "Inventory");

    object_property_set(watch, "battery",   batteryuid);
    object_property_set(watch, "watchface", watchfaceuid);

    object_property_set(user, "viewing", watchuid);

    object_property_set(onn_device_object, "name", ONX_DEVICE_NAME);
    object_property_add(onn_device_object, "user", useruid);
    object_property_add(onn_device_object, "io",   batteryuid);
    object_property_add(onn_device_object, "io",   touchuid);
    object_property_add(onn_device_object, "io",   motionuid);
    object_property_add(onn_device_object, "io",   buttonuid);
    object_property_add(onn_device_object, "io",   backlightuid);
    object_property_add(onn_device_object, "io",   clockuid);

    object_set_persist(battery, "none");
    object_set_persist(touch,   "none");
    object_set_persist(motion,  "none");
    object_set_persist(button,  "none");
    object_set_persist(about,   "none");

    uid_0=object_new("uid-0", 0, "config", 16);

    object_property_set(uid_0, "user",      useruid);
    object_property_set(uid_0, "responses", responsesuid);
    object_property_set(uid_0, "home",      homeuid);
    object_property_set(uid_0, "inventory", inventoryuid);
    object_property_set(uid_0, "button",    buttonuid);
    object_property_set(uid_0, "battery",   batteryuid);
    object_property_set(uid_0, "clock",     clockuid);
    object_property_set(uid_0, "backlight", backlightuid);
    object_property_set(uid_0, "about",     aboutuid);
    object_property_set(uid_0, "motion",    motionuid);
    object_property_set(uid_0, "touch",     touchuid);

  } else {

    useruid      = object_property(uid_0, "user");
    responsesuid = object_property(uid_0, "responses");
    homeuid      = object_property(uid_0, "home");
    inventoryuid = object_property(uid_0, "inventory");
    buttonuid    = object_property(uid_0, "button");
    batteryuid   = object_property(uid_0, "battery");
    clockuid     = object_property(uid_0, "clock");
    backlightuid = object_property(uid_0, "backlight");
    aboutuid     = object_property(uid_0, "about");
    motionuid    = object_property(uid_0, "motion");
    touchuid     = object_property(uid_0, "touch");

    user      = onn_get_from_cache(useruid);
    responses = onn_get_from_cache(responsesuid);
  }
  onn_run_evaluators(batteryuid, 0);
  onn_run_evaluators(clockuid, 0);
  onn_run_evaluators(backlightuid, 0);
  onn_run_evaluators(aboutuid, 0);
  onn_run_evaluators(motionuid, 0);
  onn_run_evaluators(useruid, (void*)USER_EVENT_INITIAL);
}

// ------------------------------------------------------------------------

static void user_in_cb() {

  bool touched = user_in.touched;

  static int16_t screen_touch_x=0; if(touched) screen_touch_x=((int16_t)user_in.touch_x);
  static int16_t screen_touch_y=0; if(touched) screen_touch_y=((int16_t)user_in.touch_y);

  if(screen_touch_x<0) screen_touch_x=0; if(screen_touch_x>G2D_WIDTH)  screen_touch_x=G2D_WIDTH;
  if(screen_touch_y<0) screen_touch_y=0; if(screen_touch_y>G2D_HEIGHT) screen_touch_y=G2D_HEIGHT;

  static bool pending_untouch=false;

  // Touch areas bottom left and right for back and face-on
  bool bottom_left  = false;
  bool bottom_right = false;
  #define BUTTON_SIZE (G2D_WIDTH/8)
  bool touched_bottom_strip = (touched && !pending_untouch && (screen_touch_y > G2D_HEIGHT - BUTTON_SIZE));
  if(touched_bottom_strip){
    if(screen_touch_x < BUTTON_SIZE){
      bottom_left = true;
    }
    else
    if(screen_touch_x > G2D_WIDTH  - BUTTON_SIZE){
      bottom_right = true;
    }
  }

  bool back_button_down = bottom_left;

#ifdef DO_G3D
  if(bottom_right) face_on = !face_on;
#endif

  uint16_t g2d_touch_x;
  uint16_t g2d_touch_y;

  bool ui_touch_event = false;

#ifdef DO_G3D
  if(face_on){
#endif

    g2d_touch_x = screen_touch_x;
    g2d_touch_y = screen_touch_y;

    ui_touch_event = true;

#ifdef DO_G3D
  } else {

    g3d_pick_result pr;
    int obj = g3d_pick(screen_touch_x, screen_touch_y, &pr);

    if(obj == -1){
      if(touched && !touched_bottom_strip){
         static float pos_d = 0.1f;
         static float yaw_d = 0.01f;
         camera_pos.x += pos_d;
         camera_yaw   += yaw_d;
         if(camera_pos.x > 2.0f || camera_pos.x < -2.0f ){ pos_d = -pos_d; yaw_d = -yaw_d; }
         onn_run_evaluators(useruid, (void*)USER_EVENT_TOUCH);
      }
    }
    else
    if(pr.ui){

      g2d_touch_x = (uint16_t)(pr.u * G2D_WIDTH);
      g2d_touch_y = (uint16_t)(pr.v * G2D_HEIGHT);

      ui_touch_event = true;
    }
  }
#endif

  if(ui_touch_event){
    if(touched){
      g2d_touch_event(true, g2d_touch_x, g2d_touch_y);
    }
    else
    if(pending_untouch){ // you can get >1 touch up event so reduce to just one
      g2d_touch_event(false, g2d_touch_x, g2d_touch_y);
    }
  }

  pending_untouch = touched;

  onn_run_evaluators(touchuid, 0); // REVISIT: don't use global user_in

  if(back_button_down){
    button_pressed=true;
    onn_run_evaluators(buttonuid, 0);
    onn_run_evaluators(useruid, (void*)USER_EVENT_BUTTON);
  }
  else
  if(!touched && button_pressed){
    button_pressed = false;
    onn_run_evaluators(buttonuid, 0);
    onn_run_evaluators(useruid, (void*)USER_EVENT_BUTTON);
  }
}

// ------------------------------------------------------------

void onx_u_init(){

  user_in_init(user_in_cb);

  g2d_init();

  init_onx();

  time_tick(every_second, 0,  1000);
}

uint32_t loop_time=0;
 
void onx_u_loop(){

  uint64_t ct=time_ms();
  static uint64_t lt=0;
  if(lt) loop_time=(uint32_t)(ct-lt);
  lt=ct;

  g2d_loop();

  static uint32_t num_seconds_seen = 0;

  uint32_t num_seconds_ = atomic_load_explicit(&num_seconds, memory_order_relaxed);

  if(num_seconds_ != num_seconds_seen){

    num_seconds_seen = num_seconds_;

    onn_run_evaluators(clockuid, 0);
    onn_run_evaluators(aboutuid, 0);
    onn_run_evaluators(motionuid, 0);
    onn_run_evaluators(batteryuid, 0); // every 10s?
  }

  if(g2d_pending()){
    onn_run_evaluators(useruid, (void*)USER_EVENT_TOUCH);
  }
  if(g2d_log_buffer && list_size(g2d_log_buffer)){
    onn_run_evaluators(useruid, (void*)USER_EVENT_LOG);
  }
  if(pending_user_event_time && ct > pending_user_event_time){
    if(pending_user_event & USER_EVENT_NONE)   onn_run_evaluators(useruid, (void*)USER_EVENT_NONE_AL);
    if(pending_user_event & USER_EVENT_BUTTON) onn_run_evaluators(useruid, (void*)USER_EVENT_BUTTON);
    if(pending_user_event & USER_EVENT_TOUCH)  onn_run_evaluators(useruid, (void*)USER_EVENT_TOUCH);
    if(pending_user_event & USER_EVENT_LOG)    onn_run_evaluators(useruid, (void*)USER_EVENT_LOG);
    pending_user_event=0;
    pending_user_event_time=0;
  }
}

