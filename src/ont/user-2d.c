
#include "user-2d-internal.h"

#include <g3d.h>

#define NO_BIG_LOG // DO_BIG_LOG

// -------------------- Log overlay --------------------------

#if !defined(DO_BIG_LOG)
  #define LOG_LINES_MAX 27
#else
  #define LOG_LINES_MAX 18
#endif

#define LOG_WIDTH 35

static char*    log_lines[LOG_LINES_MAX];
static uint8_t  log_lines_index=0;

static void delete_oldest_log_line(){
  if(log_lines_index==0) return;
  free(log_lines[0]);
  for(uint8_t i=0; i<LOG_LINES_MAX-1; i++){
    log_lines[i]=log_lines[i+1];
  }
  log_lines[LOG_LINES_MAX-1]=0;
  log_lines_index--;
}

static void show_g2d_log(uint8_t root_g2d_node){
  if(!g2d_log_buffer) return;
  if(list_size(g2d_log_buffer)){
    for(uint16_t i=1; i<=list_size(g2d_log_buffer); i++){
     char* msg = list_get_n(g2d_log_buffer, i);
     char* nextline = msg;
     size_t remaininglen=strlen(nextline);
     do{
       size_t nextlinelen=remaininglen < LOG_WIDTH? remaininglen: LOG_WIDTH;
       char* line=strndup(nextline, nextlinelen);
       if(line){
         log_lines[log_lines_index++]=line;
         if(log_lines_index==LOG_LINES_MAX) delete_oldest_log_line();
       }
       nextline    +=nextlinelen;
       remaininglen-=nextlinelen;
     } while(remaininglen);
     free(msg);
    }
    list_clear(g2d_log_buffer, false);
  }
  else{
    static uint32_t lt=0;
    uint32_t ct=time_ms();
    if(ct>lt+8000){
      lt=ct;
      delete_oldest_log_line();
    }
  }
#if !defined(DO_BIG_LOG)
#define LOG_MARGIN 20
#define LOG_LINE_HEIGHT 8
#define LOG_FONT_SIZE 1
#else
#define LOG_MARGIN 10
#define LOG_LINE_HEIGHT 15
#define LOG_FONT_SIZE 2
#endif
  uint8_t y_off = LOG_MARGIN + (LOG_LINES_MAX - log_lines_index) * LOG_LINE_HEIGHT;
  for(uint8_t i=0; i<log_lines_index; i++){
    g2d_node_text(root_g2d_node, LOG_MARGIN, y_off + i * LOG_LINE_HEIGHT, G2D_RED, LOG_FONT_SIZE, "%s", log_lines[i]);
  }
}

// -------------------- Shared viewing state --------------------
//
// Declared extern in user-2d-internal.h

user_intents intent;

bool     showing_title_editor=false;

int16_t  scroll_bot_lim=0;
bool     scroll_top=false;
bool     scroll_bot=false;
bool     scrolling=false;
int16_t  scroll_offset=0;

uint16_t swipe_control=0;
uint16_t swipe_index=0;
int16_t  swipe_offset=0;

int16_t  view_offset_x=0;
int16_t  view_offset_y=0;
uint8_t  view_sliding_direction=VIEW_SLID_NOWHERE;

int16_t  b_swipe_offset= -1;
int16_t  c_swipe_offset= -1;
int16_t  s_swipe_offset= -1;
uint16_t bcs_slider_width=0;

static void reset_viewing_state_variables(){

  numlinktypes=0;

  view_offset_x=0;
  view_offset_y=0;
  view_sliding_direction=VIEW_SLID_NOWHERE;

  scroll_bot_lim=0;
  scroll_top=false;
  scroll_bot=false;
  scrolling=false;
  scroll_offset=0;

  swipe_control=0;
  swipe_index=0;
  swipe_offset=0;

  word_index=1;
  in_word=false;
  edit_word[0]=0;
  cursor=0;

  showing_title_editor=false;

  kbd_page=1;
  kbd_x=KBDSTART_X;
  kbd_y=KBDSTART_Y;

  text_scroll_offset=0;

  b_swipe_offset = -1;
  c_swipe_offset = -1;
  s_swipe_offset = -1;
  bcs_slider_width = 0;
}

