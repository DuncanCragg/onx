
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
static char* para1uid;
static char* para2uid;
static char* notesuid;
static char* message1uid;
static char* message2uid;
static char* message3uid;
static char* chatgroupuid;

object* user;
object* responses;

// -----------------------------------------------------

volatile uint8_t  pending_user_event;
volatile uint32_t pending_user_event_time;

#ifdef DO_G3D
bool face_on = true;
#endif

// ------------------------------------------------------------------------

static uint32_t num_seconds_seen=0;

// ------------------------------------------------------------------------

static char para_text[] = "the fat cat sat on me";

static char para_text_big[] =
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

static char message_text_1[] = "Hope you're well?";
static char message_text_2[] = "Yes, all good here.";
static char message_text_3[] = "Great, see you soon!";

static void seed_message_text(object* message, char* text){
  char* state = 0;
  char* word = strtok_r(text, " ", &state);
  while(word){
    object_property_add(message, "text", word);
    word = strtok_r(0, " ", &state);
  }
}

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

  onn_set_evaluators("eval_default",   evaluate_onr_rule, evaluate_default, 0);
  onn_set_evaluators("eval_editable",  evaluate_onr_rule, 0);
  onn_set_evaluators("eval_clock",     evaluate_clock_sync_logic, evaluate_clock_logic, 0);
  onn_set_evaluators("eval_user",      evaluate_user, 0);
  onn_set_evaluators("eval_para",      evaluate_para_requests, evaluate_onr_rule, 0);
  onn_set_evaluators("eval_battery",   evaluate_battery_in, 0);
  onn_set_evaluators("eval_touch",     evaluate_touch_in, 0);
  onn_set_evaluators("eval_button",    evaluate_button_in, 0);
#if defined(BOARD_MAGIC3)
  onn_set_evaluators("eval_motion",    evaluate_motion_in, 0);
  onn_set_evaluators("eval_backlight", evaluate_onr_rule, evaluate_light_logic, evaluate_backlight_out, 0);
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
  object* para1;
  object* para2;
  object* notes;
  object* message1;
  object* message2;
  object* message3;
  object* chatgroup;
  object* about;

  object* uid_0=onn_get_from_cache("uid-0");
  bool new_app_graph=!uid_0;
  if(!uid_0){

    user      =object_new(0, "eval_user",      "user");
    responses =object_new(0, "eval_default",   "user responses");
    battery   =object_new(0, "eval_battery",   "battery");
    touch     =object_new(0, "eval_touch",     "touch");
    motion    =object_new(0, "eval_motion",    "motion");
    button    =object_new(0, "eval_button",    "button");
    backlight =object_new(0, "eval_backlight", "light editable");
    bcs       =object_new(0, "eval_editable",  "bcs editable");
    oclock    =object_new(0, "eval_clock",     "clock event");
    watchface =object_new(0, "eval_editable",  "watchface editable");
    home      =object_new(0, "eval_editable",  "list editable");
    allobjects=object_new(0, "eval_editable",  "list editable");
    inventory =object_new(0, "eval_editable",  "list editable");
    watch     =object_new(0, "eval_default",   "watch");
    notes     =object_new(0, "eval_default",   "para list editable");
    para1     =object_new(0, "eval_para",      "para editable");
    para2     =object_new(0, "eval_para",      "para editable");
    chatgroup =object_new(0, "eval_editable",  "chat group editable");
    message1  =object_new(0, "eval_editable",  "message editable");
    message2  =object_new(0, "eval_editable",  "message editable");
    message3  =object_new(0, "eval_editable",  "message editable");
    about     =object_new(0, "eval_about",     "about");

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
    para1uid     =object_property(para1, "UID");
    para2uid     =object_property(para2, "UID");
    notesuid     =object_property(notes, "UID");
    message1uid  =object_property(message1, "UID");
    message2uid  =object_property(message2, "UID");
    message3uid  =object_property(message3, "UID");
    chatgroupuid =object_property(chatgroup, "UID");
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

    object_property_set(oclock, "title", "ONX Clock");
    object_property_set(oclock, "ts", "%unknown");
    object_property_set(oclock, "tz", "%unknown");
//  object_property_set(oclock, "device", deviceuid); // REVISIT: peer discovery isn't great

    object_property_set(watchface, "clock", clockuid);
    object_property_set(watchface, "ampm-24hr", "ampm");

    char* strtok_state = 0;
    char* word = strtok_r(para_text, " ", &strtok_state);
    while(word){
      object_property_add(para1, "text", word);
      word = strtok_r(0, " ", &strtok_state);
    }
    strtok_state = 0;
    word = strtok_r(para_text_big, " ", &strtok_state);
    while(word){
      object_property_add(para2, "text", word);
      word = strtok_r(0, " ", &strtok_state);
    }
    object_property_set(para1, "ver-edit", "1");
    object_property_set(para2, "ver-edit", "1");

    seed_message_text(message1, message_text_1);
    seed_message_text(message2, message_text_2);
    seed_message_text(message3, message_text_3);

    object_property_set(notes, "title", "Notes");
    object_property_add(notes, "list", para1uid);
    object_property_add(notes, "list", para2uid);

    object_property_set(chatgroup, "title", "Chat");
    object_property_add(chatgroup, "list", message1uid);
    object_property_add(chatgroup, "list", message2uid);
    object_property_add(chatgroup, "list", message3uid);

    object_property_set(home, "title", "Home");
    object_property_add(home, "list", bcsuid);
    object_property_add(home, "list", allobjectsuid);
    object_property_add(home, "list", notesuid);
    object_property_add(home, "list", chatgroupuid);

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

    uid_0=object_new("uid-0", 0, "config");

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

    /* The initial object graph is complete. From here on these objects are live. */
    object_activate(responses);
    object_activate(battery);
    object_activate(touch);
    object_activate(motion);
    object_activate(button);
    object_activate(backlight);
    object_activate(bcs);
    object_activate(oclock);
    object_activate(watchface);
    object_activate(home);
    object_activate(allobjects);
    object_activate(inventory);
    object_activate(watch);
    object_activate(notes);
    object_activate(para1);
    object_activate(para2);
    object_activate(chatgroup);
    object_activate(message1);
    object_activate(message2);
    object_activate(message3);
    object_activate(about);
    object_activate(uid_0);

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

  /* device_init() creates this object afresh, even when the app graph is restored. */
  object_activate(onn_device_object);

  if(new_app_graph){
    /* Queue the user's initial event after the rest of the new graph. */
    object_activate_with_data(user, (void*)USER_EVENT_INITIAL);
  } else {
    /* Restored objects are already live, so request their startup evaluations. */
    onn_run_evaluators(batteryuid, 0);
    onn_run_evaluators(clockuid, 0);
    onn_run_evaluators(backlightuid, 0);
    onn_run_evaluators(aboutuid, 0);
    onn_run_evaluators(motionuid, 0);
    onn_run_evaluators(useruid, (void*)USER_EVENT_INITIAL);
  }
}

