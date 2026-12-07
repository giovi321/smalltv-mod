// Wrapping of the text on the message screen: where a text breaks into lines of
// at most 20 characters (240 px / (6 px font * text size 2)). Pure logic.
// c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/message/test_wrap.cpp -o /tmp/smalltv-message-tests
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "MessageWrap.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

using smalltv::WrapLine;
using smalltv::wrapLines;
using smalltv::wrapCopy;

// The lines of `text` as strings, wrapped at `maxChars`, at most `maxLines`.
// A line is read the way gfxMessage reads it: through wrapCopy.
static std::vector<std::string> wrap(const char* text, unsigned maxChars = 20, unsigned maxLines = 6) {
  WrapLine out[64];
  std::vector<std::string> v;
  const unsigned n = wrapLines(text, (uint8_t)maxChars, out, (uint8_t)maxLines);
  for (unsigned i = 0; i < n; i++) {
    char buf[300];
    wrapCopy(text, out[i], buf);
    v.push_back(std::string(buf));
    CHECK(v.back().size() == out[i].len);                 // len is the length of the drawn line
  }
  return v;
}
static std::string firstOf(const std::vector<std::string>& v) { return v.empty() ? std::string() : v.front(); }
static std::string lastOf(const std::vector<std::string>& v) { return v.empty() ? std::string() : v.back(); }
static std::string joined(const std::vector<std::string>& v) {
  std::string s;
  for (size_t i = 0; i < v.size(); i++) s += (i ? "|" : "") + v[i];
  return s;
}
// True when the lines are exactly `expected`, separated by '|'.
static bool is(const std::vector<std::string>& got, const char* expected) {
  if (joined(got) == expected) return true;
  std::printf("  got      [%s]\n  expected [%s]\n", joined(got).c_str(), expected);
  return false;
}
static std::string letters(unsigned n, char first = 'A') {
  std::string s;
  for (unsigned i = 0; i < n; i++) s += (char)(first + (char)(i % 26));
  return s;
}

static void testRealMessages() {
  CHECK(is(wrap("Waiting for free memory"), "Waiting for free|memory"));
  CHECK(is(wrap("not enough memory to run this theme"), "not enough memory to|run this theme"));
  CHECK(firstOf(wrap("not enough memory to run this theme")).size() == 20);   // exactly full
  CHECK(is(wrap("Could not read theme asset"), "Could not read theme|asset"));
  CHECK(is(wrap("layers[1].pause: unknown field"), "layers[1].pause:|unknown field"));
}

static void testFit() {
  CHECK(is(wrap("aaaaaaaaa bbbbbbbbbb"), "aaaaaaaaa bbbbbbbbbb"));       // 9 + 1 + 10 = 20
  CHECK(is(wrap("aaaaaaaaa bbbbbbbbbbb"), "aaaaaaaaa|bbbbbbbbbbb"));      // 21
  CHECK(is(wrap(letters(20).c_str()), letters(20).c_str()));              // one word of 20
  CHECK(is(wrap("a b c"), "a b c"));
  CHECK(is(wrap("word", 4), "word"));
  CHECK(is(wrap("word w", 4), "word|w"));
  CHECK(is(wrap("ab cd", 5), "ab cd"));
  CHECK(is(wrap("ab cd", 4), "ab|cd"));
}