uint8_t fps = 111;
float   max_fps = 111;

// -------------------- Applying intents --------------------------
//
// The touch handlers only record what the person asked for in `intent`
// (and the keyboard code in add_this_word/del_this_word). The two
// dispatchers below, run at the start of each evaluation, turn at most one
// request from each group into navigation or an edit, clearing it as they go.
// Anything not handled this time stays set for the next evaluation.

// The uid of what's at `index` in the viewed object: a linked object if it's
// showing link types, else the nth list entry. Null if there isn't one.
static char* viewing_item_uid(uint16_t index){
  if(numlinktypes){
    if(index < 1 || index > numlinktypes) return 0;
    return object_pathpair(user, "viewing", linktypes[index-1]);
  }
  return object_property_get_n(user, "viewing:list", index);
}

// ---- Navigation ----

static void navigate_back(void){
  uint16_t histlen=object_property_length(user, "history");
  if(histlen){
    char* viewing_uid = object_property_get_n(user, "history", histlen);
    object_property_set_n(user, "history", histlen, 0);
    object_property_set(user, "viewing", viewing_uid);
  }
  else{
    char* viewing_uid=object_property(user, "viewing");
    object_property_add(user, "history", viewing_uid);
    object_property_set(user, "viewing", homeuid);
  }
  reset_viewing_state_variables();
}

static void apply_add_new_list_item(void){
  char* viewing_uid=object_property(user, "viewing");
  object* o = create_new_object_like_others();
  if(o){
    char* new_uid=object_property(o, "UID");
    if(intent.list_selected_control==LIST_ADD_NEW_TOP) edit_list_prepend(viewing_uid, "list", new_uid);
    else                                               edit_list_append( viewing_uid, "list", new_uid);
  }
  intent.list_selected_control=0;
}

static void apply_view_selected_property(void){
  char propnameesc[64];
  object_property_key_esc(user, "viewing:", intent.prop_selected_index, propnameesc, 64);
  char* sel_uid=object_pathpair_get_n(user, "viewing", propnameesc, intent.list_selected_index);
  if(sel_uid && is_uid(sel_uid)){
    char* viewing_uid=object_property(user, "viewing");
    object_property_add(user, "history", viewing_uid);
    object_property_set(user, "viewing", sel_uid);
    reset_viewing_state_variables();
  }
  intent.prop_selected_index=0;
  intent.list_selected_index=0;
}

static void apply_view_selected_item(void){
  char* viewing_uid=object_property(user, "viewing");
  char* sel_uid=viewing_item_uid(intent.list_selected_index);
  if(sel_uid){
    object_property_add(user, "history", viewing_uid);
    object_property_set(user, "viewing", sel_uid);
    reset_viewing_state_variables();
  }
  intent.list_selected_index=0;
}

static void apply_selection_intents(void){
  if(intent.list_selected_control) apply_add_new_list_item();
  else
  if(intent.prop_selected_index)   apply_view_selected_property();
  else
  if(intent.list_selected_index)   apply_view_selected_item();
}

// ---- Edits ----

static void apply_title_word(void){
  char* viewing_uid=object_property(user, "viewing");
  edit_set(viewing_uid, "title", add_this_word);
  add_this_word=0;
  showing_title_editor=false;
}

static void apply_text_word(void){
  char* viewing_uid=object_property(user, "viewing");
  edit_list_append(viewing_uid, "text", add_this_word);
  add_this_word=0;
}

static void apply_delete_word(void){
  char* viewing_uid=object_property(user, "viewing");
  edit_delete(viewing_uid, "text", del_this_word);
  del_this_word=0;
}

// Swiping a header/button left puts the viewed object itself in the inventory
static void apply_grab_control(void){
  char* viewing_uid=object_property(user, "viewing");
  edit_inventory_add(viewing_uid);
  intent.inv_grab_control=0;
}

// Swiping an item left puts it in the inventory, and further left deletes it
static void apply_grab_index(void){
  char* viewing_uid=object_property(user, "viewing");
  char* grab_uid=viewing_item_uid(intent.inv_grab_index);
  if(grab_uid){
    edit_inventory_add(grab_uid);
    if(intent.inv_delete){
      if(numlinktypes) edit_delete(viewing_uid, linktypes[intent.inv_grab_index-1], 0);
      else             edit_delete(viewing_uid, "list", intent.inv_grab_index);
    }
  }
  intent.inv_grab_index=0;
  intent.inv_delete=false;
}

