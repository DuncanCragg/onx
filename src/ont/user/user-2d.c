#include "user-2d-internal.h"
#include "user-2d-limit.h"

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

static void show_g2d_log(uint16_t root_g2d_node){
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

// -------------------- State of the page being viewed --------------------
//
// Declared in user-2d-internal.h. It's all about how the current page is being
// shown and handled, so it's cleared together on navigating to another page.

page_state page;

static void page_init(page_state* p){

  g2d_scroll_reset(&p->scroll);
  g2d_edge_swipe_reset(&p->back_swipe);
  g2d_swipe_reset(&p->swipe);
  g2d_slide_reset(&p->slide);
  g2d_axis_lock_reset(&p->axis_lock);

  g2d_slider_reset(&p->b_slider);
  g2d_slider_reset(&p->c_slider);
  g2d_slider_reset(&p->s_slider);
  p->bcs_set.control=0;

  p->links.num=0;

  editor_reset(&p->editor);
}

// The text editing and keyboard state is defined in the keyboard code, so
// everything this file knows about it is here.

static void page_reset(void){

  page_init(&page);

  // anything still queued, or in progress, was aimed at the old page
  g2d_touch_cancel();
}

uint8_t fps = 111;
float   max_fps = 111;

// -------------------- Actions --------------------------
//
// What touching things does. The *_ev handlers call these straight from the
// touch events. That's fine because g2d_touch_process() is called from inside
// do_evaluate_user_2d(), i.e. the handlers run inside the user's evaluator,
// which is where ONN allows the user object, and the edit-rule objects, to
// be changed.

// A swiped item stays displaced until it has been drawn once more, so it
// doesn't snap back before the data has caught up with what was done to it.
static bool swipe_reset_after_draw=false;

static object* current_user=0;

object* user(void){ return current_user; }

static char* viewing_object_type(void) {
  if(is_a("viewing", "chat group")) return "chat group";
  return object_property_get_n(user(), "viewing:type", 1);
}

static char* inventory_object_type(void) {
  return object_property_get_n(user(), "inventory:type", 1);
}

// The uid of what's at `index` in the viewed object: a linked object if it's
// showing link types, else the nth list entry. Null if there isn't one.
static char* viewing_item_uid(uint16_t index){
  if(page.links.num){
    if(index < 1 || index > page.links.num) return 0;
    return object_pathpair(user(), "viewing", page.links.types[index-1]);
  }
  return object_property_get_n(user(), "viewing:list", index);
}

// ---- Navigation ----
//
// The user object's "history" lists the pages we came from, most recent last,
// and `saved` remembers how each was being shown, so going back returns to the
// same scroll position and slide (see user-2d-util.h). Both are kept to
// USER_2D_HISTORY_MAX.

static saved_pages saved;

// Drop the oldest history until it fits. If ONN doesn't shrink the list when
// the first entry is removed, give up rather than loop; it just stays long.

static void history_trim(void){
  uint16_t len=object_property_length(user(), "history");
  while(len > USER_2D_HISTORY_MAX){
    object_property_set_n(user(), "history", 1, 0);
    uint16_t now=object_property_length(user(), "history");
    if(now >= len) break;
    len=now;
  }
}

// About to leave the page we're on, which is viewing_uid: remember it, and how
// it's being shown, to come back to it.
static void history_push(char* viewing_uid){
  editor_commit();
  object_property_add(user(), "history", viewing_uid);
  saved_pages_push(&saved, viewing_uid, page.scroll.offset, &page.slide);
  history_trim();
}

static void navigate_back(void){

  editor_commit();

  if(g2d_slide_is_slid(&page.slide)){
    g2d_slide_reset(&page.slide);
    return;
  }

  saved_page restore;
  bool have_restore=false;
  uint16_t histlen=object_property_length(user(), "history");
  if(histlen){
    char* viewing_uid = object_property_get_n(user(), "history", histlen);
    have_restore = saved_pages_pop(&saved, viewing_uid, &restore);
    object_property_set_n(user(), "history", histlen, 0);
    object_property_set(user(), "viewing", viewing_uid);
  }
  else{
    char* viewing_uid=object_property(user(), "viewing");
    history_push(viewing_uid);
    object_property_set(user(), "viewing", homeuid);
  }
  page_reset();
  if(have_restore){
    page.scroll.offset=restore.scroll_offset;
    page.slide=restore.slide;
  }
}

bool user_can_change_path(char* path, char* marker) {
  if(!path || !*path) {
    return false;
  }
  char* user_owner = object_get_owner(user());
  if(!user_owner) {
    return false;
  }
  if(object_pathpair_is(user(), path, "Owner", user_owner)) {
    return true;
  }
  if(!marker || !*marker) {
    return false;
  }
  return object_pathpair_contains(user(), path, "type", marker);
}

static object* create_new_object_like_others() {

  char* newtype="list changeable";

  if(is_a("viewing", "chat group") ||
     is_a("viewing", "message list") ||
     is_a("viewing:list:1", "message")){
    newtype="message";
  }
  else if(is_a("viewing", "para")){
    newtype="para editable";
  }
  else{
    uint16_t ll = object_property_length(user(), "viewing:list");
    if(ll==0){
      newtype="para editable";
    }
    else{
      if(is_a("viewing:list:1", "para !list")){

        newtype="para editable";
      }
    }
  }

  object* r=object_new(0, 0, newtype);

  if(!strcmp(newtype, "para editable")){
    object_set_evaluator(r, "eval_para");
    object_property_set(r, "ver-edit", "1");
    object_property_set(r, "text", "--");
  }
  else{
    object_set_evaluator(r, "eval_change");
  }

  if(r) object_activate(r);

  return r;
}

static void add_new_list_item(uint16_t control){
  if(!user_can_change_path("viewing", "changeable")) {
    return;
  }
  char* viewing_uid=object_property(user(), "viewing");
  object* o = create_new_object_like_others();
  char* new_uid = o? object_property(o, "UID"): 0;

  if(new_uid && viewing_uid){
    if(control==LIST_ADD_NEW_TOP) change_list_prepend(user(), "viewing", viewing_object_type(), "list", new_uid);
    else                          change_list_append( user(), "viewing", viewing_object_type(), "list", new_uid);
  }
}

static void view_selected_property(uint16_t prop_index, uint16_t index){
  char propnameesc[64];
  object_property_key_esc(user(), "viewing:", prop_index, propnameesc, 64);
  char* sel_uid=object_pathpair_get_n(user(), "viewing", propnameesc, index);
  if(sel_uid && is_uid(sel_uid)){
    char* viewing_uid=object_property(user(), "viewing");
    history_push(viewing_uid);
    object_property_set(user(), "viewing", sel_uid);
    page_reset();
  }
}

static void view_selected_item(uint16_t index){
  char* viewing_uid=object_property(user(), "viewing");
  char* sel_uid=viewing_item_uid(index);
  if(sel_uid){
    history_push(viewing_uid);
    object_property_set(user(), "viewing", sel_uid);
    page_reset();
  }
}

void act_back(void){
  navigate_back();
}

// A tap: on a button (control), on a property value in the raw view
// (prop_index, index), or on a list item or link (index).

void act_tap(uint16_t control, uint16_t prop_index, uint16_t index){
  if(control)         add_new_list_item(control);
  else
  if(prop_index)      view_selected_property(prop_index, index);
  else
  if(index)           view_selected_item(index);
}

// Keyboard

// ---- Swipes: the inventory ----

// Swiping a header/button left puts the viewed object itself in the inventory
void act_grab_control(void){
  char* viewing_uid=object_property(user(), "viewing");
  change_list_prepend(user(), "inventory", inventory_object_type(), "list", viewing_uid);
  swipe_reset_after_draw=true;
}

// Swiping an item left puts it in the inventory, and further left deletes it
void act_grab_index(uint16_t index, bool delete_too){
  if(delete_too) {
    if(!user_can_change_path("viewing", "changeable")) {
      delete_too = false;
    }
  }
  char* grab_uid=viewing_item_uid(index);
  if(grab_uid){
    change_list_prepend(user(), "inventory", inventory_object_type(), "list", grab_uid);
    if(delete_too){
      if(page.links.num) change_delete_at(user(), "viewing", viewing_object_type(), page.links.types[index-1], 0);
      else               change_delete_at(user(), "viewing", viewing_object_type(), "list", index);
    }
  }
  swipe_reset_after_draw=true;
}

static void sprintf_propname_from_inv_is(char* propname, uint16_t len){
  if(!len) return;
  uint16_t ln=object_property_length(user(), "inventory:list:1:type");
  uint16_t s=0;
  for(uint16_t j=1; j <= ln; j++){
    char type_path[MAX_PATH_LEN];
    if(!snprintf_ok(type_path, sizeof(type_path),
                    "inventory:list:1:type:%u", (unsigned)j)) break;
    if(object_property_is(user(), type_path, "editable") ||
       object_property_is(user(), type_path, "changeable")) continue;
    char* type=object_property_get_n(user(), "inventory:list:1:type", j);
    s+=snprintf(propname+s, len-s, "%s", type);
    if(s>=len) break; // snprintf returns the untruncated length
    s+=snprintf(propname+s, len-s, "-");
    if(s>=len) break;
  }
  if(s==0)       propname[0]=0;     // nothing added: was a write before the buffer
  else if(s<len) propname[s-1]=0;   // strip the trailing "-"
  else           propname[len-1]=0; // truncated
}

// Swiping a header/button right drops the top inventory item into the viewed object
void act_drop_control(uint16_t control){
  if(!user_can_change_path("viewing", "changeable")) {
    swipe_reset_after_draw = true;
    return;
  }
  char* drop_uid = object_property_get_n(user(), "inventory:list", 1);
  if(drop_uid){
    if(control==LIST_ADD_NEW_TOP) change_list_prepend(user(), "viewing", viewing_object_type(), "list", drop_uid);
    else
    if(control==LIST_ADD_NEW_BOT) change_list_append( user(), "viewing", viewing_object_type(), "list", drop_uid);
    else
    if(control==RAW_HEAD){
      char propname[128];
      if(object_property_contains(user(), "viewing:type", "list")){
        snprintf(propname, 128, "list");
      }
      else sprintf_propname_from_inv_is(propname, 128);

      change_list_prepend(user(), "viewing", viewing_object_type(), propname, drop_uid);
    }
    change_delete_at(user(), "inventory", inventory_object_type(), "list", 1);
  }
  swipe_reset_after_draw=true;
}

// Swiping an item right drops the top inventory item into that item
void act_drop_index(uint16_t index){
  char* drop_uid = object_property_get_n(user(), "inventory:list", 1);
  if(drop_uid){
    char* into_uid = viewing_item_uid(index);
    if(into_uid){
      char into_path[MAX_PATH_LEN];
      bool path_ok = page.links.num?
        snprintf_ok(into_path, sizeof(into_path), "viewing:%s",
                    page.links.types[index-1]):
        snprintf_ok(into_path, sizeof(into_path), "viewing:list:%u", index);

      bool can_change = false;
      if(path_ok) {
        can_change = user_can_change_path(into_path, "changeable");
      }
      if(can_change) {
        char propname[128];
        if(object_pathpair_contains(user(), into_path, "type", "list")){
          snprintf(propname, sizeof(propname), "list");
        }
        else{
          sprintf_propname_from_inv_is(propname, sizeof(propname));
        }

        char* into_type = object_pathpair_get_n(user(), into_path, "type", 1);
        change_list_prepend(user(), into_path, into_type, propname, drop_uid);
        change_delete_at(user(), "inventory", inventory_object_type(), "list", 1);
      }
    }
  }
  swipe_reset_after_draw=true;
}

// ---- Applied after the touch events have all been processed ----

// A slider drag makes many small changes, so the handler only keeps the
// latest value, and it's applied once here rather than once per touch event.

static void apply_bcs_set(void){
  if(!page.bcs_set.control) return;
  if(!user_can_change_path("viewing", "changeable")) {
    page.bcs_set.control = 0;
    return;
  }
  if(page.bcs_set.control == BCS_B) change_set_int(user(), "viewing", viewing_object_type(), "brightness", page.bcs_set.brightness);
  if(page.bcs_set.control == BCS_C) change_set_int(user(), "viewing", viewing_object_type(), "colour",     page.bcs_set.colour);
  if(page.bcs_set.control == BCS_S) change_set_int(user(), "viewing", viewing_object_type(), "softness",   page.bcs_set.softness);
  page.bcs_set.control=0;
}

// -------------------- Evaluation --------------------------

#define NO_LOG_USER_WORK // DO_LOG_USER_WORK

static bool do_evaluate_user_2d(object* usr, uint8_t user_event);

bool evaluate_user_2d(object* usr, void* user_event_) {
  uint8_t user_event = (uint8_t)(uint32_t)user_event_;

  if(!display_on){
    g2d_touch_flush(); // else g2d_pending() would stay true and keep waking us
    return true;
  }

  uint32_t current_time=(uint32_t)time_ms();

#ifdef DO_LOG_USER_WORK
  char alerted_types[128];
  char* alerted_type_values=object_property_values_into(usr,"Alerted:type",
                                                alerted_types,sizeof(alerted_types));
  log_write("%ld ue=%ld al=%s\n", current_time, user_event,
            alerted_type_values? alerted_type_values: "");
#endif

/*
  USER_EVENT_NONE_AL  rate limit 250ms, from the last such evaluation
  USER_EVENT_INITIAL  happens once, allowed in
  USER_EVENT_BUTTON   happens occasionally, allowed in
  USER_EVENT_TOUCH    top priority, exclusive to others
  USER_EVENT_LOG      rate limit 500ms, from the last such evaluation

  (see user-2d-limit.h)
*/
#define DO_USER_2D_THROTTLING // DO_USER_2D_THROTTLING
#ifdef DO_USER_2D_THROTTLING
  static user_eval_times eval_times;

  uint32_t retry_at = user_event_throttle(user_event, current_time, user_in.touched, &eval_times);

  if(retry_at){
    if(!pending_user_event_time || retry_at < pending_user_event_time) pending_user_event_time = retry_at;
    pending_user_event |= (user_event==USER_EVENT_NONE_AL)? USER_EVENT_NONE: user_event;
#ifdef DO_LOG_USER_WORK
    log_write("%ld %ld (throttled event)\n", current_time, (uint32_t)time_ms()-current_time);
#endif
    return true;
  }
#endif

  // Helpers reach this evaluator's transaction shadow through user().
  current_user=usr;
  bool go_on = do_evaluate_user_2d(usr, user_event);
  current_user=0;

#ifdef DO_LOG_USER_WORK
  log_write("%ld %ld\n", current_time, (uint32_t)time_ms()-current_time);
#endif

  return go_on;
}

vec3  camera_pos = { 0.0f, 0.0f, 0.0f };
float camera_yaw = 0.0f;

static bool do_evaluate_user_2d(object* usr, uint8_t user_event){
  static bool first_time=true;
  if(first_time){
    page_reset();
    first_time=false;
  }

  // Run the touch handlers. They act on what was touched straight away, as we're
  // inside the user's evaluator. Anything the handlers navigate away from
  // flushes the rest of the queue, as it was aimed at the old page.

  bool touch_handled=g2d_touch_process();

  if(user_event==USER_EVENT_BUTTON){
    if(button_pressed) navigate_back();
  }

  apply_bcs_set();

  // a touch that hit nothing when face-on changes nothing, so no need to redraw
#ifdef DO_G3D
  if(user_event==USER_EVENT_TOUCH && face_on && !touch_handled) return true;
#else
  if(user_event==USER_EVENT_TOUCH && !touch_handled) return true;
#endif

  // -------------------------------------------------

  uint64_t pre_render_time=time_ms();

  // -------------------------------------------------

  uint16_t root_g2d_node = g2d_scene_begin();

  draw_by_type("viewing", root_g2d_node);

  draw_back_edge(root_g2d_node);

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

  if(swipe_reset_after_draw){
    g2d_swipe_reset(&page.swipe);
    swipe_reset_after_draw=false;
  }
  return true;
}
