#include "app.h"

// What a message replies to, on a screen of its own, so that the chat stays where it is. The phone asks the bridge
// for it, as it may be older than all messages here. A long one goes by whole screens, like a chat.

#define TOP 6     // above the name
#define LEFT 7
#define ROOM (VIEW_H - PBL_IF_ROUND_ELSE(0, 14))  // for lines: on a rectangular screen the arrow is below them

static Window *s_window;
static Layer *s_frame, *s_view, *s_content;
static int32_t s_message = -1;  // the reply
static char *s_text;            // NULL: there is only a note
static StringId s_note;
static bool s_own;
static uint32_t s_at;
static char s_sender[SENDER_LEN];
static int16_t s_y;             // where the name is
static int s_page, s_pages = 1;

static GRect prv_line(int16_t y, int16_t h) {
  if (y % VIEW_H + h * 6 / 5 > ROOM) {  // letters hang a bit below their line
    y += VIEW_H - y % VIEW_H + TOP;
  }
#if defined(PBL_ROUND)
  const int16_t inset = round_inset_in(FLOW, HEAD_H + y % VIEW_H, HEAD_H + y % VIEW_H + h);
  return GRect(inset, y, PBL_DISPLAY_WIDTH - 2 * inset, h);
#else
  return GRect(LEFT, y, PBL_DISPLAY_WIDTH - 2 * LEFT, h);
#endif
}

static int16_t prv_end(int16_t y) {
  y += look()->small_h + 2;
  return y + rich_height(s_text, look()->text, look()->text_h, y, prv_line) + look()->text_h / 5;
}

static void prv_layout(void) {
  s_y = TOP;
  s_page = 0;
  s_pages = 1;
  if (s_text) {
    const int16_t end = prv_end(s_y);
    s_pages = (end + VIEW_H - 1) / VIEW_H;
#if defined(PBL_ROUND)
    // In the middle, where the screen is wide, if it fits there
    const int16_t middle = TOP + (VIEW_H - end) / 2;
    if (end < VIEW_H && prv_end(middle) <= VIEW_H) {
      s_y = middle;
    }
#endif
  }
  layer_set_frame(s_content, GRect(0, 0, PBL_DISPLAY_WIDTH, s_pages * VIEW_H));
  layer_mark_dirty(s_frame);
}

static void prv_turn(int by) {
  activity();
  const int page = s_page + by;
  if (page < 0 || page >= s_pages) {
    return;
  }
  s_page = page;
  layer_set_frame(s_content, GRect(0, -page * VIEW_H, PBL_DISPLAY_WIDTH, s_pages * VIEW_H));
  layer_mark_dirty(s_frame);
}

// --- drawing ---

static void prv_draw_frame(Layer *layer, GContext *ctx) {
  graphics_context_set_fill_color(ctx, colours()->accent);
  graphics_fill_rect(ctx, GRect(0, 0, PBL_DISPLAY_WIDTH, HEAD_H), 0, GCornerNone);
  graphics_context_set_text_color(ctx, colours()->on_accent);
  graphics_draw_text(ctx, str(S_ORIGINAL), fonts_get_system_font(HEAD_FONT), GRect(LEFT, PBL_IF_ROUND_ELSE(8, BIG ? -1 : -2), PBL_DISPLAY_WIDTH - 2 * LEFT, HEAD_H),
                     GTextOverflowModeTrailingEllipsis, PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft), NULL);
  if (s_page + 1 < s_pages) {  // it goes on
    const int16_t u = 6, x = PBL_IF_ROUND_ELSE(PBL_DISPLAY_WIDTH / 2, look_left() ? 14 : PBL_DISPLAY_WIDTH - 14), y = PBL_DISPLAY_HEIGHT - PBL_IF_ROUND_ELSE(13, 9);
    graphics_context_set_stroke_color(ctx, colours()->mark);
    graphics_context_set_stroke_width(ctx, BIG ? 3 : 2);
    graphics_draw_line(ctx, GPoint(x - u, y - u / 2), GPoint(x, y + u / 2));
    graphics_draw_line(ctx, GPoint(x + u, y - u / 2), GPoint(x, y + u / 2));
  }
}