// Swiping a header/button right drops the top inventory item into the viewed object
static void apply_drop_control(void){
  char* drop_uid = object_property_get_n(user, "inventory:list", 1);
  if(drop_uid){
    char* viewing_uid=object_property(user, "viewing");
    if(intent.inv_drop_control==LIST_ADD_NEW_TOP) edit_list_prepend(viewing_uid, "list", drop_uid);
    else
    if(intent.inv_drop_control==LIST_ADD_NEW_BOT) edit_list_append( viewing_uid, "list", drop_uid);
    else
    if(intent.inv_drop_control==RAW_HEAD){
      char propname[128];
      if(object_property_contains(user, "viewing:is", "list")){
        snprintf(propname, 128, "list");
      }
      else sprintf_propname_from_inv_is(propname, 128);
      edit_list_prepend(viewing_uid, propname, drop_uid);
    }
    edit_inventory_remove_first();
  }
  intent.inv_drop_control=0;
}

// Swiping an item right drops the top inventory item into that item
static void apply_drop_index(void){
  char* drop_uid = object_property_get_n(user, "inventory:list", 1);
  if(drop_uid){
    char* into_uid = viewing_item_uid(intent.inv_drop_index);
    if(into_uid){
      char targetis[64];
      if(numlinktypes) snprintf(targetis, 64, "viewing:%s:is",      linktypes[intent.inv_drop_index-1]);
      else             snprintf(targetis, 64, "viewing:list:%d:is", intent.inv_drop_index);

      char propname[128];
      if(object_property_contains(user, targetis, "list")){
        snprintf(propname, 128, "list");
      }
      else sprintf_propname_from_inv_is(propname, 128);

      edit_list_prepend(into_uid, propname, drop_uid);
      edit_inventory_remove_first();
    }
  }
  intent.inv_drop_index=0;
}

static void apply_bcs_set(void){
  char* viewing_uid=object_property(user, "viewing");
  if(intent.bcs_set_control == BCS_B) edit_set_int(viewing_uid, "brightness", intent.bcs_set_brightness);
  if(intent.bcs_set_control == BCS_C) edit_set_int(viewing_uid, "colour",     intent.bcs_set_colour);
  if(intent.bcs_set_control == BCS_S) edit_set_int(viewing_uid, "softness",   intent.bcs_set_softness);
  intent.bcs_set_control=0;
}

// Returns true if the swipe state should be reset once this evaluation has
// drawn (the swipe feedback is still shown for this frame).

static bool apply_edit_intents(void){
  if(add_this_word && showing_title_editor){ apply_title_word();   return false; }
  if(add_this_word)                        { apply_text_word();    return false; }
  if(del_this_word)                        { apply_delete_word();  return false; }
  if(intent.inv_grab_control)              { apply_grab_control(); return true;  }
  if(intent.inv_grab_index)                { apply_grab_index();   return true;  }
  if(intent.inv_drop_control)              { apply_drop_control(); return true;  }
  if(intent.inv_drop_index)                { apply_drop_index();   return true;  }
  if(intent.bcs_set_control)               { apply_bcs_set();      return false; }
  return false;
}

// -------------------- Evaluation --------------------------

static bool do_evaluate_user_2d(object* usr, uint8_t user_event);