// ------------------------------------------------------------------------

static void user_in_cb() {

  bool touched = user_in.touched;

  static int16_t screen_touch_x=0; if(touched) screen_touch_x=((int16_t)user_in.touch_x);
  static int16_t screen_touch_y=0; if(touched) screen_touch_y=((int16_t)user_in.touch_y);

  if(screen_touch_x<0) screen_touch_x=0; if(screen_touch_x>G2D_WIDTH)  screen_touch_x=G2D_WIDTH;
  if(screen_touch_y<0) screen_touch_y=0; if(screen_touch_y>G2D_HEIGHT) screen_touch_y=G2D_HEIGHT;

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
      if(touched){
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

  static bool pending_untouch=false;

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
}

// ------------------------------------------------------------

void onx_u_init(){

  user_in_init(user_in_cb);

  g2d_init();

  init_onx();
  num_seconds_seen=time_s();
}

uint32_t loop_time=0;

void onx_u_loop(){

  uint64_t ct=time_ms();
  static uint64_t lt=0;
  if(lt) loop_time=(uint32_t)(ct-lt);
  lt=ct;

  g2d_loop();

  uint32_t num_seconds = time_s();

  if(num_seconds != num_seconds_seen){

    num_seconds_seen = num_seconds;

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
    uint32_t pending = pending_user_event;
    pending_user_event=0;
    pending_user_event_time=0;
    if(pending & USER_EVENT_NONE)   onn_run_evaluators(useruid, (void*)USER_EVENT_NONE_AL);
    if(pending & USER_EVENT_BUTTON) onn_run_evaluators(useruid, (void*)USER_EVENT_BUTTON);
    if(pending & USER_EVENT_TOUCH)  onn_run_evaluators(useruid, (void*)USER_EVENT_TOUCH);
    if(pending & USER_EVENT_LOG)    onn_run_evaluators(useruid, (void*)USER_EVENT_LOG);
  }
}