static void prv_draw_content(Layer *layer, GContext *ctx) {
  if (!s_text) {
    const int16_t h = 3 * look()->title_h + 6, inset = PBL_IF_ROUND_ELSE(24, LEFT);
    graphics_context_set_text_color(ctx, colours()->text);
    graphics_draw_text(ctx, str(s_note), fonts_get_system_font(look()->title), GRect(inset, (VIEW_H - h) / 2 - 4, PBL_DISPLAY_WIDTH - 2 * inset, h),
                       GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    return;
  }
  char when[12], line[SENDER_LEN + 16];
  format_time(when, sizeof(when), s_at);
  snprintf(line, sizeof(line), "%s  %s", s_own ? str(S_YOU) : s_sender, when);
  GRect box = prv_line(s_y, look()->small_h);
  box.origin.y -= look()->small_h / 10;
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(s_own ? colours()->own_name : colours()->name, GColorBlack));
  graphics_draw_text(ctx, line, fonts_get_system_font(look()->small), box, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  graphics_context_set_text_color(ctx, colours()->text);
  rich_draw(ctx, layer, s_text, look()->text, look()->text_h, s_y + look()->small_h + 2, prv_line, s_own, HEAD_H, HEAD_H + VIEW_H);
}

// --- buttons and touch ---

static void prv_up(ClickRecognizerRef ref, void *context) {
  prv_turn(-1);
}

static void prv_down(ClickRecognizerRef ref, void *context) {
  prv_turn(1);
}

static void prv_clicks(void *context) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 400, prv_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 400, prv_down);
}

#if defined(PBL_TOUCH)
static GPoint s_finger;
static bool s_touched;

static void prv_touch(const TouchEvent *event, void *context) {
  if (event->type == TouchEvent_Touchdown) {
    activity();
    s_finger = GPoint(event->x, event->y);
    s_touched = !event->non_navigational;
  } else if (event->type == TouchEvent_Liftoff && s_touched) {  // else the finger that opened this
    s_touched = false;
    const int16_t x = event->x - s_finger.x, y = event->y - s_finger.y;
    if (x > PBL_DISPLAY_WIDTH / 4 && abs(y) < x) {
      window_stack_remove(s_window, true);  // swiped right, as everywhere
    } else if (abs(y) > VIEW_H / 5) {
      prv_turn(y < 0 ? 1 : -1);
    }
  }
}
#endif

// --- window ---

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_view = layer_create(GRect(0, HEAD_H, PBL_DISPLAY_WIDTH, VIEW_H));
  s_content = layer_create(GRect(0, 0, PBL_DISPLAY_WIDTH, VIEW_H));
  s_frame = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_content, prv_draw_content);
  layer_set_update_proc(s_frame, prv_draw_frame);
  layer_add_child(s_view, s_content);
  layer_add_child(root, s_view);
  layer_add_child(root, s_frame);
  window_set_click_config_provider(window, prv_clicks);
#if defined(PBL_TOUCH)
  window_set_touch_bridge_disabled(window, true);
#endif
  prv_layout();
}

static void prv_appear(Window *window) {
#if defined(PBL_TOUCH)
  s_touched = false;
  touch_service_subscribe(prv_touch, NULL);
#endif
}

static void prv_disappear(Window *window) {
#if defined(PBL_TOUCH)
  touch_service_unsubscribe();
#endif
}

static void prv_forget(void) {
  rich_forget();  // it knows texts by their address, and the next one may get the same
  free(s_text);
  s_text = NULL;
}

static void prv_unload(Window *window) {
  layer_destroy(s_content);
  layer_destroy(s_view);
  layer_destroy(s_frame);
  prv_forget();
  window_destroy(window);
  s_window = NULL;
}

bool original_window_open(void) {
  return s_window;
}

static void prv_show_note(StringId note) {
  prv_forget();
  s_note = note;
  if (window_is_loaded(s_window)) {
    prv_layout();
    layer_mark_dirty(s_content);
  }
}

void original_received(int32_t message, StringId failed, bool own, uint32_t at, const char *sender, const char *text, size_t length) {
  if (!s_window || message != s_message) {
    return;
  }
  prv_show_note(failed);
  if (!text || !(s_text = malloc(length + 1))) {
    return;
  }
  memcpy(s_text, text, length);
  s_text[length] = '\0';
  s_own = own;
  s_at = at;
  utf8_copy(s_sender, sender, sizeof(s_sender));
  if (window_is_loaded(s_window)) {
    prv_layout();
    layer_mark_dirty(s_content);
  }
}

void original_unreachable(void) {
  if (s_window && !s_text) {
    prv_show_note(S_NO_PHONE);
  }
}

void original_window_push(int32_t chat, int32_t message) {
  if (s_window) {
    return;
  }
  s_message = message;
  s_note = S_LOADING;
  s_window = window_create();
  window_set_background_color(s_window, colours()->back);
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .appear = prv_appear, .disappear = prv_disappear, .unload = prv_unload});
  window_stack_push(s_window, true);
  comm_original(chat, message);
}