bool evaluate_user_2d(object* usr, void* user_event_) {
  uint8_t user_event = (uint8_t)(uint32_t)user_event_;

  if(!display_on) return true;

/*
  USER_EVENT_NONE_AL  rate limit 250ms
  USER_EVENT_INITIAL  happens once, allowed in
  USER_EVENT_BUTTON   happens occasionally, allowed in
  USER_EVENT_TOUCH    top priority, exclusive to others
  USER_EVENT_LOG      rate limit 500ms
*/

  uint32_t current_time=(uint32_t)time_ms();

#ifdef LOG_USER_WORK
  log_write("%ld ue=%ld al=%s\n", current_time, user_event, object_property_values(usr, "Alerted:is"));
#endif

  static uint32_t time_of_last_user_eval=0;
  uint32_t time_since_last_user_eval = current_time - time_of_last_user_eval;

  bool non_touch_event_other_than_back  = (user_event!=USER_EVENT_TOUCH    && user_event!=USER_EVENT_BUTTON);
  bool non_touch_event_while_touch_down = (non_touch_event_other_than_back && user_in.touched);
  bool alerts_too_fast                  = (user_event==USER_EVENT_NONE_AL  && time_since_last_user_eval < 250);
  bool logs_too_fast                    = (user_event==USER_EVENT_LOG      && time_since_last_user_eval < 500);

  bool rate_limiting_this_one = non_touch_event_while_touch_down || alerts_too_fast || logs_too_fast;

  if(rate_limiting_this_one){
    if(!pending_user_event_time) pending_user_event_time = current_time+130;
    pending_user_event |= (user_event==USER_EVENT_NONE_AL)? USER_EVENT_NONE: user_event;
    return true;
  }
  time_of_last_user_eval=current_time;

  // REVISIT: was disabling touch for this before...
  bool go_on = do_evaluate_user_2d(usr, user_event);
  // REVISIT: ...and enabling it again

#ifdef LOG_USER_WORK
  log_write("%ld %ld\n", current_time, (uint32_t)time_ms()-current_time);
#endif

  return go_on;
}

vec3  camera_pos = { 0.0f, 0.0f, 0.0f };
float camera_yaw = 0.0f;

static bool do_evaluate_user_2d(object* usr, uint8_t user_event){
  static bool first_time=true;
  if(first_time){
    reset_viewing_state_variables();
    first_time=false;
  }
  if(user_event==USER_EVENT_BUTTON){
    if(button_pressed) navigate_back();
  }

  apply_selection_intents();

  bool reset_swipe=apply_edit_intents();

  // -------------------------------------------------

  uint64_t pre_render_time=time_ms();

  // -------------------------------------------------

  uint8_t root_g2d_node = g2d_node_create(0, 0,0, G2D_WIDTH, G2D_HEIGHT, 0,0,0);

  draw_by_type("viewing", root_g2d_node);

  show_g2d_log(root_g2d_node);

#ifdef DO_G3D
  static float angle =  0.00f; angle += 0.01f;
  static float sph_y = -3.50f; sph_y += 0.03f;

  float g2d_aspect = (1.0f * G2D_WIDTH / G2D_HEIGHT);

  const float z_back = (g2d_aspect > 1.0f) ? 0.0f : 2.0f;

  const cuboid scene[] = {
      // position                          half_size                  rotation UI     sphere
      { {-0.75f,  0.33f, -2.5f - z_back }, { g2d_aspect, 1.0f, 0.02f }, 0.0f,  true,  false },
      { { 3.30f, -2.50f, -5.0f - z_back }, { 1.00f,      0.7f, 0.02f }, angle, true,  false },
      { { 2.80f,  1.00f, -5.0f - z_back }, { 0.80f,      0.2f, 0.8f  }, angle, false, false },
      { { 2.40f,  0.00f, -3.0f - z_back }, { 0.30f,      0.3f, 0.3f  }, angle, false, false },
      { { 0.00f,  sph_y, -5.0f - z_back }, { 0.30f,      0.3f, 0.3f  }, 0.0f , false, true  },
  };

  const size_t scene_count = sizeof(scene) / sizeof(scene[0]);

  if(!g3d_set_scene(scene, scene_count, camera_pos, camera_yaw)){
    log_write("couldn't set scene\n");
  }
  else g3d_render(face_on);
#else
  g2d_render(true);
#endif

  // -------------------------------------------------

  uint64_t post_render_time=time_ms();

  static uint8_t renders = 0; renders++;
  static uint64_t last_render_time = 0;
  uint64_t time_since_last = post_render_time - last_render_time;
  if(time_since_last > 1000){
     fps = renders * 1000 / time_since_last;
     max_fps = 1000.0f / ( post_render_time - pre_render_time );
     renders = 0;
     last_render_time = post_render_time;
  }

  // -------------------------------------------------

  if(reset_swipe){
    swipe_control=0;
    swipe_index=0;
    swipe_offset=0;
  }
  return true;
}