static void testLongWords() {
  CHECK(is(wrap("ABCDEFGHIJKLMNOPQRSTU"), "ABCDEFGHIJKLMNOPQRST|U"));
  const std::string w40 = letters(40), w41 = letters(41);
  CHECK(is(wrap(w40.c_str()), (w40.substr(0, 20) + "|" + w40.substr(20)).c_str()));
  CHECK(is(wrap(w41.c_str()), (w41.substr(0, 20) + "|" + w41.substr(20, 20) + "|" + w41.substr(40)).c_str()));
  // The last piece is short; the next word may follow it on the same line.
  CHECK(is(wrap("ab ABCDEFGHIJKLMNOPQRSTU x"), "ab|ABCDEFGHIJKLMNOPQRST|U x"));
  // A long word starts on a new line, also when the line before has room.
  CHECK(is(wrap("a ABCDEFGHIJKLMNOPQRSTUVWXYZ"), "a|ABCDEFGHIJKLMNOPQRST|UVWXYZ"));
  // A long word at the start of the text does not leave an empty line before it.
  CHECK(is(wrap("ABCDEFGHIJKLMNOPQRSTU x"), "ABCDEFGHIJKLMNOPQRST|U x"));
  // The piece after a cut takes a following word only if it fits.
  CHECK(is(wrap("ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklm"), "ABCDEFGHIJKLMNOPQRST|UVWXYZ abcdefghijklm"));   // 6+1+13 = 20
  CHECK(is(wrap("ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmn"), "ABCDEFGHIJKLMNOPQRST|UVWXYZ|abcdefghijklmn"));  // 21
  // Two long words in a row.
  CHECK(is(wrap("ABCDEFGHIJKLMNOPQRSTU ABCDEFGHIJKLMNOPQRSTU"),
           "ABCDEFGHIJKLMNOPQRST|U|ABCDEFGHIJKLMNOPQRST|U"));
}

static void testSpaces() {
  CHECK(is(wrap("  a   b  "), "a b"));                       // leading, inner and trailing runs
  CHECK(is(wrap("a    b", 3), "a b"));                       // a run counts as one space
  CHECK(is(wrap("a    b", 2), "a|b"));
  CHECK(is(wrap("aaaa    bbbb", 9), "aaaa bbbb"));
  CHECK(is(wrap("aaaa    bbbb", 8), "aaaa|bbbb"));
  // Spaces at a line break are dropped: no line starts or ends with one.
  CHECK(is(wrap("aaaaaaaaaaaaaaaaaaaa   b"), "aaaaaaaaaaaaaaaaaaaa|b"));
  CHECK(is(wrap("aaaaaaaaaaaaaaaaaaa   b"), "aaaaaaaaaaaaaaaaaaa|b"));
  CHECK(is(wrap("aaaaaaaaaaaaaaaaaaa b   "), "aaaaaaaaaaaaaaaaaaa|b"));
  // Many spaces in a row do not make an empty line.
  CHECK(is(wrap("a                                          b"), "a b"));
  CHECK(is(wrap("          a"), "a"));
  CHECK(is(wrap("a          "), "a"));
}

static void testEmpty() {
  WrapLine out[6];
  CHECK(wrapLines("", 20, out, 6) == 0);
  CHECK(wrapLines(nullptr, 20, out, 6) == 0);
  CHECK(wrapLines("   ", 20, out, 6) == 0);
  CHECK(wrap("").empty());
  CHECK(wrap(nullptr).empty());
  CHECK(wrap("   ").empty());
}

static void testShortCallers() {
  CHECK(is(wrap("Set home location"), "Set home location"));
  CHECK(is(wrap("198.51.100.7"), "198.51.100.7"));
  CHECK(is(wrap("198.51.100.123:8080"), "198.51.100.123:8080"));
  CHECK(is(wrap("203.0.113.254  "), "203.0.113.254"));
  CHECK(firstOf(wrap("Set home location")) == "Set home location");
}

