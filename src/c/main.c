#include <pebble.h>
#include <ctype.h>
#include "utf8_text.h"

//AI: Small spacing values used to lay out the Bobby-like stacked chat view.
#define PADDING 5
#define LABEL_HEIGHT 24
#define TEXT_MEASURE_HEIGHT 12000
#define BADGE_PAD 4
#define BADGE_RADIUS 2
#define ROW_HEIGHT 30
#define TOGGLE_W 24
#define TOGGLE_H 12
#define KNOB_SIZE 8
#define DIVIDER_GAP 6
#define SETTINGS_SCROLL_MARGIN 10
#define HOME_STATS_GAP 5
#define HOME_TITLE "AI Assistant"
#define HOME_HINT "SELECT speak  UP tools\nDOWN sessions"

#ifdef PBL_COLOR
#define ACCENT_AI     GColorCobaltBlue
#define ACCENT_USER   GColorIslamicGreen
#define ACCENT_ERROR  GColorSunsetOrange
#define ACCENT_SELECT GColorCobaltBlue
#define COLOR_DIM     GColorDarkGray
#else
#define ACCENT_AI     GColorBlack
#define ACCENT_USER   GColorBlack
#define ACCENT_ERROR  GColorBlack
#define ACCENT_SELECT GColorBlack
#define COLOR_DIM     GColorDarkGray
#endif

// Max characters Pebble dictation should store for one spoken prompt.
#define DICTATION_BUFFER_SIZE 512
// Stores the accumulated assistant reply received from the phone.
#define RESPONSE_BUFFER_SIZE 6144
#define CHAT_HISTORY_BUFFER_SIZE 14000
#define STATS_BUFFER_SIZE 512
#define TOOL_HISTORY_PREFIX "[tool] "
#define PERSIST_KEY_FIRST_RUN_ACKNOWLEDGED 1001
#define PERSIST_KEY_VOICE_OPENROUTER 1002
#define PERSIST_KEY_RESPONSE_VIBE 1003
// Stop a custom voice recording automatically after this long.
#define VOICE_MAX_RECORD_MS 60000

// The Microphone API (SDK 4.44) only works on emery, flint and gabbro. basalt, chalk and diorite
// also define PBL_MICROPHONE, but only for dictation, and they define PBL_SDK_FROZEN.
#if defined(PBL_MICROPHONE) && !defined(PBL_SDK_FROZEN)
#define HAS_MIC_STREAM 1
#endif

// Pointers to Pebble UI/session objects created at runtime.
static Window *s_window;
static Window *s_first_run_window;
static ScrollLayer *s_scroll_layer;
static ScrollLayer *s_first_run_scroll_layer;
static StatusBarLayer *s_status_layer;
static Layer *s_scroll_indicator_down;
static TextLayer *s_prompt_label_layer;
static TextLayer *s_prompt_layer;
static TextLayer *s_assistant_label_layer;
static TextLayer *s_assistant_layer;
static Layer *s_history_layer;
static Layer *s_home_layer;
static Layer *s_new_session_layer;
static TextLayer *s_status_message_layer;
static Layer *s_sessions_layer;
static Layer *s_settings_layer;
static DictationSession *s_dictation_session;
static TextLayer *s_first_run_title_layer;
static TextLayer *s_first_run_body_layer;

// These buffers hold the current conversation state shown in the single text view.
static char s_last_prompt[DICTATION_BUFFER_SIZE];
static char s_assistant_response[RESPONSE_BUFFER_SIZE];
static char s_chat_history[CHAT_HISTORY_BUFFER_SIZE];
static char *s_current_ai_response_start = NULL;
static char s_status_text[64];
static char s_stats_text[STATS_BUFFER_SIZE];
static char s_sessions_text[4096];
static bool s_start_dictation_on_appear;
static bool s_show_first_run;
static bool s_show_home = true;
static bool s_request_active;
#define CHAT_REPLY_WAIT_MS 90000
static AppTimer *s_chat_reply_timer;
static void stop_chat_reply_timer(void);
static bool arm_chat_reply_timer(void);
static bool s_auto_follow_chat = true;
static bool s_cancel_pending;
static bool s_clear_session_pending;
static uint32_t s_active_request_id;
static bool s_response_started;
static int32_t s_next_response_chunk;
static bool s_show_settings;
static bool s_show_sessions;
static bool s_show_new_session;
static bool s_new_session_return_home;
static bool s_new_session_return_settings;
static bool s_new_session_return_sessions;
static int s_new_session_selection;
static bool s_settings_return_home;
static int s_settings_selection;
static bool s_location_enabled;
static bool s_openstreetmap_enabled;
static bool s_memory_enabled = true;
static bool s_calculator_enabled = true;
static bool s_search_enabled;
static bool s_weather_enabled = true;
static bool s_choice_enabled = true;
static bool s_timeline_enabled = true;
static bool s_health_enabled;
#ifdef _PBL_API_EXISTS_touch_service_subscribe
static int16_t s_touch_last_y;
#endif

// Choice/menu screen state
#define MAX_CHOICE_OPTIONS 8
#define MAX_CHOICE_TEXT 256
#define CHOICE_MORE_HEIGHT 20
static bool s_show_choice;
static char s_choice_question[MAX_CHOICE_TEXT];
static char s_choice_options[MAX_CHOICE_OPTIONS][MAX_CHOICE_TEXT];
static int s_choice_option_count;
static int s_choice_selection;
static int16_t s_choice_scroll_offset;
static char s_choice_answer_buffer[MAX_CHOICE_TEXT + 8];
static bool s_choice_waiting_dictation;
static bool s_choice_dictation_cancelled;
static Layer *s_choice_layer;

// Custom speech-to-text: stream the microphone to PebbleKit JS, which transcribes it through
// OpenRouter and sends the text back. Falls back to Pebble dictation when it isn't available.
static bool s_voice_openrouter;
static bool s_voice_listening;
static bool s_voice_transcribing;
#ifdef HAS_MIC_STREAM
static bool s_voice_for_choice;
// The full-screen recording UI drawn on top of the app while the mic is in use.
typedef enum { VoiceUiHidden, VoiceUiRecording, VoiceUiWorking, VoiceUiFailed } VoiceUi;
#define VOICE_METER_BARS 7
static VoiceUi s_voice_ui;
static Layer *s_voice_layer;
static bool s_voice_direct;
static bool s_voice_stream_started;
static AppTimer *s_voice_timer;
static AppTimer *s_voice_tick_timer;
#define VOICE_RESPONSE_WAIT_MS 60000
static AppTimer *s_voice_response_timer;
static uint32_t s_voice_attempt_id;
static time_t s_voice_started_at;
static uint8_t s_voice_level;
static char s_voice_failure[48];
static void set_voice_ui(VoiceUi ui);
static void show_voice_failure(const char *message);
static void fail_voice_delivery(const char *message);
static void voice_cancel_timers(void);
static void cancel_voice_recording(void);
#endif
static void start_voice_input(bool for_choice);
#ifdef HAS_MIC_STREAM
#define VOICE_PHONE_WAIT_MS 6000
static bool s_phone_ready;            // PebbleKit JS has sent ToolStates since launch
static bool s_voice_waiting_for_phone;
static bool s_voice_waiting_for_choice;
static AppTimer *s_voice_phone_wait_timer;
#endif
static void handle_voice_transcript(const char *transcript, bool for_choice);

static void update_display(const char *status);
static void clear_watch_session(void);
static void append_chat_history(const char *text);
static bool send_simple_command(uint32_t key, const char *failure_status);
static void toggle_selected_setting(void);
static void open_sessions_screen(void);

static const char *FIRST_RUN_TITLE = "Early access";
static const char *FIRST_RUN_BODY =
  "This app is still a work in progress. Expect rough edges.\n\n"
  "Found a bug? Open the app's store page and use the Source link at the bottom to file an issue on GitHub.\n\n"
  "The store page and GitHub also explain every control.\n\n"
  "SELECT continue";

static bool is_session_header(const char *line) {
  return strncmp(line, "Session ", 8) == 0;
}

static bool is_session_label(const char *line) {
  return strncmp(line, "user:", 5) == 0 || strncmp(line, "assistant:", 10) == 0 || strncmp(line, "User:", 5) == 0 || strncmp(line, "Assistant:", 10) == 0;
}

static int session_label_prefix_length(const char *line) {
  if (strncmp(line, "user:", 5) == 0 || strncmp(line, "User:", 5) == 0) {
    return 5;
  }
  if (strncmp(line, "assistant:", 10) == 0 || strncmp(line, "Assistant:", 10) == 0) {
    return 10;
  }
  return 0;
}

//AI: Measure a single line of text in a given font, returning its content height.
static int16_t measure_text_height(const char *text, GFont font, int16_t width) {
  GSize size = graphics_text_layout_get_content_size(text ? text : "", font,
                                                     GRect(0, 0, width, TEXT_MEASURE_HEIGHT),
                                                     GTextOverflowModeWordWrap, GTextAlignmentLeft);
  return size.h;
}

//AI: Draw a filled, rounded "speaker" badge with white label text. Returns badge height.
static int16_t draw_badge(GContext *ctx, int16_t x, int16_t y, int16_t max_width,
                          const char *label, GColor fill, GFont font, bool draw) {
  GSize text_size = graphics_text_layout_get_content_size(label, font,
                                                          GRect(0, 0, max_width, TEXT_MEASURE_HEIGHT),
                                                          GTextOverflowModeWordWrap, GTextAlignmentLeft);
  int16_t badge_w = text_size.w + (BADGE_PAD * 2);
  int16_t badge_h = text_size.h + BADGE_PAD;
  if (badge_h < 14) {
    badge_h = 14;
  }
  if (draw) {
    graphics_context_set_fill_color(ctx, fill);
    graphics_fill_rect(ctx, GRect(x, y, badge_w, badge_h), BADGE_RADIUS, GCornersAll);
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, label, font, GRect(x + BADGE_PAD, y - 1, text_size.w, text_size.h + 2),
                       GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  }
  return badge_h;
}

//AI: Draw a dotted horizontal divider line across the given width.
static void draw_divider(GContext *ctx, int16_t x, int16_t y, int16_t width, GColor color, bool draw) {
  if (!draw) {
    return;
  }
  graphics_context_set_stroke_color(ctx, color);
  for (int16_t dx = x; dx < x + width; dx += 3) {
    graphics_draw_line(ctx, GPoint(dx, y), GPoint(dx + 1, y));
  }
}

//AI: Draw a sliding toggle switch. Knob right = on, knob left = off.
static void draw_toggle_switch(GContext *ctx, int16_t x, int16_t y, bool on, bool selected) {
  int16_t knob_x = on ? (x + TOGGLE_W - KNOB_SIZE - 2) : (x + 2);
  int16_t knob_y = y + (TOGGLE_H - KNOB_SIZE) / 2;
  int16_t radius = TOGGLE_H / 2;

  GColor track_fill, track_stroke, knob_fill;
  bool fill_track = true;
  if (selected) {
    track_stroke = GColorWhite;
    if (on) {
      track_fill = GColorWhite;
      knob_fill = ACCENT_SELECT;
    } else {
      fill_track = false;
      knob_fill = GColorWhite;
    }
  } else {
    if (on) {
      track_fill = ACCENT_SELECT;
      track_stroke = ACCENT_SELECT;
      knob_fill = GColorWhite;
    } else {
      track_fill = GColorWhite;
      track_stroke = PBL_IF_COLOR_ELSE(COLOR_DIM, GColorBlack);
      knob_fill = PBL_IF_COLOR_ELSE(COLOR_DIM, GColorBlack);
    }
  }

  if (fill_track) {
    graphics_context_set_fill_color(ctx, track_fill);
    graphics_fill_rect(ctx, GRect(x, y, TOGGLE_W, TOGGLE_H), radius, GCornersAll);
  }
  graphics_context_set_stroke_color(ctx, track_stroke);
  graphics_draw_round_rect(ctx, GRect(x, y, TOGGLE_W, TOGGLE_H), radius);
  graphics_context_set_fill_color(ctx, knob_fill);
  graphics_fill_rect(ctx, GRect(knob_x, knob_y, KNOB_SIZE, KNOB_SIZE), KNOB_SIZE / 2, GCornersAll);
}

typedef struct {
  GContext *ctx;
  bool draw;
  int16_t left;
  int16_t right;
  int16_t x;
  int16_t y;
  int16_t line_height;
  GFont body_font;
  GFont bold_font;
  GFont code_font;
} MarkdownLayout;

static int16_t font_line_height(GFont font) {
  return measure_text_height("Ag", font, TEXT_MEASURE_HEIGHT);
}

static int16_t markdown_piece_width(const char *text, GFont font) {
  GSize size = graphics_text_layout_get_content_size(text, font,
                                                     GRect(0, 0, TEXT_MEASURE_HEIGHT, 64),
                                                     GTextOverflowModeWordWrap, GTextAlignmentLeft);
  return size.w;
}

static void markdown_next_line(MarkdownLayout *layout) {
  if (layout->line_height == 0) {
    layout->line_height = font_line_height(layout->body_font);
  }
  layout->y += layout->line_height;
  layout->x = layout->left;
  layout->line_height = 0;
}

