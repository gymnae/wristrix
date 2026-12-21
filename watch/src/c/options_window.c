#include "app.h"

// Two lists: the quick replies, and what can be done with one message

static Window *s_window, *s_actions;
static MenuLayer *s_menu, *s_actions_menu;
static Options s_options;  // what the open list has, or the reactions of the other: a copy, as new ones may arrive meanwhile
static void (*s_picked)(const char *text);

static void prv_appear(Window *window) {
  touch_watch(true);
}

static void prv_disappear(Window *window) {
  touch_watch(false);
}

static uint16_t prv_rows(MenuLayer *menu, uint16_t section, void *context) {
  return s_options.count;
}

static int16_t prv_height(MenuLayer *menu, MenuIndex *index, void *context) {
  return look_row_height(false, menu_layer_is_index_selected(menu, index)) + 4;
}

static void prv_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  look_draw_row(ctx, cell, s_options.items[index->row], NULL, GColorClear);
}

static void prv_select(MenuLayer *menu, MenuIndex *index, void *context) {
  char text[OPTION_LEN];
  activity();
  if (touch_is_single()) {
    return;
  }
  utf8_copy(text, s_options.items[index->row], sizeof(text));
  window_stack_remove(s_window, false);
  s_picked(text);
}

static void prv_moved(MenuLayer *menu, MenuIndex to, MenuIndex from, void *context) {
  activity();
}

static void prv_load(Window *window) {
  s_menu = menu_layer_create(layer_get_bounds(window_get_root_layer(window)));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_rows, .get_cell_height = prv_height, .draw_row = prv_row, .select_click = prv_select, .selection_changed = prv_moved});
  look_setup_menu(s_menu, window);
}

static void prv_unload(Window *window) {
  menu_layer_destroy(s_menu);
  window_destroy(window);
  s_window = NULL;
}

// Shows what is in s_options
static void prv_push(void (*picked)(const char *text)) {
  s_picked = picked;
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .appear = prv_appear, .disappear = prv_disappear, .unload = prv_unload});
  window_stack_push(s_window, true);
}

void options_window_push(const Options *options, void (*picked)(const char *text)) {
  if (!s_window) {
    s_options = *options;
    prv_push(picked);
  }
}

// --- one message ---

typedef enum { ROW_PHOTO, ROW_ORIGINAL, ROW_SPEAK, ROW_TYPE, ROW_QUICK, ROW_REPLY, ROW_REACTIONS } Row;  // reactions are the last ones

static const uint8_t s_labels[] = {S_VIEW, S_SHOW_ORIGINAL, S_SPEAK, S_TYPE, S_QUICK, S_REPLY};
static int32_t s_chat, s_message;
static int32_t s_answer_to;  // 0: what is written goes to the chat, else it is a reply to this message
static uint8_t s_pic_w, s_pic_h;
static uint8_t s_rows[ROW_REACTIONS];  // only what can be done here
static int s_row_count;

static uint16_t prv_action_rows(MenuLayer *menu, uint16_t section, void *context) {
  return s_row_count + s_options.count;
}

static void prv_action_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  const int row = index->row;
  look_draw_row(ctx, cell, row < s_row_count ? str(s_labels[s_rows[row]]) : s_options.items[row - s_row_count], NULL, GColorClear);
}

static void prv_quick_picked(const char *text) {
  reply_text(s_chat, s_answer_to, text);
}

// The ways to write something
static void prv_write(Row row) {
  if (row == ROW_SPEAK) {
    reply_dictate(s_chat, s_answer_to);
  } else if (row == ROW_TYPE) {
    reply_type(s_chat, s_answer_to);
  } else {
    options_window_push(&g_model.quick, prv_quick_picked);
  }
}

static void prv_way_picked(const char *text) {
  for (Row row = ROW_SPEAK; row <= ROW_QUICK; row++) {
    if (!strcmp(text, str(s_labels[row]))) {
      prv_write(row);
      return;
    }
  }
}

// The same ways again, for a reply to this message
static void prv_reply_push(void) {
  if (s_window) {
    return;
  }
  s_options.count = 0;
  for (Row row = ROW_SPEAK; row <= ROW_QUICK; row++) {
    if ((row != ROW_TYPE || reply_can_type()) && (row != ROW_QUICK || g_model.quick.count)) {
      utf8_copy(s_options.items[s_options.count++], str(s_labels[row]), OPTION_LEN);
    }
  }
  s_answer_to = s_message;
  prv_push(prv_way_picked);
}

static void prv_action_select(MenuLayer *menu, MenuIndex *index, void *context) {
  activity();
  if (touch_is_single()) {
    return;
  }
  const Row row = index->row < s_row_count ? s_rows[index->row] : ROW_REACTIONS;
  if (row == ROW_QUICK && !g_model.quick.count) {
    return;
  }
  char emoji[OPTION_LEN];
  if (row == ROW_REACTIONS) {
    utf8_copy(emoji, s_options.items[index->row - s_row_count], sizeof(emoji));
  }
  window_stack_remove(s_actions, false);
  s_answer_to = 0;
  if (row == ROW_PHOTO) {
    photo_window_push(s_chat, s_message, s_pic_w, s_pic_h);
  } else if (row == ROW_ORIGINAL) {
    original_window_push(s_chat, s_message);
  } else if (row == ROW_REPLY) {
    prv_reply_push();
  } else if (row == ROW_REACTIONS) {
    reply_react(s_chat, s_message, emoji);
  } else {
    prv_write(row);
  }
}

static void prv_actions_load(Window *window) {
  s_actions_menu = menu_layer_create(layer_get_bounds(window_get_root_layer(window)));
  menu_layer_set_callbacks(s_actions_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_action_rows, .get_cell_height = prv_height, .draw_row = prv_action_row, .select_click = prv_action_select,
    .selection_changed = prv_moved});
  look_setup_menu(s_actions_menu, window);
  // Starts on speaking. What there is to look at is above that, the reactions below.
  int speak = 0;
  while (s_rows[speak] != ROW_SPEAK) {
    speak++;
  }
  menu_layer_set_selected_index(s_actions_menu, MenuIndex(0, speak), PBL_IF_ROUND_ELSE(MenuRowAlignCenter, MenuRowAlignNone), false);
}

static void prv_actions_unload(Window *window) {
  menu_layer_destroy(s_actions_menu);
  window_destroy(window);
  s_actions = NULL;
}

void actions_window_push(int32_t chat, const Message *message) {
  if (s_actions) {
    return;
  }
  s_chat = chat;
  s_message = message->id;
  s_pic_w = message->pic_w;
  s_pic_h = message->pic_h;
  s_row_count = 0;
  for (Row row = ROW_PHOTO; row < ROW_REACTIONS; row++) {
    if ((row != ROW_PHOTO || s_pic_h) && (row != ROW_ORIGINAL || (message->flags & FLAG_REPLY)) && (row != ROW_TYPE || reply_can_type())) {
      s_rows[s_row_count++] = row;
    }
  }
  s_options = g_model.reactions;
  s_actions = window_create();
  window_set_window_handlers(s_actions, (WindowHandlers){.load = prv_actions_load, .appear = prv_appear, .disappear = prv_disappear, .unload = prv_actions_unload});
  window_stack_push(s_actions, true);
}