static void testCap() {
  // Ten words of 19 letters: one word a line; six lines, the first six words.
  std::string text;
  for (int i = 0; i < 10; i++) text += (i ? " " : "") + std::string(19, (char)('a' + i));
  WrapLine out[8];
  for (int i = 0; i < 8; i++) { out[i].start = 0xABCD; out[i].len = 0xEE; }
  const unsigned n = wrapLines(text.c_str(), 20, out, 6);
  CHECK(n == 6);
  for (unsigned i = 0; i < 6 && i < n; i++) {
    CHECK(out[i].len == 19);
    CHECK(out[i].start < text.size() && text.compare(out[i].start, out[i].len, std::string(19, (char)('a' + i))) == 0);
  }
  CHECK(out[6].start == 0xABCD && out[6].len == 0xEE);                   // canary: nothing past maxLines
  CHECK(out[7].start == 0xABCD && out[7].len == 0xEE);

  // maxLines 1: one line, nothing after it.
  for (int i = 0; i < 8; i++) { out[i].start = 0xABCD; out[i].len = 0xEE; }
  CHECK(wrapLines(text.c_str(), 20, out, 1) == 1);
  CHECK(out[0].start == 0 && out[0].len == 19);
  CHECK(out[1].start == 0xABCD && out[1].len == 0xEE);
  // The start of a line is its first character in the original text.
  CHECK(wrapLines("  ab cd", 2, out, 2) == 2);
  CHECK(out[0].start == 2 && out[0].len == 2);
  CHECK(out[1].start == 5 && out[1].len == 2);

  // maxLines 0: no line, the array is untouched.
  for (int i = 0; i < 8; i++) { out[i].start = 0xABCD; out[i].len = 0xEE; }
  CHECK(wrapLines(text.c_str(), 20, out, 0) == 0);
  for (int i = 0; i < 8; i++) CHECK(out[i].start == 0xABCD && out[i].len == 0xEE);

  // Exactly six lines come back whole; exactly seven are cut to six, and nothing
  // is written past the sixth (the last line is the one written after the loop).
  const std::string six = text.substr(0, 6 * 20 - 1), seven = text.substr(0, 7 * 20 - 1);
  CHECK(wrap(six.c_str()).size() == 6);
  CHECK(lastOf(wrap(six.c_str())) == std::string(19, 'f'));
  for (int i = 0; i < 8; i++) { out[i].start = 0xABCD; out[i].len = 0xEE; }
  CHECK(wrapLines(seven.c_str(), 20, out, 6) == 6);
  CHECK(out[6].start == 0xABCD && out[6].len == 0xEE);
  CHECK(wrapLines(seven.c_str(), 20, out, 7) == 7);
  // A long word of 200 letters is cut to the cap too, and the cut pieces do not pass it.
  const std::string w200 = letters(200);
  for (int i = 0; i < 8; i++) { out[i].start = 0xABCD; out[i].len = 0xEE; }
  CHECK(wrapLines(w200.c_str(), 20, out, 6) == 6);
  CHECK(out[5].start == 100 && out[5].len == 20);
  CHECK(out[6].start == 0xABCD && out[6].len == 0xEE);
  for (int i = 0; i < 8; i++) { out[i].start = 0xABCD; out[i].len = 0xEE; }
  CHECK(wrapLines(("ab " + w200).c_str(), 20, out, 1) == 1);          // the long word does not get past the cap
  CHECK(out[1].start == 0xABCD && out[1].len == 0xEE);
  // Seven lines, then a long word: the long word is dropped, and nothing is written past six.
  for (int i = 0; i < 8; i++) { out[i].start = 0xABCD; out[i].len = 0xEE; }
  CHECK(wrapLines((seven + " " + w200).c_str(), 20, out, 6) == 6);
  CHECK(out[5].start == 100 && out[5].len == 19);
  CHECK(out[6].start == 0xABCD && out[6].len == 0xEE);
  // Exactly six lines fit; a seventh is dropped, without an ellipsis.
  CHECK(wrap(text.c_str()).size() == 6);
  CHECK(wrap(text.c_str(), 20, 7).size() == 7);
  CHECK(wrap(text.c_str(), 20, 10).size() == 10);
  CHECK(wrap(text.c_str(), 20, 11).size() == 10);
  CHECK(lastOf(wrap(text.c_str(), 20, 6)) == std::string(19, 'f'));
}

// A small linear-congruential generator, so the sweep has a fixed seed.
static uint32_t rngState = 12345u;
static unsigned rnd(unsigned n) {
  rngState = rngState * 1664525u + 1013904223u;
  return (rngState >> 16) % n;
}

