"""Check that a long question must be fully shown before a choice can be picked."""
import pathlib
import subprocess
import tempfile

source = pathlib.Path('src/c/main.c').read_text()


def between(start, end):
    a = source.index(start)
    return source[a:source.index(end, a)]


def choice_branch(handler):
    """The `if (s_show_choice) { ... }` block of a click handler, as its own function."""
    a = source.index('static void ' + handler + '(ClickRecognizerRef recognizer, void *context) {')
    a = source.index('  if (s_show_choice) {', a)
    pos = source.index('{', a) + 1
    depth = 1
    while depth:
        depth += (source[pos] == '{') - (source[pos] == '}')
        pos += 1
    return 'static void ' + handler + '(void) {\n' + source[a:pos] + '\n}\n'


program = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef int GFont;
typedef struct { struct { int16_t x, y; } origin; struct { int16_t w, h; } size; } GRect;
#define FONT_KEY_GOTHIC_18 18
#define FONT_KEY_GOTHIC_18_BOLD 19
#define fonts_get_system_font(key) (key)
#define PADDING 5
#define DIVIDER_GAP 6
#define ROW_HEIGHT 30
#define SETTINGS_SCROLL_MARGIN 10
#define CHOICE_MORE_HEIGHT 20
static int16_t question_h, screen_w, screen_h;
static char s_choice_question[256] = "Question?";
static char s_choice_options[8][256] = {"Run it #1", "Cancel", "Say your own"};
static int s_choice_option_count = 3, s_choice_selection;
static int16_t s_choice_scroll_offset;
static void *s_choice_layer;
static bool s_show_choice = true;
static int answers, voices;
static GRect layer_get_bounds(void *layer) { GRect r = {{0, 0}, {screen_w, screen_h}}; return r; }
static void layer_mark_dirty(void *layer) {}
static void send_choice_answer(void) { answers++; }
static void start_voice_input(bool choice) { voices++; }
static int16_t measure_text_height(const char *text, GFont font, int16_t width) {
  return font == FONT_KEY_GOTHIC_18_BOLD ? question_h : 18;
}
''' + between('static int16_t choice_option_height(', 'static int16_t layout_choice_text(') \
    + between('static void scroll_choice_selection_into_view(', 'static void choice_layer_update_proc(') \
    + ''.join(choice_branch(h) for h in ['select_click_handler', 'up_click_handler', 'down_click_handler']) + r'''
static void reset(void) { s_choice_selection = 0; s_choice_scroll_offset = 0; answers = 0; }

static void check_screen(int16_t w, int16_t h) {
  screen_w = w; screen_h = h;
  // Short question: it stays pinned and Select answers at once.
  question_h = 20; reset();
  select_click_handler();
  assert(answers == 1 && s_choice_scroll_offset == 0);

  for (question_h = 20; question_h < 700; question_h++) {
    for (int use_select = 0; use_select < 2; use_select++) {
      reset();
      GRect bounds = layer_get_bounds(NULL);
      int16_t header = choice_header_height(w);
      int seen = 0, presses = 0;
      while (choice_question_unread(bounds)) {
        // Each page starts no later than where the last one ended, above the hint strip.
        assert(-s_choice_scroll_offset <= seen);
        seen = -s_choice_scroll_offset + h - CHOICE_MORE_HEIGHT;
        if (use_select) select_click_handler(); else down_click_handler();
        assert(answers == 0 && s_choice_selection == 0);
        assert(++presses < 50);
      }
      if (presses) {
        assert(-s_choice_scroll_offset <= seen);
      }
      // The whole question has been shown and the first option is on screen.
      assert(header + s_choice_scroll_offset + choice_option_height("x", 18, w) <= h);
      select_click_handler();
      assert(answers == 1);
      // Moving through the options and back keeps the highlighted row visible.
      for (int i = 0; i < 2; i++) {
        down_click_handler();
        int16_t top = header + s_choice_scroll_offset + s_choice_selection * ROW_HEIGHT;
        assert(s_choice_selection == i + 1 && top >= 0 && top + ROW_HEIGHT <= h);
      }
      up_click_handler(); up_click_handler();
      assert(s_choice_selection == 0 && !choice_question_unread(bounds));
      // Up scrolls a long question back to its start and blocks picking again.
      if (choice_options_offset(bounds) < 0) {
        for (int i = 0; i < 50; i++) up_click_handler();
        assert(s_choice_scroll_offset == 0 && s_choice_selection == 0);
        answers = 0;
        select_click_handler();
        assert(answers == 0);
      }
    }
  }
}

int main(void) {
  check_screen(144, 152);  // basalt, diorite
  check_screen(200, 212);  // emery
  return 0;
}
'''

with tempfile.TemporaryDirectory() as directory:
    c_file = pathlib.Path(directory) / 'choice_scroll.c'
    binary = pathlib.Path(directory) / 'choice_scroll'
    c_file.write_text(program)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Werror', '-Wno-unused-function', str(c_file), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
print('choice scroll test passed')