static void markdown_draw_piece(MarkdownLayout *layout, const char *piece, GFont font, bool code) {
  if (!piece || !piece[0]) {
    return;
  }

  int16_t available_width = layout->right - layout->left;
  int16_t piece_width = markdown_piece_width(piece, font);
  int16_t piece_height = font_line_height(font);
  if (strcmp(piece, " ") == 0) {
    if (layout->x != layout->left) {
      if (layout->x + piece_width > layout->right) {
        markdown_next_line(layout);
      } else {
        layout->x += piece_width;
      }
    }
    return;
  }

  if (piece_width > available_width) {
    if (layout->x != layout->left) {
      markdown_next_line(layout);
    }
    int16_t wrapped_height = measure_text_height(piece, font, available_width);
    if (layout->draw) {
      graphics_context_set_text_color(layout->ctx, code ? COLOR_DIM : GColorBlack);
      graphics_draw_text(layout->ctx, piece, font,
                         GRect(layout->left, layout->y, available_width, wrapped_height + 2),
                         GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    }
    layout->y += wrapped_height;
    layout->x = layout->left;
    layout->line_height = 0;
    return;
  }

  if (layout->x != layout->left && layout->x + piece_width > layout->right) {
    markdown_next_line(layout);
  }
  // Smaller inline-code text is pushed down so it shares the body text baseline.
  int16_t baseline_offset = 0;
  int16_t body_height = font_line_height(layout->body_font);
  if (piece_height < body_height) {
    baseline_offset = body_height - piece_height;
    piece_height = body_height;
  }
  if (piece_height > layout->line_height) {
    layout->line_height = piece_height;
  }
  if (layout->draw) {
    graphics_context_set_text_color(layout->ctx, code ? COLOR_DIM : GColorBlack);
    int16_t draw_width = piece_width + 3;
    if (draw_width > layout->right - layout->x) {
      draw_width = layout->right - layout->x;
    }
    graphics_draw_text(layout->ctx, piece, font,
                       GRect(layout->x, layout->y + baseline_offset, draw_width,
                             piece_height - baseline_offset + 2),
                       GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  }
  layout->x += piece_width;
}

static bool markdown_has_closer(const char *text, const char *marker) {
  return text && marker && strstr(text, marker) != NULL;
}

static int16_t layout_markdown_inline(GContext *ctx, const char *text, int16_t x, int16_t y,
                                      int16_t width, GFont body_font, GFont bold_font,
                                      GFont code_font, bool draw) {
  MarkdownLayout layout = {
    .ctx = ctx,
    .draw = draw,
    .left = x,
    .right = x + width,
    .x = x,
    .y = y,
    .line_height = 0,
    .body_font = body_font,
    .bold_font = bold_font,
    .code_font = code_font
  };
  bool bold = false;
  bool italic = false;
  bool code = false;
  const char *start = text ? text : "";
  const char *cursor = text ? text : "";

  while (*cursor) {
    // Only ASCII punctuation can be escaped, so paths like C:\Users keep their backslashes.
    if (*cursor == '\\' && (unsigned char)cursor[1] < 0x80 && ispunct((unsigned char)cursor[1])) {
      char escaped[2] = { cursor[1], '\0' };
      markdown_draw_piece(&layout, escaped, bold ? bold_font : body_font, false);
      cursor += 2;
      continue;
    }
    if (code && *cursor == '`') {
      code = false;
      cursor++;
      continue;
    }
    if (!code && *cursor == '`' && markdown_has_closer(cursor + 1, "`")) {
      code = true;
      cursor++;
      continue;
    }
    if (!code && strncmp(cursor, "**", 2) == 0 &&
        (bold || markdown_has_closer(cursor + 2, "**"))) {
      bold = !bold;
      cursor += 2;
      continue;
    }
    if (!code && strncmp(cursor, "__", 2) == 0 &&
        (bold || markdown_has_closer(cursor + 2, "__"))) {
      bold = !bold;
      cursor += 2;
      continue;
    }
    bool emphasis_can_open = *cursor == '*' || cursor == start ||
                             !isalnum((unsigned char)cursor[-1]);
    if (!code && (*cursor == '*' || *cursor == '_') &&
        (italic || (emphasis_can_open && !isspace((unsigned char)cursor[1]) &&
                    cursor[1] != '\0' && strchr(cursor + 1, *cursor) != NULL))) {
      italic = !italic;
      cursor++;
      continue;
    }

    if (isspace((unsigned char)*cursor)) {
      while (isspace((unsigned char)*cursor)) {
        cursor++;
      }
      markdown_draw_piece(&layout, " ", code ? code_font : (bold ? bold_font : body_font), code);
      continue;
    }

    char piece[192];
    size_t length = 0;
    while (cursor[length] != '\0' && !isspace((unsigned char)cursor[length]) &&
           cursor[length] != '`' && cursor[length] != '*' && cursor[length] != '_' &&
           cursor[length] != '\\' && length < sizeof(piece) - 1) {
      length++;
    }
    if (length == 0) {
      length = 1;
    }
    while (length > 1 && ((unsigned char)cursor[length] & 0xC0) == 0x80) {
      length--;
    }
    memcpy(piece, cursor, length);
    piece[length] = '\0';
    GFont font = code ? code_font : (bold ? bold_font : body_font);
    markdown_draw_piece(&layout, piece, font, code);
    cursor += length;
  }

  if (layout.line_height == 0) {
    layout.line_height = font_line_height(body_font);
  }
  return (layout.y - y) + layout.line_height;
}

static bool is_numbered_list_line(const char *line, size_t *prefix_length) {
  size_t i = 0;
  while (line[i] >= '0' && line[i] <= '9') {
    i++;
  }
  if (i == 0 || line[i] != '.' || line[i + 1] != ' ') {
    return false;
  }
  *prefix_length = i + 2;
  return true;
}

static int16_t layout_markdown_line(GContext *ctx, const char *line, int16_t x, int16_t y,
                                    int16_t width, bool draw, bool *in_code_block) {
  GFont body_font = fonts_get_system_font(FONT_KEY_GOTHIC_24);
  GFont bold_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GFont code_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  const char *content = line ? line : "";

  if (strncmp(content, "```", 3) == 0) {
    *in_code_block = !*in_code_block;
    return 0;
  }
  if (*in_code_block) {
    int16_t code_height = measure_text_height(content, code_font, width - PADDING);
    if (draw) {
      graphics_context_set_text_color(ctx, COLOR_DIM);
      graphics_draw_text(ctx, content, code_font,
                         GRect(x + PADDING, y, width - PADDING, code_height + 2),
                         GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    }
    return code_height;
  }
  if (strcmp(content, "---") == 0 || strcmp(content, "***") == 0) {
    draw_divider(ctx, x, y + DIVIDER_GAP / 2, width, COLOR_DIM, draw);
    return DIVIDER_GAP;
  }

  int heading_level = 0;
  while (heading_level < 3 && content[heading_level] == '#') {
    heading_level++;
  }
  if (heading_level > 0 && content[heading_level] == ' ') {
    content += heading_level + 1;
    if (heading_level == 1) {
      body_font = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
      bold_font = body_font;
    } else {
      body_font = bold_font;
    }
  }

  const char *prefix = NULL;
  char numbered_prefix[16];
  size_t prefix_length = 0;
  if ((content[0] == '-' || content[0] == '*') && content[1] == ' ') {
    prefix = "•";
    content += 2;
  } else if (is_numbered_list_line(content, &prefix_length)) {
    size_t copy_length = prefix_length - 1;
    if (copy_length >= sizeof(numbered_prefix)) {
      copy_length = sizeof(numbered_prefix) - 1;
    }
    memcpy(numbered_prefix, content, copy_length);
    numbered_prefix[copy_length] = '\0';
    prefix = numbered_prefix;
    content += prefix_length;
  }

  int16_t prefix_height = 0;
  int16_t content_x = x;
  int16_t content_width = width;
  if (prefix) {
    int16_t prefix_width = markdown_piece_width(prefix, body_font) + PADDING;
    prefix_height = font_line_height(body_font);
    if (draw) {
      graphics_context_set_text_color(ctx, GColorBlack);
      graphics_draw_text(ctx, prefix, body_font, GRect(x, y, prefix_width, prefix_height + 2),
                         GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    }
    content_x += prefix_width;
    content_width -= prefix_width;
  }

  int16_t content_height = layout_markdown_inline(ctx, content, content_x, y, content_width,
                                                  body_font, bold_font, code_font, draw);
  return content_height > prefix_height ? content_height : prefix_height;
}

static int16_t layout_sessions_text(GContext *ctx, GRect bounds, bool draw) {
  GFont header_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GFont date_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GFont label_font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  GFont body_font = fonts_get_system_font(FONT_KEY_GOTHIC_24);
  int16_t width = bounds.size.w;
  int16_t y = 0;
  char *line = s_sessions_text;

  if (draw) {
    graphics_context_set_text_color(ctx, ACCENT_AI);
    graphics_draw_text(ctx, "Sessions", header_font, GRect(PADDING, y, width - (PADDING * 2), LABEL_HEIGHT),
                       GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  }
  y += LABEL_HEIGHT + 2;
  draw_divider(ctx, PADDING, y, width - (PADDING * 2), COLOR_DIM, draw);
  y += DIVIDER_GAP + PADDING;
  bool assistant_markdown = false;
  bool in_code_block = false;

  while (line && *line) {
    char *next = strchr(line, '\n');
    if (next) {
      *next = '\0';
    }

    if (line[0] != '\0' && strcmp(line, "---") == 0) {
      assistant_markdown = false;
      in_code_block = false;
      draw_divider(ctx, 0, y + DIVIDER_GAP / 2, width, COLOR_DIM, draw);
      y += DIVIDER_GAP + PADDING;
    } else if (line[0] != '\0') {
      if (is_session_header(line)) {
        assistant_markdown = false;
        in_code_block = false;
        int16_t hh = measure_text_height(line, header_font, width);
        if (draw) {
          graphics_context_set_fill_color(ctx, ACCENT_AI);
          graphics_fill_rect(ctx, GRect(0, y, width, hh + 4), 0, GCornerNone);
          graphics_context_set_text_color(ctx, GColorWhite);
          graphics_draw_text(ctx, line, header_font, GRect(PADDING, y, width - (PADDING * 2), hh + 4),
                             GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
        }
        y += hh + 4 + 2;
      } else if (is_session_label(line)) {
        int prefix_len = session_label_prefix_length(line);
        char prefix[16];
        char remainder[512];
        strncpy(prefix, line, prefix_len);
        prefix[prefix_len] = '\0';
        snprintf(remainder, sizeof(remainder), "%s", line + prefix_len);
        while (remainder[0] == ' ') {
          memmove(remainder, remainder + 1, strlen(remainder));
        }

        bool is_user = strncmp(prefix, "user", 4) == 0 || strncmp(prefix, "User", 4) == 0;
        GColor label_color = is_user ? ACCENT_USER : ACCENT_AI;
        assistant_markdown = !is_user;
        in_code_block = false;
        int16_t label_h = measure_text_height(prefix, label_font, width);
        if (draw) {
          graphics_context_set_text_color(ctx, label_color);
          graphics_draw_text(ctx, prefix, label_font, GRect(PADDING, y, width - (PADDING * 2), label_h + 1),
                             GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
        }
        y += label_h + 1;
        if (remainder[0] != '\0') {
          int16_t body_h = assistant_markdown ?
            layout_markdown_line(ctx, remainder, PADDING * 2, y, width - (PADDING * 3), draw, &in_code_block) :
            measure_text_height(remainder, body_font, width - (PADDING * 2));
          if (draw && !assistant_markdown) {
            graphics_context_set_text_color(ctx, GColorBlack);
            graphics_draw_text(ctx, remainder, body_font, GRect(PADDING * 2, y, width - (PADDING * 3), body_h + PADDING),
                               GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
          }
          y += body_h + PADDING;
        }
      } else if (strncmp(line, "20", 2) == 0 && strlen(line) >= 10 && strchr(line, 'T')) {
        assistant_markdown = false;
        in_code_block = false;
        int16_t dh = measure_text_height(line, date_font, width - (PADDING * 2));
        if (draw) {
          graphics_context_set_text_color(ctx, COLOR_DIM);
          graphics_draw_text(ctx, line, date_font, GRect(PADDING, y, width - (PADDING * 2), dh + 1),
                             GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
        }
        y += dh + 1 + PADDING;
      } else if (strcmp(line, "No saved sessions yet.") == 0) {
        assistant_markdown = false;
        in_code_block = false;
        int16_t mh = measure_text_height(line, date_font, width - (PADDING * 2));
        if (draw) {
          graphics_context_set_text_color(ctx, COLOR_DIM);
          graphics_draw_text(ctx, line, date_font, GRect(PADDING, y, width - (PADDING * 2), mh + PADDING),
                             GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
        }
        y += mh + PADDING;
      } else {
        int16_t size_h = assistant_markdown ?
          layout_markdown_line(ctx, line, PADDING, y, width - (PADDING * 2), draw, &in_code_block) :
          measure_text_height(line, body_font, width - (PADDING * 2));
        if (draw && !assistant_markdown) {
          graphics_context_set_text_color(ctx, GColorBlack);
          graphics_draw_text(ctx, line, body_font, GRect(PADDING, y, width - (PADDING * 2), size_h + PADDING),
                             GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
        }
        y += size_h + PADDING;
      }
    } else {
      y += PADDING / 2;
    }

    if (next) {
      *next = '\n';
      line = next + 1;
    } else {
      break;
    }
  }

  return y + PADDING;
}

static void sessions_layer_update_proc(Layer *layer, GContext *ctx) {
  layout_sessions_text(ctx, layer_get_bounds(layer), true);
}

//AI: Settings rows are drawn directly from the live toggle states; no text buffer needed.
typedef struct {
  const char *label;
  bool enabled;
} SettingRow;

static int8_t settings_row_count(void) {
  return 9;
}

static void get_settings_row(int8_t index, SettingRow *out) {
  switch (index) {
    case 0:
      out->label = "Location";
      out->enabled = s_location_enabled;
      break;
    case 1:
      out->label = "OpenStreetMap";
      out->enabled = s_openstreetmap_enabled;
      break;
    case 2:
      out->label = "Memory";
      out->enabled = s_memory_enabled;
      break;
    case 3:
      out->label = "Calculator";
      out->enabled = s_calculator_enabled;
      break;
    case 4:
      out->label = "Search";
      out->enabled = s_search_enabled;
      break;
    case 5:
      out->label = "Weather";
      out->enabled = s_weather_enabled;
      break;
    case 6:
      out->label = "Choice";
      out->enabled = s_choice_enabled;
      break;
    case 7:
      out->label = "Timeline";
      out->enabled = s_timeline_enabled;
      break;
    default:
      out->label = "Health";
      out->enabled = s_health_enabled;
      break;
  }
}

//AI: Measure or draw the settings list with toggles and a selection highlight bar.
static int16_t layout_settings_text(GContext *ctx, GRect bounds, bool draw) {
  GFont header_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GFont row_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  GFont hint_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  int16_t width = bounds.size.w;
  int16_t y = PADDING;

  if (draw) {
    graphics_context_set_text_color(ctx, ACCENT_AI);
    graphics_draw_text(ctx, "Tools", header_font, GRect(PADDING, y, width - (PADDING * 2), LABEL_HEIGHT),
                       GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  }
  y += LABEL_HEIGHT + 2;
  draw_divider(ctx, PADDING, y, width - (PADDING * 2), COLOR_DIM, draw);
  y += DIVIDER_GAP + PADDING;

  int8_t count = settings_row_count();
  for (int8_t i = 0; i < count; i++) {
    SettingRow row;
    get_settings_row(i, &row);
    bool selected = (i == s_settings_selection);
    int16_t row_h = ROW_HEIGHT;

    if (draw) {
      if (selected) {
        graphics_context_set_fill_color(ctx, ACCENT_SELECT);
        graphics_fill_rect(ctx, GRect(0, y, width, row_h), 0, GCornerNone);
      }
      GColor text_color = selected ? GColorWhite : GColorBlack;
      graphics_context_set_text_color(ctx, text_color);
      graphics_draw_text(ctx, row.label, row_font, GRect(PADDING, y + 5, width - (PADDING * 2) - TOGGLE_W - PADDING, row_h),
                         GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
      draw_toggle_switch(ctx, width - PADDING - TOGGLE_W, y + (row_h - TOGGLE_H) / 2, row.enabled, selected);
    }
    y += row_h;
  }

  if (draw) {
    graphics_context_set_text_color(ctx, COLOR_DIM);
    graphics_draw_text(ctx, "SELECT toggle  UP/DN move  BACK", hint_font,
                       GRect(PADDING, y + PADDING, width - (PADDING * 2), 20),
                       GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  }
  y += 20 + PADDING * 2;

  return y;
}

static void settings_layer_update_proc(Layer *layer, GContext *ctx) {
  layout_settings_text(ctx, layer_get_bounds(layer), true);
}

// Tools and Sessions can open on top of each other; BACK returns to where the first one started.
static void remember_settings_return(void) {
  if (!s_show_settings && !s_show_sessions) {
    s_settings_return_home = s_show_home;
  }
}

static void open_settings_screen(void) {
  remember_settings_return();
  s_show_settings = true;
  s_show_sessions = false;
  s_show_home = false;
  update_display("Ready");
}

static void open_sessions_screen(void) {
  remember_settings_return();
  s_show_sessions = true;
  s_show_settings = false;
  s_show_home = false;
  update_display("Ready");
  send_simple_command(MESSAGE_KEY_OpenSessions, "Sessions unavailable");
}

static void close_choice_screen(void) {
  s_show_choice = false;
  // Keep the callback associated with this choice until the dictation modal returns.
  if (s_choice_waiting_dictation) {
    s_choice_dictation_cancelled = true;
  }
#ifdef HAS_MIC_STREAM
  if (s_voice_waiting_for_phone && s_voice_waiting_for_choice) {
    s_voice_waiting_for_phone = false;
    if (s_voice_phone_wait_timer) {
      app_timer_cancel(s_voice_phone_wait_timer);
      s_voice_phone_wait_timer = NULL;
    }
  }
  if (s_voice_for_choice && s_voice_ui != VoiceUiHidden) {
    cancel_voice_recording();
  }
#endif
  s_choice_question[0] = '\0';
  s_choice_option_count = 0;
  s_choice_selection = 0;
  s_choice_scroll_offset = 0;
  layer_set_hidden(s_choice_layer, true);
  update_display("Ready");
}

static void append_choice_answer_to_history(const char *answer) {
  if (!answer || !answer[0]) {
    return;
  }
  append_chat_history(s_choice_question[0] ? s_choice_question : "Choice");
  append_chat_history("\n\nYou\n");
  append_chat_history(answer);
  append_chat_history("\n\nAI\n");
  s_current_ai_response_start = s_chat_history + strlen(s_chat_history);
}

// Vibration when a response finishes. Set from the phone settings.
typedef enum {
  ResponseVibeOff = 0,
  ResponseVibeShort,
  ResponseVibeLong,
  ResponseVibeDouble,
  ResponseVibeTriple,
} ResponseVibe;

static ResponseVibe s_response_vibe = ResponseVibeDouble;

static void vibe_response_done(void) {
  static const uint32_t triple[] = { 100, 100, 100, 100, 100 };
  switch (s_response_vibe) {
    case ResponseVibeOff: break;
    case ResponseVibeShort: vibes_short_pulse(); break;
    case ResponseVibeLong: vibes_long_pulse(); break;
    case ResponseVibeTriple:
      vibes_enqueue_custom_pattern((VibePattern){ .durations = triple, .num_segments = ARRAY_LENGTH(triple) });
      break;
    default: vibes_double_pulse(); break;
  }
}

static void send_choice_answer(void) {
  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result != APP_MSG_OK || !iter) {
    update_display("Choice send failed");
    vibes_double_pulse();
    return;
  }

  if (s_choice_selection >= 0 && s_choice_selection < s_choice_option_count) {
    snprintf(s_choice_answer_buffer, sizeof(s_choice_answer_buffer), "%s", s_choice_options[s_choice_selection]);
    dict_write_cstring(iter, MESSAGE_KEY_ChoiceAnswer, s_choice_answer_buffer);
  } else {
    dict_write_cstring(iter, MESSAGE_KEY_ChoiceAnswer, "");
  }
  dict_write_uint32(iter, MESSAGE_KEY_RequestId, s_active_request_id);
  dict_write_end(iter);
  result = app_message_outbox_send();
  if (result != APP_MSG_OK) {
    update_display("Choice send failed");
    vibes_double_pulse();
    return;
  }
  append_choice_answer_to_history(s_choice_answer_buffer);
  close_choice_screen();
  s_show_home = false;
  update_display("Sending...");
}

static void open_choice_screen(const char *question, const char *options_text) {
  s_show_choice = true;
  s_choice_question[0] = '\0';
  s_choice_option_count = 0;
  s_choice_selection = 0;
  s_choice_scroll_offset = 0;

  if (question) {
    utf8_copy(s_choice_question, sizeof(s_choice_question), question);
  }

  if (options_text) {
    char buf[1024];
    utf8_copy(buf, sizeof(buf), options_text);
    char *line = buf;
    while (line && *line && s_choice_option_count < MAX_CHOICE_OPTIONS) {
      char *next = strchr(line, '\n');
      if (next) {
        *next = '\0';
      }
      while (*line == ' ' || *line == '\t') {
        line++;
      }
      if (*line != '\0') {
        utf8_copy(s_choice_options[s_choice_option_count], MAX_CHOICE_TEXT, line);
        s_choice_option_count++;
      }
      if (next) {
        *next = '\n';
        line = next + 1;
      } else {
        break;
      }
    }
  }

  // Always add a "Say your own" option at the end
  if (s_choice_option_count < MAX_CHOICE_OPTIONS) {
    snprintf(s_choice_options[s_choice_option_count], MAX_CHOICE_TEXT, "Say your own");
    s_choice_option_count++;
  }

  layer_set_hidden(s_choice_layer, false);
  layer_mark_dirty(s_choice_layer);
  update_display("Choose");
}

static int16_t choice_option_height(const char *option, GFont font, int16_t width) {
  int16_t height = measure_text_height(option, font, width - (PADDING * 4)) + (PADDING * 2);
  return height < ROW_HEIGHT ? ROW_HEIGHT : height;
}

static const char *choice_question_text(void) {
  return s_choice_question[0] ? s_choice_question : "Question";
}

static int16_t choice_question_height(int16_t width) {
  int16_t question_h = measure_text_height(choice_question_text(),
                                           fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                                           width - (PADDING * 2));
  return question_h < 20 ? 20 : question_h;
}

// The question stays pinned at the top; options start below it and scroll underneath.
static int16_t choice_header_height(int16_t width) {
  return PADDING + choice_question_height(width) + (PADDING * 2) + DIVIDER_GAP;
}

// Scroll offset where the first option is fully visible below the question.
// Zero when both fit on screen, so the question can stay pinned.
static int16_t choice_options_offset(GRect bounds) {
  if (s_choice_option_count == 0) {
    return 0;
  }
  int16_t option_h = choice_option_height(s_choice_options[0], fonts_get_system_font(FONT_KEY_GOTHIC_18),
                                          bounds.size.w);
  int16_t offset = bounds.size.h - choice_header_height(bounds.size.w) - option_h;
  return offset < 0 ? offset : 0;
}

// A long question scrolls with the options. Nothing can be picked until all of it has been shown.
static bool choice_question_unread(GRect bounds) {
  return s_choice_selection == 0 && s_choice_scroll_offset > choice_options_offset(bounds);
}

static void scroll_choice_question(GRect bounds, bool down) {
  int16_t end = choice_options_offset(bounds);
  // Keep a line of overlap between pages.
  int16_t page = bounds.size.h - CHOICE_MORE_HEIGHT - 24;
  s_choice_scroll_offset += down ? -page : page;
  if (s_choice_scroll_offset < end) {
    s_choice_scroll_offset = end;
  }
  if (s_choice_scroll_offset > 0) {
    s_choice_scroll_offset = 0;
  }
}

static int16_t layout_choice_text(GContext *ctx, GRect bounds, bool draw) {
  GFont question_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  GFont option_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  GFont hint_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  int16_t width = bounds.size.w;
  int16_t question_h = choice_question_height(width);
  int16_t header_h = choice_header_height(width);
  int16_t y = header_h + s_choice_scroll_offset;
  bool unread = choice_question_unread(bounds);
  int16_t header_y = choice_options_offset(bounds) < 0 ? s_choice_scroll_offset : 0;

  // Options
  for (int i = 0; i < s_choice_option_count; i++) {
    bool selected = (i == s_choice_selection) && !unread;
    int16_t opt_h = choice_option_height(s_choice_options[i], option_font, width);

    if (draw) {
      if (selected) {
        graphics_context_set_fill_color(ctx, ACCENT_SELECT);
        graphics_fill_rect(ctx, GRect(0, y, width, opt_h), 0, GCornerNone);
      }
      GColor text_color = selected ? GColorWhite : GColorBlack;
      graphics_context_set_text_color(ctx, text_color);
      graphics_draw_text(ctx, s_choice_options[i], option_font,
                         GRect(PADDING * 2, y + 4, width - (PADDING * 4), opt_h),
                         GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    }
    y += opt_h;
  }

  if (draw) {
    graphics_context_set_text_color(ctx, COLOR_DIM);
    graphics_draw_text(ctx, "SELECT pick  UP/DN move  BACK", hint_font,
                       GRect(PADDING, y + PADDING, width - (PADDING * 2), 20),
                       GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  }
  y += 20 + PADDING * 2;

  // Question header, drawn last so scrolled options pass underneath it when it is pinned.
  if (draw) {
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_rect(ctx, GRect(0, header_y, width, header_h), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, ACCENT_AI);
    graphics_fill_rect(ctx, GRect(0, header_y + PADDING, width, question_h + PADDING * 2), 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, choice_question_text(), question_font,
                       GRect(PADDING, header_y + PADDING * 2, width - (PADDING * 2), question_h + PADDING),
                       GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    draw_divider(ctx, PADDING, header_y + PADDING + question_h + PADDING * 2, width - (PADDING * 2), COLOR_DIM, true);
  }

  if (draw && unread) {
    int16_t more_y = bounds.size.h - CHOICE_MORE_HEIGHT;
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_rect(ctx, GRect(0, more_y, width, CHOICE_MORE_HEIGHT), 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorBlack);
    graphics_draw_text(ctx, "DOWN to read more", hint_font,
                       GRect(PADDING, more_y, width - (PADDING * 2), CHOICE_MORE_HEIGHT),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  }

  return y;
}

static void scroll_choice_selection_into_view(void) {
  GRect bounds = layer_get_bounds(s_choice_layer);
  int16_t options_offset = choice_options_offset(bounds);
  if (s_choice_selection == 0) {
    s_choice_scroll_offset = options_offset;
    return;
  }

  GFont option_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  int16_t width = bounds.size.w;
  int16_t header_h = choice_header_height(width);

  int16_t row_top = header_h;
  int16_t row_bottom = row_top;
  for (int i = 0; i <= s_choice_selection && i < s_choice_option_count; i++) {
    int16_t option_h = choice_option_height(s_choice_options[i], option_font, width);
    row_bottom = row_top + option_h;
    if (i < s_choice_selection) {
      row_top = row_bottom;
    }
  }

  // A pinned question covers the top of the screen; a long one has scrolled away.
  int16_t pinned_h = options_offset < 0 ? 0 : header_h;
  int16_t visible_top = -s_choice_scroll_offset + pinned_h + SETTINGS_SCROLL_MARGIN;
  int16_t visible_bottom = -s_choice_scroll_offset + bounds.size.h - SETTINGS_SCROLL_MARGIN;
  if (row_top < visible_top) {
    s_choice_scroll_offset = pinned_h + SETTINGS_SCROLL_MARGIN - row_top;
  } else if (row_bottom > visible_bottom) {
    s_choice_scroll_offset = bounds.size.h - SETTINGS_SCROLL_MARGIN - row_bottom;
  }
  if (s_choice_scroll_offset > 0) {
    s_choice_scroll_offset = 0;
  }
}

static void choice_layer_update_proc(Layer *layer, GContext *ctx) {
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, layer_get_bounds(layer), 0, GCornerNone);
  layout_choice_text(ctx, layer_get_bounds(layer), true);
}

static bool send_simple_command(uint32_t key, const char *failure_status) {
  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result != APP_MSG_OK || !iter) {
    update_display(failure_status);
    vibes_double_pulse();
    return false;
  }

  dict_write_uint8(iter, key, 1);
  if ((key == MESSAGE_KEY_CancelRequest || key == MESSAGE_KEY_ClearSession) && s_active_request_id != 0) {
    dict_write_uint32(iter, MESSAGE_KEY_RequestId, s_active_request_id);
  }
  dict_write_end(iter);
  result = app_message_outbox_send();
  if (result != APP_MSG_OK) {
    update_display(failure_status);
    vibes_double_pulse();
    return false;
  }
  return true;
}

static void clear_watch_session(void) {
  stop_chat_reply_timer();
  s_last_prompt[0] = '\0';
  s_assistant_response[0] = '\0';
  s_chat_history[0] = '\0';
  s_current_ai_response_start = NULL;
  s_show_home = true;
  s_show_settings = false;
  s_show_sessions = false;
  s_show_new_session = false;
  s_request_active = false;
  s_response_started = false;
  s_next_response_chunk = 0;
  s_auto_follow_chat = true;
  update_display("Ready");
}

static void close_new_session_screen(void) {
  s_show_new_session = false;
  s_show_home = s_new_session_return_home;
  s_show_settings = s_new_session_return_settings;
  s_show_sessions = s_new_session_return_sessions;
}

static void open_new_session_screen(void) {
  s_new_session_return_home = s_show_home;
  s_new_session_return_settings = s_show_settings;
  s_new_session_return_sessions = s_show_sessions;
  s_show_new_session = true;
  s_new_session_selection = 1;
  s_show_home = false;
  s_show_settings = false;
  s_show_sessions = false;
  vibes_short_pulse();
  update_display("Ready");
}

static void cancel_new_session_screen(void) {
  close_new_session_screen();
  update_display("Ready");
}

static void confirm_new_session(void) {
  close_new_session_screen();
  if (!send_simple_command(MESSAGE_KEY_ClearSession, "Clear failed")) {
    return;
  }
  s_clear_session_pending = true;
  update_display("Starting new...");
}

// When the transcript is full, drop the oldest turns so the newest text is always shown.
static void make_chat_history_room(size_t needed) {
  size_t capacity = sizeof(s_chat_history) - 1;
  size_t length = strlen(s_chat_history);
  if (needed > capacity) {
    needed = capacity;
  }
  if (length + needed <= capacity) {
    return;
  }

  // Cut at the start of a turn when there is one, otherwise at the start of a line.
  const char *from = s_chat_history + (length + needed - capacity);
  const char *cut = strstr(from, "\n\nYou\n");
  if (cut) {
    cut += 2;
  } else {
    cut = strchr(from, '\n');
    cut = cut ? cut + 1 : s_chat_history + length;
  }

  size_t dropped = (size_t)(cut - s_chat_history);
  memmove(s_chat_history, cut, length - dropped + 1);
  if (s_current_ai_response_start) {
    s_current_ai_response_start = s_current_ai_response_start >= cut ?
      s_current_ai_response_start - dropped : s_chat_history;
  }
}

//AI: Append text to the session transcript without overflowing the fixed buffer.
static void append_chat_history(const char *text) {
  make_chat_history_room(strlen(text));
  size_t current_len = strlen(s_chat_history);
  size_t remaining = sizeof(s_chat_history) - current_len - 1;
  if (remaining > 0) {
    strncat(s_chat_history, text, utf8_prefix_length(text, remaining));
  }
}

static void append_tool_activity_to_history(const char *tool) {
  if (!tool || !tool[0] || !s_current_ai_response_start) {
    return;
  }

  const char *line = tool;
  while (*line) {
    const char *line_end = strchr(line, '\n');
    size_t line_length = line_end ? (size_t)(line_end - line) : strlen(line);
    if (line_length > 0) {
      make_chat_history_room(strlen(TOOL_HISTORY_PREFIX) + line_length + 1);
      append_chat_history(TOOL_HISTORY_PREFIX);
      size_t current_len = strlen(s_chat_history);
      size_t remaining = sizeof(s_chat_history) - current_len - 1;
      size_t copy_length = line_length < remaining ? line_length : remaining;
      strncat(s_chat_history, line, utf8_prefix_length(line, copy_length));
      append_chat_history("\n");
    }
    if (!line_end) {
      break;
    }
    line = line_end + 1;
  }
  s_response_started = false;
}

//AI: Configure a small label layer like Bobby's speaker labels.
static void configure_label_layer(TextLayer *layer, const char *text) {
  text_layer_set_text(layer, text);
  text_layer_set_font(layer, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_text_color(layer, GColorBlack);
  text_layer_set_background_color(layer, GColorClear);
}

//AI: Configure a larger message body layer.
static void configure_message_layer(TextLayer *layer) {
  text_layer_set_font(layer, fonts_get_system_font(FONT_KEY_GOTHIC_24));
  text_layer_set_text_color(layer, GColorBlack);
  text_layer_set_background_color(layer, GColorClear);
  text_layer_set_overflow_mode(layer, GTextOverflowModeWordWrap);
}

//AI: Draw the idle home screen with a branded title, usage/model stats, and bottom hints.
static void home_layer_update_proc(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  int16_t width = bounds.size.w;
  int16_t text_width = width - (PADDING * 2);
  int16_t y = PADDING;

  GFont title_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GFont stats_font = fonts_get_system_font(FONT_KEY_GOTHIC_24);
  GFont hint_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);

  graphics_context_set_text_color(ctx, ACCENT_AI);
  int16_t title_h = measure_text_height(HOME_TITLE, title_font, text_width);
  graphics_draw_text(ctx, HOME_TITLE, title_font, GRect(PADDING, y, text_width, title_h + 2),
                     GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  y += title_h + 3;

  draw_divider(ctx, PADDING, y, text_width, ACCENT_AI, true);
  y += HOME_STATS_GAP;

  const char *stats = s_stats_text[0] ? s_stats_text : "Loading stats...";
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, stats, stats_font, GRect(PADDING, y, text_width, bounds.size.h - y),
                     GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);

  int16_t hint_h = measure_text_height(HOME_HINT, hint_font, text_width);
  int16_t hint_y = bounds.size.h - hint_h - PADDING;
  if (hint_y > y) {
    graphics_context_set_text_color(ctx, COLOR_DIM);
    graphics_draw_text(ctx, HOME_HINT, hint_font,
                       GRect(PADDING, hint_y, text_width, hint_h + 2),
                       GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  }
}

static void new_session_layer_update_proc(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  int16_t width = bounds.size.w;
  GFont title_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GFont option_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  GFont body_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GFont hint_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  int16_t title_h = measure_text_height("New session?", title_font, width - (PADDING * 2));
  int16_t header_h = title_h + (PADDING * 2);

  graphics_context_set_fill_color(ctx, ACCENT_AI);
  graphics_fill_rect(ctx, GRect(0, 0, width, header_h), 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, "New session?", title_font,
                     GRect(PADDING, PADDING, width - (PADDING * 2), title_h + 2),
                     GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);

  const char *options[] = { "Back", "Start new" };
  int16_t hint_h = measure_text_height("SELECT choose", hint_font, width - (PADDING * 2));
  int16_t hint_y = bounds.size.h - hint_h - PADDING;
  int16_t group_h = (ROW_HEIGHT * 2) + PADDING + 18;
  int16_t y = header_h + (hint_y - header_h - group_h) / 2;
  for (int i = 0; i < 2; i++) {
    bool selected = i == s_new_session_selection;
    if (selected) {
      graphics_context_set_fill_color(ctx, ACCENT_SELECT);
      graphics_fill_rect(ctx, GRect(0, y, width, ROW_HEIGHT), 0, GCornerNone);
    }
    graphics_context_set_text_color(ctx, selected ? GColorWhite : GColorBlack);
    graphics_draw_text(ctx, options[i], option_font,
                       GRect(PADDING, y + 3, width - (PADDING * 2), ROW_HEIGHT),
                       GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    y += ROW_HEIGHT;
  }

  y += PADDING;
  graphics_context_set_text_color(ctx, COLOR_DIM);
  graphics_draw_text(ctx, s_new_session_selection == 0 ? "Goes back to chat" : "Clears current chat", body_font,
                     GRect(PADDING, y, width - (PADDING * 2), 18),
                     GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);

  graphics_context_set_text_color(ctx, COLOR_DIM);
  graphics_draw_text(ctx, "SELECT choose", hint_font,
                     GRect(PADDING, hint_y, width - (PADDING * 2), hint_h + 2),
                     GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
}

//AI: Return true for transcript speaker-name lines that should be drawn in bold.
static bool is_history_label(const char *line) {
  return strcmp(line, "You") == 0 || strcmp(line, "AI") == 0 || strcmp(line, "Error") == 0;
}

static bool is_tool_history_line(const char *line) {
  return strncmp(line, TOOL_HISTORY_PREFIX, strlen(TOOL_HISTORY_PREFIX)) == 0;
}

static GColor history_label_color(const char *line) {
  if (strcmp(line, "You") == 0) {
    return ACCENT_USER;
  }
  if (strcmp(line, "Error") == 0) {
    return ACCENT_ERROR;
  }
  return ACCENT_AI;
}

//AI: Measure or draw the transcript turn by turn with colored speaker badges and dividers.
static int16_t layout_history_text(GContext *ctx, GRect bounds, bool draw) {
  GFont badge_font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  GFont tool_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  GFont body_font = fonts_get_system_font(FONT_KEY_GOTHIC_24);
  int16_t width = bounds.size.w;
  int16_t y = 0;
  char *line = s_chat_history;
  bool first_turn = true;
  bool assistant_markdown = false;
  bool in_code_block = false;

  while (line && *line) {
    char *next = strchr(line, '\n');
    if (next) {
      *next = '\0';
    }

    if (line[0] != '\0') {
      if (is_tool_history_line(line)) {
        const char *tool = line + strlen(TOOL_HISTORY_PREFIX);
        int16_t tool_h = measure_text_height(tool, tool_font, width - (PADDING * 2));
        if (draw) {
          graphics_context_set_text_color(ctx, COLOR_DIM);
          graphics_draw_text(ctx, tool, tool_font,
                             GRect(PADDING, y, width - (PADDING * 2), tool_h + 2),
                             GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
        }
        y += tool_h + PADDING;
      } else if (is_history_label(line)) {
        if (!first_turn) {
          if (strcmp(line, "You") == 0) {
            draw_divider(ctx, PADDING, y + 1, width - (PADDING * 2), COLOR_DIM, draw);
            y += DIVIDER_GAP + PADDING;
          } else {
            y += PADDING * 3;
          }
        }
        first_turn = false;
        assistant_markdown = strcmp(line, "AI") == 0;
        in_code_block = false;
        GColor fill = history_label_color(line);
        int16_t badge_h = draw_badge(ctx, PADDING, y, width - (PADDING * 2), line, fill, badge_font, draw);
        y += badge_h;
      } else {
        int16_t body_h = assistant_markdown ?
          layout_markdown_line(ctx, line, PADDING, y, width - (PADDING * 2), draw, &in_code_block) :
          measure_text_height(line, body_font, width - (PADDING * 2));
        if (draw && !assistant_markdown) {
          graphics_context_set_text_color(ctx, GColorBlack);
          graphics_draw_text(ctx, line, body_font, GRect(PADDING, y, width - (PADDING * 2), body_h + PADDING),
                             GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
        }
        y += body_h + PADDING;
      }
    }

    if (next) {
      *next = '\n';
      line = next + 1;
    } else {
      break;
    }
  }

  return y + PADDING;
}

//AI: Custom transcript layer update procedure, needed because TextLayer cannot mix bold and normal text.
static void history_layer_update_proc(Layer *layer, GContext *ctx) {
  layout_history_text(ctx, layer_get_bounds(layer), true);
}

//AI: Resize one message TextLayer to fit its current text and return its height.
static int16_t resize_text_layer(TextLayer *layer, int16_t y, int16_t width) {
  int16_t text_width = width - (PADDING * 2);
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_24);
  const char *text = text_layer_get_text(layer);
  GRect measure_rect = GRect(0, 0, text_width, TEXT_MEASURE_HEIGHT);
  GSize size = graphics_text_layout_get_content_size(text ? text : "", font, measure_rect,
                                                     GTextOverflowModeWordWrap, GTextAlignmentLeft);
  int16_t height = size.h + PADDING;
  layer_set_frame(text_layer_get_layer(layer), GRect(PADDING, y, text_width, height));
  text_layer_set_size(layer, GSize(text_width, height));
  return height;
}

//AI: Bobby uses separate stacked segments; this lays out our minimal prompt/assistant segments.
static void layout_chat(bool scroll_to_bottom) {
  if (!s_scroll_layer || !s_prompt_layer || !s_assistant_layer) {
    return;
  }

  Layer *scroll_root = scroll_layer_get_layer(s_scroll_layer);
  GRect bounds = layer_get_bounds(scroll_root);
  int16_t width = bounds.size.w;
  int16_t y = PADDING;

  bool has_response = s_assistant_response[0] != '\0';
  bool has_history = s_chat_history[0] != '\0';
  bool show_status_message = strcmp(s_status_text, "Ready") != 0 && strcmp(s_status_text, "Done") != 0 &&
                              strcmp(s_status_text, "New session") != 0 && !s_show_new_session && !has_response;

  layer_set_hidden(s_home_layer, s_show_settings || s_show_sessions || !s_show_home || show_status_message || s_show_new_session);
  layer_set_hidden(s_new_session_layer, !s_show_new_session);
  layer_set_hidden(s_history_layer, s_show_settings || s_show_sessions || s_show_home || !has_history || s_show_new_session);
  layer_set_hidden(s_settings_layer, !s_show_settings);
  layer_set_hidden(s_sessions_layer, !s_show_sessions);
  layer_set_hidden(s_choice_layer, !s_show_choice);
  layer_set_hidden(text_layer_get_layer(s_prompt_label_layer), true);
  layer_set_hidden(text_layer_get_layer(s_prompt_layer), true);
  layer_set_hidden(text_layer_get_layer(s_assistant_label_layer), true);
  layer_set_hidden(text_layer_get_layer(s_assistant_layer), true);
  layer_set_hidden(text_layer_get_layer(s_status_message_layer), !show_status_message);

  if (s_show_settings) {
    int16_t settings_height = layout_settings_text(NULL, GRect(0, 0, width, TEXT_MEASURE_HEIGHT), false);
    layer_set_frame(s_settings_layer, GRect(0, y, width, settings_height));
    layer_mark_dirty(s_settings_layer);
    y += settings_height;
  }

  if (s_show_sessions) {
    int16_t sessions_height = layout_sessions_text(NULL, GRect(0, 0, width, TEXT_MEASURE_HEIGHT), false);
    layer_set_frame(s_sessions_layer, GRect(0, y, width, sessions_height));
    layer_mark_dirty(s_sessions_layer);
    y += sessions_height;
  }

  if (!s_show_settings && !s_show_sessions && !s_show_new_session && !s_show_home && has_history) {
    int16_t history_height = layout_history_text(NULL, GRect(0, 0, width, TEXT_MEASURE_HEIGHT), false);
    layer_set_frame(s_history_layer, GRect(0, y, width, history_height));
    layer_mark_dirty(s_history_layer);
    y += history_height;
  }

  if (show_status_message) {
    if (!s_show_settings && !s_show_sessions && !s_show_home && has_history) {
      y -= PADDING;
    } else {
      y += PADDING;
    }
    text_layer_set_text(s_status_message_layer, s_status_text);
    y += resize_text_layer(s_status_message_layer, y, width);
  }

  int16_t content_height;
  bool showing_home = false;
  if (s_show_new_session) {
    content_height = bounds.size.h;
    layer_set_frame(s_new_session_layer, GRect(0, 0, width, content_height));
    layer_mark_dirty(s_new_session_layer);
  } else if (s_show_settings || s_show_sessions || (!s_show_home && has_history) || show_status_message) {
    content_height = y + PADDING;
  } else {
    int16_t text_width = width - (PADDING * 2);
    const char *stats = s_stats_text[0] ? s_stats_text : "Loading stats...";
    int16_t title_h = measure_text_height(HOME_TITLE, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), text_width);
    GSize stats_size = graphics_text_layout_get_content_size(stats,
                                                             fonts_get_system_font(FONT_KEY_GOTHIC_24),
                                                             GRect(0, 0, text_width, TEXT_MEASURE_HEIGHT),
                                                             GTextOverflowModeWordWrap, GTextAlignmentLeft);
    int16_t hint_h = measure_text_height(HOME_HINT,
                                         fonts_get_system_font(FONT_KEY_GOTHIC_14), text_width);
    int16_t home_height = PADDING + (title_h + 3) + HOME_STATS_GAP + stats_size.h + PADDING + hint_h + PADDING;
    content_height = home_height > bounds.size.h ? home_height : bounds.size.h;
    layer_set_frame(s_home_layer, GRect(0, 0, width, content_height));
    layer_mark_dirty(s_home_layer);
    showing_home = true;
  }
  scroll_layer_set_content_size(s_scroll_layer, GSize(width, content_height));

  if (s_show_new_session || showing_home) {
    scroll_layer_set_content_offset(s_scroll_layer, GPointZero, false);
  } else if (s_show_settings && content_height > bounds.size.h) {
    GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
    if (s_settings_selection == 0) {
      offset.y = 0;
      scroll_layer_set_content_offset(s_scroll_layer, offset, false);
      return;
    }
    int16_t row_top = (PADDING * 2) + LABEL_HEIGHT + 2 + DIVIDER_GAP +
                      (s_settings_selection * ROW_HEIGHT);
    int16_t row_bottom = row_top + ROW_HEIGHT;
    int16_t visible_top = -offset.y + SETTINGS_SCROLL_MARGIN;
    int16_t visible_bottom = -offset.y + bounds.size.h -
                             STATUS_BAR_LAYER_HEIGHT - SETTINGS_SCROLL_MARGIN;

    if (row_top < visible_top) {
      offset.y = SETTINGS_SCROLL_MARGIN - row_top;
    } else if (row_bottom > visible_bottom) {
      offset.y = bounds.size.h - STATUS_BAR_LAYER_HEIGHT -
                 SETTINGS_SCROLL_MARGIN - row_bottom;
    }

    int16_t min_y = bounds.size.h - content_height;
    if (offset.y > 0) {
      offset.y = 0;
    } else if (offset.y < min_y) {
      offset.y = min_y;
    }
    scroll_layer_set_content_offset(s_scroll_layer, offset, false);
  } else if (scroll_to_bottom) {
    int16_t bottom_offset = content_height > bounds.size.h ? -(content_height - bounds.size.h) : 0;
    scroll_layer_set_content_offset(s_scroll_layer, GPoint(0, bottom_offset), false);
  }
}

static bool chat_view_is_active(void) {
  return !s_show_home && !s_show_settings && !s_show_sessions &&
         !s_show_new_session && !s_show_choice;
}

static void update_chat_auto_follow_from_offset(void) {
  if (!chat_view_is_active()) {
    return;
  }

  GRect bounds = layer_get_bounds(scroll_layer_get_layer(s_scroll_layer));
  GSize content_size = scroll_layer_get_content_size(s_scroll_layer);
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  int16_t bottom_offset = content_size.h > bounds.size.h ?
                          bounds.size.h - content_size.h : 0;
  s_auto_follow_chat = offset.y <= bottom_offset + 1;
}

// Long assistant replies arrive from the phone as multiple AppMessage chunks.
static void append_response_chunk(const char *chunk) {
  // Find out how much space is left so we do not overflow the response buffer.
  size_t current_len = strlen(s_assistant_response);
  size_t remaining = sizeof(s_assistant_response) - current_len - 1;
  if (remaining > 0) {
    strncat(s_assistant_response, chunk, utf8_prefix_length(chunk, remaining));
  }
}

static bool health_metric_available(HealthMetric metric, time_t start, time_t end) {
  return health_service_metric_accessible(metric, start, end) & HealthServiceAccessibilityMaskAvailable;
}

static void append_health_value(char *buffer, size_t size, const char *name,
                                HealthMetric metric, time_t start, time_t end, int divisor) {
  size_t used = strlen(buffer);
  if (used >= size - 1) {
    return;
  }
  if (health_metric_available(metric, start, end)) {
    HealthValue value = health_service_sum(metric, start, end);
    snprintf(buffer + used, size - used, "%s=%ld; ", name, (long)(value / divisor));
  } else {
    snprintf(buffer + used, size - used, "%s=unavailable; ", name);
  }
}

static void append_heart_rate_aggregate(char *buffer, size_t size, const char *name,
                                        time_t start, time_t end, HealthAggregation aggregation) {
  size_t used = strlen(buffer);
  if (used >= size - 1) {
    return;
  }
  HealthServiceAccessibilityMask accessible = health_service_metric_aggregate_averaged_accessible(
      HealthMetricHeartRateBPM, start, end, aggregation, HealthServiceTimeScopeOnce);
  if (accessible & HealthServiceAccessibilityMaskAvailable) {
    HealthValue value = health_service_aggregate_averaged(
        HealthMetricHeartRateBPM, start, end, aggregation, HealthServiceTimeScopeOnce);
    snprintf(buffer + used, size - used, "%s=%ld; ", name, (long)value);
  } else {
    snprintf(buffer + used, size - used, "%s=unavailable; ", name);
  }
}

static bool parse_health_date(const char *text, struct tm *date) {
  if (strlen(text) != 10 || text[4] != '-' || text[7] != '-') {
    return false;
  }
  for (int i = 0; i < 10; i++) {
    if (i != 4 && i != 7 && (text[i] < '0' || text[i] > '9')) {
      return false;
    }
  }
  int year = (text[0] - '0') * 1000 + (text[1] - '0') * 100 +
             (text[2] - '0') * 10 + (text[3] - '0');
  int month = (text[5] - '0') * 10 + (text[6] - '0');
  int day = (text[8] - '0') * 10 + (text[9] - '0');
  if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31) {
    return false;
  }

  memset(date, 0, sizeof(*date));
  date->tm_year = year - 1900;
  date->tm_mon = month - 1;
  date->tm_mday = day;
  date->tm_isdst = -1;
  time_t timestamp = mktime(date);
  struct tm normalized = *localtime(&timestamp);
  return normalized.tm_year == year - 1900 && normalized.tm_mon == month - 1 &&
         normalized.tm_mday == day;
}

static void send_health_data(const char *range, uint32_t request_id) {
  char health_text[768];
  time_t now = time(NULL);
  const char *separator = strchr(range, '|');
  char from_text[11];
  char to_text[11];
  struct tm from_date;
  struct tm to_date;
  bool valid_range = separator && separator - range == 10 && strlen(separator + 1) == 10;
  if (valid_range) {
    memcpy(from_text, range, 10);
    from_text[10] = '\0';
    snprintf(to_text, sizeof(to_text), "%s", separator + 1);
    valid_range = parse_health_date(from_text, &from_date) && parse_health_date(to_text, &to_date);
  }

  time_t start = valid_range ? mktime(&from_date) : 0;
  if (valid_range) {
    to_date.tm_mday += 1;
  }
  time_t range_end = valid_range ? mktime(&to_date) : 0;
  time_t end = range_end > now ? now : range_end;
  valid_range = valid_range && start < range_end && start < now && end > start;

  if (!valid_range) {
    snprintf(health_text, sizeof(health_text), "Invalid Health date range. Use inclusive YYYY-MM-DD dates that are not entirely in the future.");
  } else {
    snprintf(health_text, sizeof(health_text), "Watch Health data from %s through %s: ", from_text, to_text);
  }

  if (valid_range && !s_health_enabled) {
    strncat(health_text, "Health access is disabled.", sizeof(health_text) - strlen(health_text) - 1);
  } else if (valid_range) {
    append_health_value(health_text, sizeof(health_text), "steps", HealthMetricStepCount, start, end, 1);
    append_health_value(health_text, sizeof(health_text), "active_minutes", HealthMetricActiveSeconds, start, end, 60);
    append_health_value(health_text, sizeof(health_text), "distance_m", HealthMetricWalkedDistanceMeters, start, end, 1);
    append_health_value(health_text, sizeof(health_text), "sleep_minutes", HealthMetricSleepSeconds, start, end, 60);
    append_health_value(health_text, sizeof(health_text), "restful_sleep_minutes", HealthMetricSleepRestfulSeconds, start, end, 60);
    append_health_value(health_text, sizeof(health_text), "active_kcal", HealthMetricActiveKCalories, start, end, 1);
    append_health_value(health_text, sizeof(health_text), "resting_kcal", HealthMetricRestingKCalories, start, end, 1);
    append_heart_rate_aggregate(health_text, sizeof(health_text), "heart_rate_avg_bpm", start, end, HealthAggregationAvg);
    append_heart_rate_aggregate(health_text, sizeof(health_text), "heart_rate_min_bpm", start, end, HealthAggregationMin);
    append_heart_rate_aggregate(health_text, sizeof(health_text), "heart_rate_max_bpm", start, end, HealthAggregationMax);

    if (range_end > now) {
      size_t used = strlen(health_text);
      if (health_metric_available(HealthMetricHeartRateBPM, now - (15 * 60), now)) {
        snprintf(health_text + used, sizeof(health_text) - used, "current_heart_rate_bpm=%ld; ",
                 (long)health_service_peek_current_value(HealthMetricHeartRateBPM));
      } else {
        snprintf(health_text + used, sizeof(health_text) - used, "current_heart_rate_bpm=unavailable; ");
      }

      HealthActivityMask activities = health_service_peek_current_activities();
      const char *activity = "none";
      if (activities & HealthActivityRun) activity = "running";
      else if (activities & HealthActivityWalk) activity = "walking";
      else if (activities & HealthActivityOpenWorkout) activity = "workout";
      else if (activities & HealthActivityRestfulSleep) activity = "restful sleep";
      else if (activities & HealthActivitySleep) activity = "sleeping";
      used = strlen(health_text);
      snprintf(health_text + used, sizeof(health_text) - used, "current_activity=%s.", activity);
    }
  }

  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result != APP_MSG_OK || !iter) {
    update_display("Health send failed");
    return;
  }
  dict_write_cstring(iter, MESSAGE_KEY_HealthData, health_text);
  dict_write_uint32(iter, MESSAGE_KEY_RequestId, request_id);
  dict_write_end(iter);
  if (app_message_outbox_send() != APP_MSG_OK) {
    update_display("Health send failed");
  }
}

// Rebuild the full screen text whenever prompt, status, or response changes.
static void update_display(const char *status) {
  if (!s_request_active && !s_cancel_pending) stop_chat_reply_timer();
  //AI: The status is shown in the top status bar, while messages live in the scroll layer.
  utf8_copy(s_status_text, sizeof(s_status_text), status ? status : "Ready");
  status_bar_layer_set_separator_mode(s_status_layer, StatusBarLayerSeparatorModeDotted);
  status_bar_layer_set_colors(s_status_layer, GColorWhite, GColorBlack);
  text_layer_set_text(s_prompt_layer, s_last_prompt);
  text_layer_set_text(s_assistant_layer, s_assistant_response);
  layout_chat(s_auto_follow_chat);
}

// Initialize the on-watch transcript state shared by real and replayed prompts.
static bool begin_prompt_turn(const char *prompt, const char *status) {
  if (!prompt || !prompt[0]) {
    update_display("Nothing to send");
    return false;
  }

  utf8_copy(s_last_prompt, sizeof(s_last_prompt), prompt);
  s_assistant_response[0] = '\0';
  s_show_home = false;
  s_request_active = true;
  // An unanswered cancel belongs to the previous turn and must not mute this one.
  s_cancel_pending = false;
  s_auto_follow_chat = true;
  s_active_request_id++;
  if (s_active_request_id == 0) {
    s_active_request_id = 1;
  }
  s_response_started = false;
  s_next_response_chunk = 0;
  if (s_chat_history[0] != '\0') {
    append_chat_history("\n\n");
  }
  append_chat_history("You\n");
  append_chat_history(s_last_prompt);
  append_chat_history("\n\nAI\n");
  s_current_ai_response_start = s_chat_history + strlen(s_chat_history);
  update_display(status);
  return arm_chat_reply_timer();
}

// Send the user's dictated text to PebbleKit JS on the phone.
static void send_prompt(const char *prompt) {
  if (!begin_prompt_turn(prompt, "Sending...")) {
    return;
  }

  // Start building an outgoing AppMessage dictionary.
  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result != APP_MSG_OK || !iter) {
    s_request_active = false;
    update_display("Phone not ready");
    return;
  }

  // Put the prompt into the message under the Prompt key, then send it.
  dict_write_cstring(iter, MESSAGE_KEY_Prompt, s_last_prompt);
  dict_write_uint32(iter, MESSAGE_KEY_RequestId, s_active_request_id);
  dict_write_end(iter);
  result = app_message_outbox_send();
  if (result != APP_MSG_OK) {
    s_request_active = false;
    update_display("Send failed");
    vibes_double_pulse();
  }
}

// A final empty packet can arrive after earlier text packets were lost.
static bool accept_response_chunk(int32_t index) {
  // Chunk zero also starts a replacement reply after a tool round or fallback.
  if (index != 0 && index != s_next_response_chunk) {
    const char *message = "Reply interrupted. Reconnect and try again.";
    utf8_copy(s_assistant_response, sizeof(s_assistant_response), message);
    append_chat_history("\n\n");
    append_chat_history(message);
    s_request_active = false;
    s_cancel_pending = false;
    if (++s_active_request_id == 0) s_active_request_id = 1;
    update_display("Reply interrupted");
    vibes_double_pulse();
    return false;
  }
  s_next_response_chunk = index + 1;
  return true;
}

static void stop_chat_reply_timer(void) {
  if (s_chat_reply_timer) {
    app_timer_cancel(s_chat_reply_timer);
    s_chat_reply_timer = NULL;
  }
}

static void chat_reply_timeout(void *context) {
  s_chat_reply_timer = NULL;
  if (!s_request_active && !s_cancel_pending) return;
  // Best effort only. Recovery on the watch never depends on phone delivery.
  if (!s_cancel_pending) send_simple_command(MESSAGE_KEY_CancelRequest, "Cancel failed");
  s_request_active = false;
  s_cancel_pending = false;
  if (++s_active_request_id == 0) s_active_request_id = 1;
  close_choice_screen();
  const char *message = "Reply timed out. Try again.";
  utf8_copy(s_assistant_response, sizeof(s_assistant_response), message);
  append_chat_history("\n\n");
  append_chat_history(message);
  update_display("Reply timed out");
  vibes_double_pulse();
}

static bool arm_chat_reply_timer(void) {
  stop_chat_reply_timer();
  s_chat_reply_timer = app_timer_register(CHAT_REPLY_WAIT_MS, chat_reply_timeout, NULL);
  if (!s_chat_reply_timer) {
    chat_reply_timeout(NULL);
    return false;
  }
  return true;
}

// Receive status, errors, and response chunks from PebbleKit JS.
static void inbox_received_callback(DictionaryIterator *iter, void *context) {
  if (dict_find(iter, MESSAGE_KEY_CompanionReady)) {
    // Startup is not proof that the active prompt was lost. The watch timer
    // handles a restarted companion even when every startup message is dropped.
    return;
  }
  //USR: Define suff...
  //AI: Look up any known fields that may be present in this incoming AppMessage.
  Tuple *status_tuple = dict_find(iter, MESSAGE_KEY_Status);
  Tuple *response_tuple = dict_find(iter, MESSAGE_KEY_AssistantResponse);
  Tuple *chunk_index_tuple = dict_find(iter, MESSAGE_KEY_ResponseChunkIndex);
  Tuple *chunk_done_tuple = dict_find(iter, MESSAGE_KEY_ResponseChunkDone);
  Tuple *stats_tuple = dict_find(iter, MESSAGE_KEY_StatsText);
  Tuple *tool_states_tuple = dict_find(iter, MESSAGE_KEY_ToolStates);
  Tuple *error_tuple = dict_find(iter, MESSAGE_KEY_Error);
  Tuple *request_id_tuple = dict_find(iter, MESSAGE_KEY_RequestId);
  Tuple *health_request_tuple = dict_find(iter, MESSAGE_KEY_HealthRequest);
  Tuple *tool_activity_tuple = dict_find(iter, MESSAGE_KEY_ToolActivity);
  Tuple *reset_first_run_tuple = dict_find(iter, MESSAGE_KEY_ResetFirstRunNotice);
  Tuple *replay_prompt_tuple = dict_find(iter, MESSAGE_KEY_ReplayPrompt);

#ifdef HAS_MIC_STREAM
  Tuple *voice_transcript_tuple = dict_find(iter, MESSAGE_KEY_VoiceTranscript);
  Tuple *voice_failed_tuple = dict_find(iter, MESSAGE_KEY_VoiceFailed);
  Tuple *voice_level_tuple = dict_find(iter, MESSAGE_KEY_VoiceLevel);
  if (voice_level_tuple) {
    if (s_voice_listening) {
      s_voice_level = voice_level_tuple->value->uint8;
      layer_mark_dirty(s_voice_layer);
    }
    return;
  }
  if (voice_transcript_tuple || voice_failed_tuple) {
    // Voice replies use RequestId independently of chat turns. Check it before
    // touching the current attempt or its watchdog, including after a retry.
    if (!s_voice_transcribing || !request_id_tuple ||
        request_id_tuple->value->uint32 != s_voice_attempt_id) {
      return;
    }
    s_voice_transcribing = false;
    voice_cancel_timers();
    if (voice_transcript_tuple && voice_transcript_tuple->length > 1) {
      set_voice_ui(VoiceUiHidden);
      handle_voice_transcript(voice_transcript_tuple->value->cstring, s_voice_for_choice);
    } else {
      show_voice_failure(voice_failed_tuple ? voice_failed_tuple->value->cstring : "Didn't catch that");
    }
    return;
  }
#endif

  if (reset_first_run_tuple && reset_first_run_tuple->value->int32 == 1) {
    persist_delete(PERSIST_KEY_FIRST_RUN_ACKNOWLEDGED);
  }

  // Developer replay initializes a real prompt turn without invoking phone-side AI.
  if (replay_prompt_tuple && replay_prompt_tuple->type == TUPLE_CSTRING &&
      replay_prompt_tuple->length > 1) {
    begin_prompt_turn(replay_prompt_tuple->value->cstring, "Thinking...");
    return;
  }

  // Responses from a cancelled or replaced turn must not leak into the current transcript.
  if (request_id_tuple && request_id_tuple->value->uint32 != s_active_request_id) {
    return;
  }
  if (s_cancel_pending && request_id_tuple) {
    return;
  }
  // Only activity for this request can extend the deadline, never home stats.
  if (request_id_tuple && s_request_active &&
      (status_tuple || response_tuple || error_tuple || tool_activity_tuple || health_request_tuple)) {
    if (!arm_chat_reply_timer()) return;
  }


  if (health_request_tuple && request_id_tuple) {
    send_health_data(health_request_tuple->value->cstring, request_id_tuple->value->uint32);
  }

  if (tool_activity_tuple) {
    append_tool_activity_to_history(tool_activity_tuple->value->cstring);
  }

  //USR: Default status to Ready. if status_tuple- is set, then use that for status (as a string?)
  //AI: Default to "Ready" unless the phone sent a different status string.
  const char *status = "Ready";
  if (status_tuple) {
    status = status_tuple->value->cstring;
  }

  //USR: if response_tuple is true do:
  //AI: If the message includes assistant text, process it.
  if (response_tuple) {
    if (chunk_index_tuple && !accept_response_chunk(chunk_index_tuple->value->int32)) {
      return;
    }
    //USR: se if AI respnse
    //AI: A chunk index means the reply is arriving in multiple AppMessages.
    if (chunk_index_tuple) {
      //USR: Yes, se if first word??
      //AI: Chunk 0 starts a new reply, so clear the previous response first.
      if (chunk_index_tuple->value->int32 == 0) {
        s_assistant_response[0] = '\0';
        if (s_current_ai_response_start) {
          *s_current_ai_response_start = '\0';
        }
      }
      //USR: else add to rest of response
      //AI: Add this chunk's text onto the full assistant response buffer.
      append_response_chunk(response_tuple->value->cstring);
      append_chat_history(response_tuple->value->cstring);
      s_response_started = true;
    } else {
      //USR: Else do normal start screen with status
      //AI: No chunk index means this is a complete one-piece response, so replace the old text.
      utf8_copy(s_assistant_response, sizeof(s_assistant_response), response_tuple->value->cstring);
      append_chat_history(response_tuple->value->cstring);
      s_response_started = true;
    }
  }

  //USR: If error, print error
  //AI: If the phone sent an error, show it in place of the assistant response and mark status as Error.
  if (error_tuple) {
    utf8_copy(s_assistant_response, sizeof(s_assistant_response), error_tuple->value->cstring);
    if (s_current_ai_response_start) {
      *s_current_ai_response_start = '\0';
    }
    append_chat_history("Error\n");
    append_chat_history(error_tuple->value->cstring);
    status = "Error";
    s_request_active = false;
    vibes_double_pulse();
  } else if (chunk_done_tuple && chunk_done_tuple->value->int32 == 1) {
    s_request_active = false;
    vibe_response_done();
  }

  if (status_tuple && strcmp(status, "Cancelled") == 0) {
    s_request_active = false;
  } else if (status_tuple && (strcmp(status, "Location on") == 0 || strcmp(status, "Location off") == 0 ||
                              strcmp(status, "OpenStreetMap on") == 0 || strcmp(status, "OpenStreetMap off") == 0 ||
                              strcmp(status, "Memory on") == 0 || strcmp(status, "Memory off") == 0 ||
                              strcmp(status, "Calculator on") == 0 || strcmp(status, "Calculator off") == 0 ||
                               strcmp(status, "Search on") == 0 || strcmp(status, "Search off") == 0 ||
                               strcmp(status, "Weather on") == 0 || strcmp(status, "Weather off") == 0 ||
                               strcmp(status, "Choice on") == 0 || strcmp(status, "Choice off") == 0 ||
                               strcmp(status, "Timeline on") == 0 || strcmp(status, "Timeline off") == 0 ||
                               strcmp(status, "Health on") == 0 || strcmp(status, "Health off") == 0)) {
    vibes_short_pulse();
    status = "Ready";
  }

  if (stats_tuple) {
#ifdef PBL_PLATFORM_EMERY
    utf8_copy(s_stats_text, sizeof(s_stats_text), stats_tuple->value->cstring);
#else
    const char *stats = stats_tuple->value->cstring;
    const char *first_line_end = strchr(stats, '\n');
    const char *stats_start = first_line_end ? first_line_end + 1 : stats;
    const char *stats_end = stats_start;
    for (int line = 0; line < 3; line++) {
      const char *line_end = strchr(stats_end, '\n');
      if (!line_end) {
        stats_end = stats + strlen(stats);
        break;
      }
      stats_end = line_end + (line < 2 ? 1 : 0);
    }
    size_t stats_length = (size_t)(stats_end - stats_start);
    if (stats_length >= sizeof(s_stats_text)) {
      stats_length = sizeof(s_stats_text) - 1;
    }
    memcpy(s_stats_text, stats_start, stats_length);
    s_stats_text[stats_length] = '\0';
#endif
    layer_mark_dirty(s_home_layer);
  }

  if (tool_states_tuple) {
    const char *states = tool_states_tuple->value->cstring;
    s_location_enabled = strstr(states, "location=1") != NULL;
    s_openstreetmap_enabled = strstr(states, "openstreetmap=1") != NULL;
    s_memory_enabled = strstr(states, "memory=1") != NULL;
    s_calculator_enabled = strstr(states, "calculator=1") != NULL;
    s_search_enabled = strstr(states, "search=1") != NULL;
    s_weather_enabled = strstr(states, "weather=1") != NULL;
    s_choice_enabled = strstr(states, "choice=1") != NULL;
    s_timeline_enabled = strstr(states, "timeline=1") != NULL;
    s_health_enabled = strstr(states, "health=1") != NULL;
#ifdef HAS_MIC_STREAM
    s_voice_direct = strstr(states, "direct=1") != NULL;
#endif
    const char *vibe = strstr(states, "vibe=");
    if (vibe && vibe[5] >= '0' && vibe[5] <= '4') {
      ResponseVibe response_vibe = (ResponseVibe)(vibe[5] - '0');
      if (response_vibe != s_response_vibe) {
        s_response_vibe = response_vibe;
        persist_write_int(PERSIST_KEY_RESPONSE_VIBE, response_vibe);
      }
    }
    bool voice_openrouter = strstr(states, "voice=1") != NULL;
    if (voice_openrouter != s_voice_openrouter) {
      s_voice_openrouter = voice_openrouter;
      persist_write_bool(PERSIST_KEY_VOICE_OPENROUTER, voice_openrouter);
    }
#ifdef HAS_MIC_STREAM
    s_phone_ready = true;
    if (s_voice_waiting_for_phone) {
      // Quick launch asked for voice before the phone app was running. Start it now.
      s_voice_waiting_for_phone = false;
      if (s_voice_phone_wait_timer) {
        app_timer_cancel(s_voice_phone_wait_timer);
        s_voice_phone_wait_timer = NULL;
      }
      start_voice_input(s_voice_waiting_for_choice);
    }
#endif
    if (s_show_settings) {
      layer_mark_dirty(s_settings_layer);
    }
  }

  {
    Tuple *sessions_tuple = dict_find(iter, MESSAGE_KEY_OpenSessions);
    if (sessions_tuple) {
      utf8_copy(s_sessions_text, sizeof(s_sessions_text), sessions_tuple->value->cstring);
      if (s_show_sessions) {
        update_display("Ready");
      }
    }
  }

  {
    Tuple *choice_question_tuple = dict_find(iter, MESSAGE_KEY_ChoiceQuestion);
    Tuple *choice_options_tuple = dict_find(iter, MESSAGE_KEY_ChoiceOptions);
    if (choice_question_tuple && choice_options_tuple) {
      open_choice_screen(choice_question_tuple->value->cstring, choice_options_tuple->value->cstring);
    }
  }

  {
    Tuple *choice_cancel_tuple = dict_find(iter, MESSAGE_KEY_ChoiceCancel);
    if (choice_cancel_tuple) {
      close_choice_screen();
    }
  }

  //USR: Update text/display with new info
  //AI: Rebuild and redraw the watch text view using the latest status and response.
  update_display(status);
}

static void phone_connection_changed(bool connected) {
  if (connected) return;
#ifdef HAS_MIC_STREAM
  s_phone_ready = false;
#endif
  if (!s_request_active && !s_cancel_pending) return;

  s_request_active = false;
  s_cancel_pending = false;
  // Invalidate queued replies from the interrupted turn before reconnecting.
  if (++s_active_request_id == 0) s_active_request_id = 1;
  close_choice_screen();
  append_chat_history("\n\nConnection lost. Reconnect and try again.");
  update_display("Phone disconnected");
  vibes_double_pulse();
}

static void outbox_failed_callback(DictionaryIterator *iter, AppMessageResult reason, void *context) {
#ifdef HAS_MIC_STREAM
  Tuple *voice_end = dict_find(iter, MESSAGE_KEY_VoiceEnd);
  Tuple *voice_id = dict_find(iter, MESSAGE_KEY_RequestId);
  if (voice_end) {
    if (voice_end->value->uint8 && s_voice_transcribing && voice_id &&
        voice_id->value->uint32 == s_voice_attempt_id) {
      fail_voice_delivery("Couldn't reach phone");
    }
    return;
  }
#endif
  Tuple *request_id = dict_find(iter, MESSAGE_KEY_RequestId);
  if (request_id && request_id->value->uint32 != s_active_request_id) return;
  if (dict_find(iter, MESSAGE_KEY_Prompt)) {
    s_request_active = false;
    update_display("Send failed");
    vibes_double_pulse();
  } else if (dict_find(iter, MESSAGE_KEY_CancelRequest)) {
    s_cancel_pending = false;
    s_request_active = true;
    update_display("Cancel failed");
    vibes_double_pulse();
  } else if (dict_find(iter, MESSAGE_KEY_ClearSession)) {
    s_clear_session_pending = false;
    update_display("Clear failed");
    vibes_double_pulse();
  }
}

static void outbox_sent_callback(DictionaryIterator *iter, void *context) {
  Tuple *request_id = dict_find(iter, MESSAGE_KEY_RequestId);
  if (request_id && request_id->value->uint32 != s_active_request_id) return;
  if (dict_find(iter, MESSAGE_KEY_CancelRequest)) {
    s_cancel_pending = false;
    s_active_request_id++;
    if (s_active_request_id == 0) {
      s_active_request_id = 1;
    }
    update_display("Cancelled");
  } else if (dict_find(iter, MESSAGE_KEY_ClearSession) && s_clear_session_pending) {
    s_clear_session_pending = false;
    clear_watch_session();
    s_active_request_id++;
    if (s_active_request_id == 0) {
      s_active_request_id = 1;
    }
    start_voice_input(false);
  }
}

static void inbox_dropped_callback(AppMessageResult reason, void *context) {
  if (s_request_active) {
    update_display("Message dropped");
    vibes_double_pulse();
  }
}

// Pebble dictation calls this after speech recognition succeeds or fails.
//USR: If user has finished their dictation, then send it to the Phone, else update the display with a "Dictation cancelled"
//AI: If speech recognition succeeded, send the transcription to the phone; otherwise show "Dictation cancelled".
static void handle_voice_transcript(const char *transcript, bool for_choice) {
  if (for_choice) {
    DictionaryIterator *iter;
    AppMessageResult result = app_message_outbox_begin(&iter);
    if (result != APP_MSG_OK || !iter) {
      update_display("Choice send failed");
      vibes_double_pulse();
      return;
    }
    dict_write_cstring(iter, MESSAGE_KEY_ChoiceAnswer, transcript);
    dict_write_uint32(iter, MESSAGE_KEY_RequestId, s_active_request_id);
    dict_write_end(iter);
    if (app_message_outbox_send() != APP_MSG_OK) {
      update_display("Choice send failed");
      vibes_double_pulse();
      return;
    }
    append_choice_answer_to_history(transcript);
    close_choice_screen();
    s_show_home = false;
    update_display("Sending...");
    return;
  }

  // Forward the recognized speech to the phone-side JS for AI processing.
  send_prompt(transcript);
}

static void dictation_callback(DictationSession *session, DictationSessionStatus status,
                               char *transcription, void *context) {
  if (s_choice_waiting_dictation) {
    s_choice_waiting_dictation = false;
    if (s_choice_dictation_cancelled) {
      s_choice_dictation_cancelled = false;
      return;
    }
    if (status == DictationSessionStatusSuccess) {
      handle_voice_transcript(transcription, true);
    }
    // On cancel, leave the choice screen open so user can try again/back
    return;
  }

  if (status == DictationSessionStatusSuccess) {
    handle_voice_transcript(transcription, false);
  } else {
    // Cancelling a follow-up stays in the conversation.
    if (s_chat_history[0] == '\0') {
      s_show_home = true;
    }
    update_display("Ready");
  }
}

static void start_pebble_dictation(bool for_choice) {
  if (s_choice_waiting_dictation) {
    return;
  }
  s_choice_waiting_dictation = for_choice;
  dictation_session_start(s_dictation_session);
}

#ifdef HAS_MIC_STREAM
// 0 = throw it away, 1 = a new prompt, 2 = an answer to a choice prompt.
static bool send_voice_end(bool transcribe) {
  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) != APP_MSG_OK || !iter) {
    return false;
  }
  dict_write_uint8(iter, MESSAGE_KEY_VoiceEnd, transcribe ? (s_voice_for_choice ? 2 : 1) : 0);
  dict_write_uint32(iter, MESSAGE_KEY_RequestId, s_voice_attempt_id);
  dict_write_end(iter);
  return app_message_outbox_send() == APP_MSG_OK;
}

static void format_voice_time(char *buffer, size_t size) {
  int seconds = (int)(time(NULL) - s_voice_started_at);
  if (seconds < 0) seconds = 0;
  snprintf(buffer, size, "%d:%02d", seconds / 60, seconds % 60);
}

static void draw_centered(GContext *ctx, const char *text, GFont font, GRect box) {
  graphics_draw_text(ctx, text, font, box, GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
}

static void voice_layer_update_proc(Layer *layer, GContext *ctx) {
  GRect full = layer_get_bounds(layer);
  GRect area = layer_get_unobstructed_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, full, 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_context_set_stroke_color(ctx, GColorBlack);

  GFont small_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  const char *title = s_voice_ui == VoiceUiRecording ? "Recording"
    : s_voice_ui == VoiceUiWorking ? (s_voice_direct && !s_voice_for_choice ? "Sending..." : "Transcribing...")
    : "Voice input";
  // Header that matches the app's status bar: centered text over a dotted line.
  draw_centered(ctx, title, small_font, GRect(0, -1, full.size.w, STATUS_BAR_LAYER_HEIGHT));
  for (int16_t x = 0; x < full.size.w; x += 2) {
    graphics_draw_pixel(ctx, GPoint(x, STATUS_BAR_LAYER_HEIGHT - 1));
  }

  int16_t top = STATUS_BAR_LAYER_HEIGHT;
  int16_t height = area.origin.y + area.size.h - top;
  int16_t w = full.size.w;

  if (s_voice_ui == VoiceUiRecording) {
    char time_text[12];
    format_voice_time(time_text, sizeof(time_text));
    GFont time_font = fonts_get_system_font(FONT_KEY_LECO_36_BOLD_NUMBERS);
    int16_t block_h = 44 + 8 + 26 + 10 + 18;
    int16_t y = top + (height - block_h) / 2;
    draw_centered(ctx, time_text, time_font, GRect(0, y, w, 44));
    y += 44 + 8;

    // Level meter: taller in the middle, scaled by the latest level from the phone.
    static const uint8_t shape[VOICE_METER_BARS] = { 45, 70, 90, 100, 90, 70, 45 };
    int16_t bar_w = 5, gap = 3;
    int16_t meter_w = VOICE_METER_BARS * bar_w + (VOICE_METER_BARS - 1) * gap;
    int16_t x = (w - meter_w) / 2;
    graphics_context_set_fill_color(ctx, GColorBlack);
    for (int i = 0; i < VOICE_METER_BARS; i++) {
      int16_t bar_h = 3 + (int16_t)((int32_t)23 * s_voice_level * shape[i] / 10000);
      graphics_fill_rect(ctx, GRect(x + i * (bar_w + gap), y + (26 - bar_h) / 2, bar_w, bar_h), 1, GCornersAll);
    }
    y += 26 + 10;
    draw_centered(ctx, "SELECT send    BACK cancel", small_font, GRect(0, y, w, 18));

    // Next to the firmware's mic square, once the Listening bar has shrunk.
    GRect accessory;
    if (layer_get_mic_accessory_bounds(layer, &accessory)) {
      GFont acc_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
      GRect text_box = GRect(accessory.origin.x + 8, accessory.origin.y + (accessory.size.h - 22) / 2,
                             accessory.size.w - 8, 22);
      graphics_draw_text(ctx, time_text, acc_font, text_box, GTextOverflowModeTrailingEllipsis,
                         GTextAlignmentLeft, NULL);
    }
    return;
  }

  if (s_voice_ui == VoiceUiWorking) {
    GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_24);
    const char *text = s_voice_direct && !s_voice_for_choice ? "Sending your voice..." : "Turning speech into text...";
    draw_centered(ctx, text, font, GRect(8, top + height / 2 - 30, w - 16, 60));
    return;
  }

  // Failed
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  draw_centered(ctx, s_voice_failure, font, GRect(8, top + height / 2 - 40, w - 16, 56));
  draw_centered(ctx, "SELECT try again    BACK close", small_font, GRect(0, top + height / 2 + 20, w, 18));
}

static void voice_cancel_timers(void) {
  if (s_voice_response_timer) {
    app_timer_cancel(s_voice_response_timer);
    s_voice_response_timer = NULL;
  }
  if (s_voice_timer) {
    app_timer_cancel(s_voice_timer);
    s_voice_timer = NULL;
  }
  if (s_voice_tick_timer) {
    app_timer_cancel(s_voice_tick_timer);
    s_voice_tick_timer = NULL;
  }
}

static void set_voice_ui(VoiceUi ui) {
  s_voice_ui = ui;
  if (s_voice_layer) {
    layer_set_hidden(s_voice_layer, ui == VoiceUiHidden);
    layer_mark_dirty(s_voice_layer);
  }
}

// Close the voice screen and go back to wherever the user started from.
static void close_voice_ui(void) {
  voice_cancel_timers();
  set_voice_ui(VoiceUiHidden);
  if (!s_voice_for_choice && s_chat_history[0] == '\0') {
    s_show_home = true;
  }
  update_display("Ready");
}

static void show_voice_failure(const char *message) {
  voice_cancel_timers();
  snprintf(s_voice_failure, sizeof(s_voice_failure), "%s", message);
  vibes_double_pulse();
  set_voice_ui(VoiceUiFailed);
}

static void voice_tick(void *context) {
  s_voice_tick_timer = app_timer_register(1000, voice_tick, NULL);
  layer_mark_dirty(s_voice_layer);
}

// Never resend a transcription command: an ACK can be lost after the phone accepted it.
static void fail_voice_delivery(const char *message) {
  s_voice_transcribing = false;
  send_voice_end(false); // Best effort: discard audio and abort phone-side transcription.
  show_voice_failure(message);
}

static void voice_response_timeout(void *context) {
  s_voice_response_timer = NULL;
  if (s_voice_transcribing) {
    fail_voice_delivery("Voice timed out");
  }
}

// SELECT while recording: stop the mic and ask the phone for the transcript.
static void finish_voice_recording(void) {
  if (!s_voice_listening) {
    return;
  }
  voice_cancel_timers();
  s_voice_listening = false;
  mic_stream_to_phone_stop();
  if (!send_voice_end(true)) {
    fail_voice_delivery("Couldn't reach phone");
    return;
  }
  s_voice_transcribing = true;
  set_voice_ui(VoiceUiWorking);
  s_voice_response_timer = app_timer_register(VOICE_RESPONSE_WAIT_MS, voice_response_timeout, NULL);
  if (!s_voice_response_timer) {
    fail_voice_delivery("Voice timer failed");
  }
}

// BACK while recording or transcribing: drop the audio.
static void cancel_voice_recording(void) {
  if (s_voice_listening) {
    mic_stream_to_phone_stop();
  }
  s_voice_listening = false;
  s_voice_transcribing = false;
  send_voice_end(false);
  close_voice_ui();
}

static void voice_timer_callback(void *context) {
  s_voice_timer = NULL;
  finish_voice_recording();
}

static void voice_stream_started(void *context) {
  s_voice_stream_started = true;
  s_voice_started_at = time(NULL);
  vibes_short_pulse();
  layer_mark_dirty(s_voice_layer);
}

static void voice_stream_stopped(MicStreamStopReason reason, void *context) {
  // A delayed stop notification must not tear down the transcription watchdog.
  if (!s_voice_listening) return;
  voice_cancel_timers();
  bool was_started = s_voice_stream_started;
  s_voice_listening = false;
  s_voice_stream_started = false;
  if (!was_started && reason == MicStreamStopReasonPhone) {
    // The phone refused the stream, usually because the microphone permission isn't allowed
    // yet. Use Pebble dictation this time so the user isn't stuck.
    set_voice_ui(VoiceUiHidden);
    update_display("Mic not allowed");
    start_pebble_dictation(s_voice_for_choice);
    return;
  }
  send_voice_end(false);
  show_voice_failure(reason == MicStreamStopReasonFocusLost ? "Recording interrupted" : "Recording stopped");
}
#endif

#ifdef HAS_MIC_STREAM
// The phone app never answered, so fall back to Pebble dictation.
static void voice_phone_wait_timeout(void *context) {
  s_voice_phone_wait_timer = NULL;
  if (s_voice_waiting_for_phone) {
    s_voice_waiting_for_phone = false;
    start_pebble_dictation(s_voice_waiting_for_choice);
  }
}
#endif

// Start listening for a prompt or a choice answer.
static void start_voice_input(bool for_choice) {
#ifdef HAS_MIC_STREAM
  if (s_voice_waiting_for_phone) {
    return;
  }
  if (s_voice_openrouter && !s_phone_ready) {
    // Right after launch the phone app isn't running yet and would refuse the mic stream,
    // which used to open Pebble dictation on top of the recording screen. Wait for it.
    s_voice_waiting_for_phone = true;
    s_voice_waiting_for_choice = for_choice;
    s_voice_phone_wait_timer = app_timer_register(VOICE_PHONE_WAIT_MS, voice_phone_wait_timeout, NULL);
    update_display("Waiting for phone...");
    return;
  }
  if (s_voice_openrouter && !s_voice_listening && !s_voice_transcribing) {
    voice_cancel_timers();
    if (++s_voice_attempt_id == 0) s_voice_attempt_id = 1;
    s_voice_for_choice = for_choice;
    s_voice_stream_started = false;
    MicStreamStartResult result = mic_stream_to_phone_start(
        (MicStreamHandlers){
          .started = voice_stream_started,
          .stopped = voice_stream_stopped,
        },
        NULL);
    if (result == MicStreamStartOk) {
      s_voice_listening = true;
      s_voice_level = 0;
      s_voice_started_at = time(NULL);
      s_voice_timer = app_timer_register(VOICE_MAX_RECORD_MS, voice_timer_callback, NULL);
      s_voice_tick_timer = app_timer_register(1000, voice_tick, NULL);
      set_voice_ui(VoiceUiRecording);
      return;
    }
    APP_LOG(APP_LOG_LEVEL_WARNING, "Mic stream failed: %d", (int)result);
  }
#endif
  start_pebble_dictation(for_choice);
}

// The recording screen covers everything, so buttons must not act on the screens under it.
static bool voice_ui_visible(void) {
#ifdef HAS_MIC_STREAM
  return s_voice_ui != VoiceUiHidden;
#else
  return false;
#endif
}

// SELECT is the only app-specific button action; UP/DOWN are kept for scrolling.
static void select_click_handler(ClickRecognizerRef recognizer, void *context) {
#ifdef HAS_MIC_STREAM
  if (s_voice_listening) {
    finish_voice_recording();
    return;
  }
  if (s_voice_transcribing) {
    return;
  }
  if (s_voice_ui == VoiceUiFailed) {
    start_voice_input(s_voice_for_choice);
    return;
  }
#endif
  if (s_show_new_session) {
    if (s_new_session_selection == 0) {
      cancel_new_session_screen();
    } else {
      confirm_new_session();
    }
    return;
  }

  if (s_show_choice) {
    if (choice_question_unread(layer_get_bounds(s_choice_layer))) {
      scroll_choice_question(layer_get_bounds(s_choice_layer), true);
      layer_mark_dirty(s_choice_layer);
      return;
    }
    if (s_choice_selection >= 0 && s_choice_selection < s_choice_option_count) {
      if (strcmp(s_choice_options[s_choice_selection], "Say your own") == 0) {
        start_voice_input(true);
      } else {
        send_choice_answer();
      }
    }
    return;
  }

  if (s_show_settings) {
    toggle_selected_setting();
    return;
  }

  // Listen for a prompt, with the custom STT or Pebble's dictation UI.
  start_voice_input(false);
}

static void select_long_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_show_choice || s_show_new_session || s_voice_listening || s_voice_transcribing ||
      voice_ui_visible()) {
    return;
  }
  open_new_session_screen();
}

static void back_click_handler(ClickRecognizerRef recognizer, void *context) {
#ifdef HAS_MIC_STREAM
  if (s_voice_listening || s_voice_transcribing) {
    cancel_voice_recording();
    return;
  }
  if (s_voice_ui == VoiceUiFailed) {
    close_voice_ui();
    return;
  }
#endif
  if (s_show_new_session) {
    cancel_new_session_screen();
    return;
  }

  if (s_show_choice) {
    DictionaryIterator *iter;
    AppMessageResult result = app_message_outbox_begin(&iter);
    if (result == APP_MSG_OK && iter) {
      dict_write_uint8(iter, MESSAGE_KEY_ChoiceCancel, 1);
      dict_write_uint32(iter, MESSAGE_KEY_RequestId, s_active_request_id);
      dict_write_end(iter);
      app_message_outbox_send();
    }
    close_choice_screen();
    return;
  }

  if (s_show_settings) {
    s_show_settings = false;
    s_show_home = s_settings_return_home;
    update_display("Ready");
    return;
  }

  if (s_show_sessions) {
    s_show_sessions = false;
    s_show_home = s_settings_return_home;
    update_display("Ready");
    return;
  }

  if (s_request_active) {
    if (send_simple_command(MESSAGE_KEY_CancelRequest, "Cancel failed")) {
      s_request_active = false;
      s_cancel_pending = true;
      update_display("Cancelling...");
    }
    return;
  }

  if (!s_show_home) {
    s_show_home = true;
    update_display("Ready");
    return;
  }

  window_stack_pop(true);
}

static void up_long_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_show_choice || s_show_new_session || voice_ui_visible()) {
    return;
  }
  open_settings_screen();
}

static void down_long_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_show_choice || s_show_new_session || voice_ui_visible()) {
    return;
  }
  open_sessions_screen();
}

static void up_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (voice_ui_visible()) {
    return;
  }
  if (s_show_new_session) {
    s_new_session_selection = 0;
    layer_mark_dirty(s_new_session_layer);
    return;
  }

  if (s_show_choice) {
    GRect bounds = layer_get_bounds(s_choice_layer);
    if (s_choice_selection == 0 && choice_options_offset(bounds) < 0) {
      scroll_choice_question(bounds, false);
    } else {
      s_choice_selection = (s_choice_selection + s_choice_option_count - 1) % s_choice_option_count;
      scroll_choice_selection_into_view();
    }
    layer_mark_dirty(s_choice_layer);
    return;
  }

  if (s_show_settings) {
    int8_t count = settings_row_count();
    s_settings_selection = (s_settings_selection + count - 1) % count;
    update_display("Ready");
  } else if (s_show_home) {
    open_settings_screen();
  } else {
    scroll_layer_set_content_offset(s_scroll_layer,
                                    GPoint(0, scroll_layer_get_content_offset(s_scroll_layer).y + 40), false);
    update_chat_auto_follow_from_offset();
  }
}

static void down_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (voice_ui_visible()) {
    return;
  }
  if (s_show_new_session) {
    s_new_session_selection = 1;
    layer_mark_dirty(s_new_session_layer);
    return;
  }

  if (s_show_choice) {
    GRect bounds = layer_get_bounds(s_choice_layer);
    if (choice_question_unread(bounds)) {
      scroll_choice_question(bounds, true);
    } else {
      s_choice_selection = (s_choice_selection + 1) % s_choice_option_count;
      scroll_choice_selection_into_view();
    }
    layer_mark_dirty(s_choice_layer);
    return;
  }

  if (s_show_settings) {
    s_settings_selection = (s_settings_selection + 1) % settings_row_count();
    update_display("Ready");
  } else if (s_show_home) {
    open_sessions_screen();
  } else {
    scroll_layer_set_content_offset(s_scroll_layer,
                                    GPoint(0, scroll_layer_get_content_offset(s_scroll_layer).y - 40), false);
    update_chat_auto_follow_from_offset();
  }
}

static void toggle_selected_setting(void) {
  switch (s_settings_selection) {
    case 0:
      send_simple_command(MESSAGE_KEY_ToggleLocation, "Toggle failed");
      break;
    case 1:
      send_simple_command(MESSAGE_KEY_ToggleOpenStreetMap, "Toggle failed");
      break;
    case 2:
      send_simple_command(MESSAGE_KEY_ToggleMemory, "Toggle failed");
      break;
    case 3:
      send_simple_command(MESSAGE_KEY_ToggleCalculator, "Toggle failed");
      break;
    case 4:
      send_simple_command(MESSAGE_KEY_ToggleSearch, "Toggle failed");
      break;
    case 5:
      send_simple_command(MESSAGE_KEY_ToggleWeather, "Toggle failed");
      break;
    case 6:
      send_simple_command(MESSAGE_KEY_ToggleChoice, "Toggle failed");
      break;
    case 7:
      send_simple_command(MESSAGE_KEY_ToggleTimeline, "Toggle failed");
      break;
    case 8:
      send_simple_command(MESSAGE_KEY_ToggleHealth, "Toggle failed");
      break;
  }
}

#ifdef _PBL_API_EXISTS_touch_service_subscribe
static void scroll_by_delta(int16_t delta_y) {
  GSize content_size = scroll_layer_get_content_size(s_scroll_layer);
  GRect bounds = layer_get_bounds(scroll_layer_get_layer(s_scroll_layer));
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  int16_t min_y = bounds.size.h - content_size.h;

  if (min_y > 0) {
    min_y = 0;
  }

  offset.y += delta_y;
  if (offset.y > 0) {
    offset.y = 0;
  } else if (offset.y < min_y) {
    offset.y = min_y;
  }

  scroll_layer_set_content_offset(s_scroll_layer, offset, false);
  update_chat_auto_follow_from_offset();
}

static void touch_handler(const TouchEvent *event, void *context) {
  switch (event->type) {
    case TouchEvent_Touchdown:
      s_touch_last_y = event->y;
      break;

    case TouchEvent_PositionUpdate: {
      int16_t delta = event->y - s_touch_last_y;
      scroll_by_delta(delta);
      s_touch_last_y = event->y;
      break;
    }

    case TouchEvent_Liftoff:
      break;
  }
}
#endif

// The ScrollLayer installs UP/DOWN scrolling, then calls this so SELECT can be added.
static void scroll_click_config_provider(void *context) {
  // Bind the SELECT button to our custom handler.
  window_single_click_subscribe(BUTTON_ID_BACK, back_click_handler);
  window_single_click_subscribe(BUTTON_ID_UP, up_click_handler);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click_handler);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
  window_long_click_subscribe(BUTTON_ID_SELECT, 700, select_long_click_handler, NULL);
  window_long_click_subscribe(BUTTON_ID_UP, 700, up_long_click_handler, NULL);
  window_long_click_subscribe(BUTTON_ID_DOWN, 700, down_long_click_handler, NULL);
}

// Create the plain scrollable text UI.
static void window_load(Window *window) {
  // Get the root layer and its bounds so child layers can be sized to fill the screen.
  Layer *window_layer = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(window_layer);

  //AI: Add a top status bar like Bobby's session screen.
  s_status_layer = status_bar_layer_create();
  status_bar_layer_set_colors(s_status_layer, GColorWhite, GColorBlack);
  status_bar_layer_set_separator_mode(s_status_layer, StatusBarLayerSeparatorModeDotted);
  layer_add_child(window_layer, status_bar_layer_get_layer(s_status_layer));

  //AI: The bottom layer is used by Pebble's content indicator to show more content below.
  s_scroll_indicator_down = layer_create(GRect(0, bounds.size.h - STATUS_BAR_LAYER_HEIGHT, bounds.size.w, STATUS_BAR_LAYER_HEIGHT));

  // Create a ScrollLayer so long responses can be read with UP/DOWN.
  s_scroll_layer = scroll_layer_create(GRect(0, STATUS_BAR_LAYER_HEIGHT, bounds.size.w, bounds.size.h - STATUS_BAR_LAYER_HEIGHT));
  scroll_layer_set_shadow_hidden(s_scroll_layer, true);
  scroll_layer_set_callbacks(s_scroll_layer, (ScrollLayerCallbacks) {
    .click_config_provider = scroll_click_config_provider
  });
  scroll_layer_set_click_config_onto_window(s_scroll_layer, window);
  layer_add_child(window_layer, scroll_layer_get_layer(s_scroll_layer));

  //AI: Configure Bobby-like up/down scroll indicators in the status and bottom indicator layers.
  ContentIndicator *indicator = scroll_layer_get_content_indicator(s_scroll_layer);
  ContentIndicatorConfig up_config = (ContentIndicatorConfig) {
    .layer = status_bar_layer_get_layer(s_status_layer),
    .times_out = true,
    .alignment = GAlignCenter,
    .colors = { .foreground = GColorBlack, .background = GColorWhite }
  };
  content_indicator_configure_direction(indicator, ContentIndicatorDirectionUp, &up_config);
  ContentIndicatorConfig down_config = (ContentIndicatorConfig) {
    .layer = s_scroll_indicator_down,
    .times_out = true,
    .alignment = GAlignCenter,
    .colors = { .foreground = GColorBlack, .background = GColorWhite }
  };
  content_indicator_configure_direction(indicator, ContentIndicatorDirectionDown, &down_config);

  //AI: Create separate label/body layers instead of one giant text blob.
  s_prompt_label_layer = text_layer_create(GRectZero);
  configure_label_layer(s_prompt_label_layer, "You");
  scroll_layer_add_child(s_scroll_layer, text_layer_get_layer(s_prompt_label_layer));

  s_prompt_layer = text_layer_create(GRectZero);
  configure_message_layer(s_prompt_layer);
  scroll_layer_add_child(s_scroll_layer, text_layer_get_layer(s_prompt_layer));

  s_assistant_label_layer = text_layer_create(GRectZero);
  configure_label_layer(s_assistant_label_layer, "Assistant");
  scroll_layer_add_child(s_scroll_layer, text_layer_get_layer(s_assistant_label_layer));

  s_assistant_layer = text_layer_create(GRectZero);
  configure_message_layer(s_assistant_layer);
  scroll_layer_add_child(s_scroll_layer, text_layer_get_layer(s_assistant_layer));

  s_history_layer = layer_create(GRectZero);
  layer_set_update_proc(s_history_layer, history_layer_update_proc);
  scroll_layer_add_child(s_scroll_layer, s_history_layer);

  s_home_layer = layer_create(GRect(0, 0, bounds.size.w, bounds.size.h - STATUS_BAR_LAYER_HEIGHT));
  layer_set_update_proc(s_home_layer, home_layer_update_proc);
  scroll_layer_add_child(s_scroll_layer, s_home_layer);

  s_new_session_layer = layer_create(GRectZero);
  layer_set_update_proc(s_new_session_layer, new_session_layer_update_proc);
  scroll_layer_add_child(s_scroll_layer, s_new_session_layer);

  s_status_message_layer = text_layer_create(GRectZero);
  configure_message_layer(s_status_message_layer);
  text_layer_set_text_color(s_status_message_layer, GColorDarkGray);
  scroll_layer_add_child(s_scroll_layer, text_layer_get_layer(s_status_message_layer));

  s_settings_layer = layer_create(GRectZero);
  layer_set_update_proc(s_settings_layer, settings_layer_update_proc);
  scroll_layer_add_child(s_scroll_layer, s_settings_layer);

  s_sessions_layer = layer_create(GRectZero);
  layer_set_update_proc(s_sessions_layer, sessions_layer_update_proc);
  scroll_layer_add_child(s_scroll_layer, s_sessions_layer);

  s_choice_layer = layer_create(GRect(0, STATUS_BAR_LAYER_HEIGHT, bounds.size.w, bounds.size.h - STATUS_BAR_LAYER_HEIGHT));
  layer_set_update_proc(s_choice_layer, choice_layer_update_proc);
  layer_add_child(window_layer, s_choice_layer);
  layer_set_hidden(s_choice_layer, true);

  //AI: This must be added after the scroll layer so the down indicator appears on top.
  layer_add_child(window_layer, s_scroll_indicator_down);

#ifdef HAS_MIC_STREAM
  // Added last so the recording screen covers everything, including the status bar.
  s_voice_layer = layer_create(bounds);
  layer_set_update_proc(s_voice_layer, voice_layer_update_proc);
  layer_add_child(window_layer, s_voice_layer);
  layer_set_hidden(s_voice_layer, true);
#endif

  // Show the initial idle screen.
  update_display("Ready");
}

//AI: Quick launch should behave like Bobby: open the app and immediately start listening.
static void window_appear(Window *window) {
#ifdef _PBL_API_EXISTS_touch_service_subscribe
  touch_service_subscribe(touch_handler, NULL);
#endif

  if (s_start_dictation_on_appear && !s_show_first_run) {
    s_start_dictation_on_appear = false;
    start_voice_input(false);
  }
}

static void window_disappear(Window *window) {
#ifdef _PBL_API_EXISTS_touch_service_subscribe
  touch_service_unsubscribe();
#endif
}

static void dismiss_first_run_screen(ClickRecognizerRef recognizer, void *context) {
  persist_write_bool(PERSIST_KEY_FIRST_RUN_ACKNOWLEDGED, true);
  s_show_first_run = false;
  window_stack_pop(true);
}

static void close_app_from_first_run(ClickRecognizerRef recognizer, void *context) {
  window_stack_pop_all(true);
}

static void first_run_click_config_provider(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, dismiss_first_run_screen);
  window_single_click_subscribe(BUTTON_ID_BACK, close_app_from_first_run);
}

static void first_run_window_load(Window *window) {
  Layer *window_layer = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(window_layer);
  int16_t text_width = bounds.size.w - (PADDING * 2);
  GFont title_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GFont body_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  GSize title_size = graphics_text_layout_get_content_size(
    FIRST_RUN_TITLE, title_font, GRect(0, 0, text_width, TEXT_MEASURE_HEIGHT),
    GTextOverflowModeWordWrap, GTextAlignmentLeft);
  GSize body_size = graphics_text_layout_get_content_size(
    FIRST_RUN_BODY, body_font, GRect(0, 0, text_width, TEXT_MEASURE_HEIGHT),
    GTextOverflowModeWordWrap, GTextAlignmentLeft);
  int16_t body_y = PADDING + title_size.h + PADDING;
  int16_t content_height = body_y + body_size.h + PADDING;

  s_first_run_scroll_layer = scroll_layer_create(bounds);
  scroll_layer_set_shadow_hidden(s_first_run_scroll_layer, true);
  scroll_layer_set_callbacks(s_first_run_scroll_layer, (ScrollLayerCallbacks) {
    .click_config_provider = first_run_click_config_provider
  });
  scroll_layer_set_click_config_onto_window(s_first_run_scroll_layer, window);
  scroll_layer_set_content_size(s_first_run_scroll_layer,
                                GSize(bounds.size.w, content_height));
  layer_add_child(window_layer, scroll_layer_get_layer(s_first_run_scroll_layer));

  s_first_run_title_layer = text_layer_create(
    GRect(PADDING, PADDING, text_width, title_size.h));
  text_layer_set_text(s_first_run_title_layer, FIRST_RUN_TITLE);
  text_layer_set_font(s_first_run_title_layer, title_font);
  text_layer_set_text_color(s_first_run_title_layer, ACCENT_AI);
  text_layer_set_background_color(s_first_run_title_layer, GColorClear);
  scroll_layer_add_child(s_first_run_scroll_layer,
                         text_layer_get_layer(s_first_run_title_layer));

  s_first_run_body_layer = text_layer_create(
    GRect(PADDING, body_y, text_width, body_size.h));
  text_layer_set_text(s_first_run_body_layer, FIRST_RUN_BODY);
  text_layer_set_font(s_first_run_body_layer, body_font);
  text_layer_set_text_color(s_first_run_body_layer, GColorBlack);
  text_layer_set_background_color(s_first_run_body_layer, GColorClear);
  text_layer_set_overflow_mode(s_first_run_body_layer, GTextOverflowModeWordWrap);
  scroll_layer_add_child(s_first_run_scroll_layer,
                         text_layer_get_layer(s_first_run_body_layer));
}

static void first_run_window_unload(Window *window) {
  text_layer_destroy(s_first_run_title_layer);
  text_layer_destroy(s_first_run_body_layer);
  scroll_layer_destroy(s_first_run_scroll_layer);
}

// Destroy UI objects created in window_load().
static void window_unload(Window *window) {
  // These objects were heap-allocated in window_load(), so they must be destroyed here.
  text_layer_destroy(s_prompt_label_layer);
  text_layer_destroy(s_prompt_layer);
  text_layer_destroy(s_assistant_label_layer);
  text_layer_destroy(s_assistant_layer);
  layer_destroy(s_history_layer);
  layer_destroy(s_home_layer);
  layer_destroy(s_new_session_layer);
  text_layer_destroy(s_status_message_layer);
  layer_destroy(s_settings_layer);
  layer_destroy(s_sessions_layer);
  layer_destroy(s_choice_layer);
#ifdef HAS_MIC_STREAM
  layer_destroy(s_voice_layer);
  s_voice_layer = NULL;
#endif
  status_bar_layer_destroy(s_status_layer);
  layer_destroy(s_scroll_indicator_down);
  scroll_layer_destroy(s_scroll_layer);
}

// App setup: create the window, open AppMessage, and create dictation.
static void init(void) {
  s_show_first_run = !persist_exists(PERSIST_KEY_FIRST_RUN_ACKNOWLEDGED);
  s_window = window_create(); //USR: Create window and call it s_window
  //AI: Creates a Window object and stores its pointer in s_window.
  window_set_window_handlers(s_window, (WindowHandlers) { //USR: something with the scroll layer?
    //AI: Register which functions Pebble should call when this window loads and unloads.
    .load = window_load,
    .appear = window_appear,
    .disappear = window_disappear,
    .unload = window_unload
  });

  app_message_register_inbox_received(inbox_received_callback); //USR: IDK, something with the AppMessage?
  app_message_register_inbox_dropped(inbox_dropped_callback);
  app_message_register_outbox_failed(outbox_failed_callback);
  app_message_register_outbox_sent(outbox_sent_callback);
  //AI: Register the function that should run when a message arrives from the phone.
  app_message_open(4096, 2048); //USR: AGAIN, something with the AppMessage?
  //AI: Open AppMessage with a 4096-byte inbox and a 2048-byte outbox.

  s_dictation_session = dictation_session_create(DICTATION_BUFFER_SIZE, dictation_callback, NULL); //USR: Start the dictation deamon? with a buffersize?
  //AI: Create a dictation session; Pebble will call dictation_callback when speech recognition finishes.
  dictation_session_enable_confirmation(s_dictation_session, false); // Purposly set to false

  s_start_dictation_on_appear = launch_reason() == APP_LAUNCH_QUICK_LAUNCH;
  s_voice_openrouter = persist_read_bool(PERSIST_KEY_VOICE_OPENROUTER);
  if (persist_exists(PERSIST_KEY_RESPONSE_VIBE)) {
    s_response_vibe = (ResponseVibe)persist_read_int(PERSIST_KEY_RESPONSE_VIBE);
  }
  window_stack_push(s_window, true); //USR: Make our window appear on the screen
  connection_service_subscribe((ConnectionHandlers) {
    .pebble_app_connection_handler = phone_connection_changed
  });
  //AI: Push the window onto Pebble's window stack so it appears on screen, with animation.

  if (s_show_first_run) {
    s_first_run_window = window_create();
    window_set_window_handlers(s_first_run_window, (WindowHandlers) {
      .load = first_run_window_load,
      .unload = first_run_window_unload
    });
    window_stack_push(s_first_run_window, true);
  }
}

// Release resources before the app exits.
static void deinit(void) {
  stop_chat_reply_timer();
  connection_service_unsubscribe();
#ifdef HAS_MIC_STREAM
  voice_cancel_timers();
  mic_stream_to_phone_stop();
#endif
  // Tear down runtime objects created during init().
  dictation_session_destroy(s_dictation_session);
  if (s_first_run_window) {
    window_destroy(s_first_run_window);
  }
  window_destroy(s_window);
}

int main(void) {
  // Set up the app's objects and message handlers.
  init();
  // Hand control to Pebble so it can dispatch button, dictation, and AppMessage events.
  app_event_loop();
  // Clean up after the event loop exits, usually when the app is closing.
  deinit();
}
