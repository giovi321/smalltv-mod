// MessageWrap.h - where a long message on the message screen, or the second line
// of the boot screen, breaks into lines.
//
// Pure logic: no Arduino headers, no String, no heap, so the native tests can
// run it. The long wait and refusal texts of the theme mode are drawn exactly
// when the heap is short, and the loop stack is nearly full, so the code that
// draws them must not allocate. A line is a small record that points into the
// original text; nothing is copied until gfxDrawWrapped() draws it (it serves
// gfxMessage() and gfxBoot()).
//
// The built-in font is 6x8 px, scaled by the text size. At size 2 a character
// is 12 px wide, so 20 of them fill the 240 px screen; a longer text used to
// start at the left edge and run off the right one. The boot screen has the same
// limit: its second line can be "WiFi: <name>" (up to 47 characters).
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace smalltv {

static const uint8_t MSG_CHARS = 20;   // 240 px / (6 px font * text size 2)
static const uint8_t MSG_LINES = 6;    // the last line must end on the screen, see below
static const int MSG_Y = 130;          // first line (the title is above it)
static const int MSG_PITCH = 18;       // 16 px of text + 2 px gap
// MSG_Y + (MSG_LINES - 1) * MSG_PITCH + 16 = 236 <= 240. A seventh line would end at 254.

// One line of the wrapped text. `start` is the offset of its first character in
// the original text; `len` is the number of characters drawn (at most the
// width asked for). A run of spaces inside a line is drawn as one space, so
// the line is read with wrapCopy(), not by cutting `len` bytes out of the text.
struct WrapLine {
  uint16_t start;
  uint8_t len;
};

// Breaks `text` into lines of at most `maxChars` characters and writes up to
// `maxLines` of them to `out`; returns how many. Rules:
//  - A word is a run of characters that are not ' '. Spaces before the first
//    word, after the last one and between words are not kept as they are: a
//    line has single spaces between its words and does not start or end with one.
//  - Greedy: a line takes the next word if the line stays at most `maxChars`
//    long, the space included.
//  - A word longer than `maxChars` starts on a new line (unless the current line
//    is empty) and is cut into pieces of exactly `maxChars` characters; the last
//    piece is shorter, and the next word may follow it on the same line.
//  - Text that does not fit in `maxLines` lines is dropped, without an ellipsis.
//  - nullptr, "" and only spaces give 0 lines; `maxLines` 0 writes nothing.
//  - Bytes are counted, not characters: the built-in font draws bytes (ASCII).
//  - A text is read up to 65535 bytes (the offset of a line is 16 bits).
inline uint8_t wrapLines(const char* text, uint8_t maxChars, WrapLine* out, uint8_t maxLines) {
  if (!text || !out || maxChars == 0 || maxLines == 0) return 0;
  uint8_t n = 0;          // lines written
  bool open = false;      // a line is being built
  uint16_t start = 0;     // its first character
  uint8_t len = 0;        // and its length so far, single spaces
  size_t i = 0;
  while (i <= 0xFFFF) {
    while (text[i] == ' ') i++;
    if (!text[i] || i > 0xFFFF) break;
    size_t end = i;
    while (text[end] && text[end] != ' ') end++;
    const size_t wordLen = end - i;
    if (wordLen <= maxChars) {
      if (open && (size_t)len + 1 + wordLen <= maxChars) {
        len = (uint8_t)(len + 1 + wordLen);          // the word joins the line
      } else {
        if (open) {
          if (n == maxLines) return n;
          out[n].start = start;
          out[n].len = len;
          n++;
        }
        open = true;                                  // the word starts a line
        start = (uint16_t)i;
        len = (uint8_t)wordLen;
      }
    } else {
      if (open) {                                     // a long word starts on a new line
        if (n == maxLines) return n;
        out[n].start = start;
        out[n].len = len;
        n++;
        open = false;
      }
      size_t pos = i;
      while ((size_t)(end - pos) > maxChars) {        // whole pieces
        if (n == maxLines || pos > 0xFFFF) return n;
        out[n].start = (uint16_t)pos;
        out[n].len = maxChars;
        n++;
        pos += maxChars;
      }
      if (pos > 0xFFFF) return n;
      open = true;                                    // the last piece stays open
      start = (uint16_t)pos;
      len = (uint8_t)(end - pos);
    }
    i = end;
  }
  if (open && n < maxLines) {
    out[n].start = start;
    out[n].len = len;
    n++;
  }
  return n;
}

// Copies the characters of `line` from `text` into `buf` and ends it with '\0'.
// A run of spaces in the text becomes one space. `buf` needs `line.len + 1` bytes
// (MSG_CHARS + 1 for a line made with MSG_CHARS).
inline void wrapCopy(const char* text, const WrapLine& line, char* buf) {
  const char* p = text + line.start;
  uint8_t k = 0;
  while (k < line.len && *p) {
    if (*p == ' ') {
      buf[k++] = ' ';
      while (*p == ' ') p++;
    } else {
      buf[k++] = *p++;
    }
  }
  buf[k] = '\0';
}

}  // namespace smalltv