static void testSweep() {
  int texts = 0, fitted = 0;
  for (int t = 0; t < 4000; t++) {
    const unsigned words = 1 + rnd(14);
    std::string text, flat;                       // flat: the non-space characters in order
    if (rnd(4) == 0) text += std::string(1 + rnd(3), ' ');
    for (unsigned w = 0; w < words; w++) {
      const unsigned len = 1 + rnd(25);
      std::string word;
      for (unsigned i = 0; i < len; i++) word += (char)('a' + rnd(26));
      text += word;
      flat += word;
      if (w + 1 < words) text += std::string(1 + rnd(3), ' ');
    }
    if (rnd(4) == 0) text += std::string(1 + rnd(3), ' ');

    const unsigned maxLines = 6;
    WrapLine out[8];
    const unsigned n = wrapLines(text.c_str(), 20, out, (uint8_t)maxLines);
    CHECK(n >= 1 && n <= maxLines);
    std::string all;                              // non-space characters of all lines
    bool lineOk = true;
    for (unsigned i = 0; i < n; i++) {
      char buf[64];
      wrapCopy(text.c_str(), out[i], buf);
      const std::string line(buf);
      if (line.size() < 1 || line.size() > 20) lineOk = false;
      if (line.size() != out[i].len) lineOk = false;
      if (!line.empty() && (line[0] == ' ' || line[line.size() - 1] == ' ')) lineOk = false;
      if (line.find("  ") != std::string::npos) lineOk = false;     // single spaces inside a line
      for (size_t k = 0; k < line.size(); k++) if (line[k] != ' ') all += line[k];
      if (text[out[i].start] == ' ') lineOk = false;                // a line starts at a character
      if (i > 0 && out[i].start <= out[i - 1].start) lineOk = false;   // in order
    }
    CHECK(lineOk);
    CHECK(flat.compare(0, all.size(), all) == 0);           // the first characters, in order
    // Only the cap drops text: when fewer lines than the cap came back, nothing is lost.
    if (n < maxLines) { CHECK(all == flat); fitted++; }
    // The same text with a bigger cap tells whether it fits in six lines.
    WrapLine big[64];
    const unsigned need = wrapLines(text.c_str(), 20, big, 64);
    if (need <= maxLines) { CHECK(n == need && all == flat); }
    else CHECK(n == maxLines);
    texts++;
  }
  CHECK(texts == 4000);
  CHECK(fitted > 500);                                       // the sweep covers texts that fit as well
  std::printf("sweep: %d texts, %d of them fit in fewer than 6 lines\n", texts, fitted);
}

static void testScreen() {
  const int charW = 6 * 2;                                    // built-in font, text size 2
  CHECK(smalltv::MSG_CHARS * charW <= 240);                   // a full line is at most the screen wide
  CHECK(smalltv::MSG_CHARS * charW == 240);
  CHECK(smalltv::MSG_Y == 130);
  CHECK(smalltv::MSG_PITCH >= 16);                            // the lines do not touch
  CHECK(smalltv::MSG_Y + (smalltv::MSG_LINES - 1) * smalltv::MSG_PITCH + 16 <= 240);   // the last line is on the screen
  CHECK(smalltv::MSG_Y + smalltv::MSG_LINES * smalltv::MSG_PITCH > 240 - smalltv::MSG_PITCH);   // and no line more would be
  // Every line of the real messages is at most 240 px wide.
  const char* texts[] = {"Waiting for free memory", "not enough memory to run this theme",
                         "Could not read theme asset", "layers[1].pause: unknown field",
                         "Theme ID mismatch"};
  for (size_t k = 0; k < sizeof(texts) / sizeof(texts[0]); k++) {
    const std::vector<std::string> v = wrap(texts[k], smalltv::MSG_CHARS, smalltv::MSG_LINES);
    for (size_t i = 0; i < v.size(); i++) CHECK((int)v[i].size() * charW <= 240);
  }
}

// The texts that reach the second line of the boot screen (gfxBoot): the version
// label, the progress texts of netBegin() and the update texts of main.cpp. Names
// and addresses here are made up. These checks pin the behaviour of the header for
// the boot texts; they also hold on the header as it was before gfxBoot used it.
static std::string withoutSpaces(const std::string& s) {
  std::string r;
  for (size_t i = 0; i < s.size(); i++) if (s[i] != ' ') r += s[i];
  return r;
}

static void testBootTexts() {
  // Short texts: one line, as they are (the boot screen looks as before).
  CHECK(is(wrap("WiFi: home-wifi-01"), "WiFi: home-wifi-01"));                    // 18
  CHECK(is(wrap("WiFi failed -> AP"), "WiFi failed -> AP"));
  CHECK(is(wrap("No WiFi saved"), "No WiFi saved"));
  CHECK(is(wrap("3.15.2+bw-abcdef1"), "3.15.2+bw-abcdef1"));
  CHECK(is(wrap("198.51.100.200"), "198.51.100.200"));
  CHECK(is(wrap("Scanning..."), "Scanning..."));
  CHECK(is(wrap("updating..."), "updating..."));
  CHECK(is(wrap("update failed"), "update failed"));
  // A 32-character Wi-Fi name with no space: "WiFi:" alone, then pieces of 20.
  CHECK(is(wrap("WiFi: home-wifi-01-made-up-name-longer"),
           "WiFi:|home-wifi-01-made-up|-name-longer"));                            // 38
  // A name with spaces wraps at them.
  CHECK(is(wrap("WiFi: Made Up Guest Network 5 GHz"), "WiFi: Made Up Guest|Network 5 GHz"));   // 33
  // The longest text the code can make: "WiFi: " + 41 characters (the buffer is 48 bytes).
  const std::string worst = std::string("WiFi: ") + "0123456789012345678901234567890123456789" + "A";
  CHECK(worst.size() == 47);
  CHECK(is(wrap(worst.c_str()), "WiFi:|01234567890123456789|01234567890123456789|A"));
  // A version label with a long fork suffix.
  CHECK(is(wrap("3.15.2-community-fork-build-7"), "3.15.2-community-for|k-build-7"));   // 29
  // The worst case as a property: at most MSG_LINES lines, every line fits, no character is lost.
  const std::vector<std::string> v = wrap(worst.c_str(), smalltv::MSG_CHARS, smalltv::MSG_LINES);
  CHECK(v.size() <= smalltv::MSG_LINES);
  std::string all;
  for (size_t i = 0; i < v.size(); i++) {
    CHECK(v[i].size() <= smalltv::MSG_CHARS);
    all += v[i];
  }
  CHECK(withoutSpaces(all) == withoutSpaces(worst));
  // The same for a name of every length the buffer can hold (0 to 41 characters, no space).
  for (unsigned len = 0; len <= 41; len++) {
    const std::string t = "WiFi: " + letters(len);
    const std::vector<std::string> w = wrap(t.c_str(), smalltv::MSG_CHARS, smalltv::MSG_LINES);
    CHECK(w.size() <= 4);                                     // the text takes at most 4 lines
    std::string joinedLines;
    for (size_t i = 0; i < w.size(); i++) joinedLines += w[i];
    CHECK(withoutSpaces(joinedLines) == withoutSpaces(t));
  }
}

static void printReal() {
  const char* texts[] = {"Waiting for free memory", "not enough memory to run this theme"};
  for (size_t k = 0; k < sizeof(texts) / sizeof(texts[0]); k++) {
    const std::vector<std::string> v = wrap(texts[k], smalltv::MSG_CHARS, smalltv::MSG_LINES);
    std::printf("message [%s] ->", texts[k]);
    for (size_t i = 0; i < v.size(); i++) std::printf(" [%s]", v[i].c_str());
    std::printf("\n");
  }
}

int main() {
  testRealMessages();
  testFit();
  testLongWords();
  testSpaces();
  testEmpty();
  testShortCallers();
  testCap();
  testSweep();
  testScreen();
  testBootTexts();
  printReal();
  if (failures) { std::printf("message wrap tests: %d failure(s)\n", failures); return 1; }
  std::printf("message wrap tests passed\n");
  return 0;
}
