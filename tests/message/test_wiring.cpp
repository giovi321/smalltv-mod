// gfxMessage() in src/Gfx.cpp cannot run on this machine, so this reads its text:
// that it draws the lines of src/MessageWrap.h and no longer hands the whole
// message to gfxDrawCentered (which cuts a text of more than 20 characters off at
// the edge). Only that one function is read. Comments and all white space are
// removed first, so a reformat, a comment, or a Windows checkout (CRLF) changes
// nothing. It also reads src/MessageWrap.h (no heap, no Arduino) and the
// screen and font sizes in src/config.h and src/Gfx.h.
// c++ -std=c++11 -Wall -Wextra -Werror -g tests/message/test_wiring.cpp -o /tmp/smalltv-message-wiring
// Run it from the repository root; optional arguments name other copies of Gfx.cpp and MessageWrap.h.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// The source without `//` comments and without any white space.
static std::string squeezed(const std::string& path) {
  std::ifstream f(path.c_str());
  std::string line, out;
  while (std::getline(f, line)) {
    const size_t comment = line.find("//");
    if (comment != std::string::npos) line.erase(comment);
    for (size_t i = 0; i < line.size(); ++i)
      if (line[i] != ' ' && line[i] != '\t' && line[i] != '\r') out += line[i];
  }
  return out;
}
// The source with `//` comments removed and white space kept (for `#include <x>` and `new `).
static std::string plain(const std::string& path) {
  std::ifstream f(path.c_str());
  std::string line, out;
  while (std::getline(f, line)) {
    const size_t comment = line.find("//");
    if (comment != std::string::npos) line.erase(comment);
    out += line + "\n";
  }
  return out;
}
static int count(const std::string& hay, const std::string& needle) {
  int n = 0;
  for (size_t p = hay.find(needle); p != std::string::npos; p = hay.find(needle, p + needle.size())) ++n;
  return n;
}
// The braces of the function that holds `anchor`: from its `{` to the matching `}`.
static std::string functionAround(const std::string& src, const std::string& anchor) {
  const size_t at = src.find(anchor);
  if (at == std::string::npos) return "";
  const size_t open = src.find('{', at);
  if (open == std::string::npos) return "";
  int depth = 0;
  for (size_t i = open; i < src.size(); ++i) {
    if (src[i] == '{') ++depth;
    else if (src[i] == '}' && --depth == 0) return src.substr(open, i - open + 1);
  }
  return "";
}
// The number after `#define NAME` in the squeezed text of a file, or -1.
static int defineValue(const std::string& squeezedSrc, const std::string& name) {
  const std::string key = "#define" + name;
  const size_t at = squeezedSrc.find(key);
  if (at == std::string::npos) return -1;
  return std::atoi(squeezedSrc.c_str() + at + key.size());
}
// The number after `NAME=` in the squeezed text of a header, or -1.
static int constValue(const std::string& squeezedSrc, const std::string& name) {
  const std::string key = name + "=";
  const size_t at = squeezedSrc.find(key);
  if (at == std::string::npos) return -1;
  return std::atoi(squeezedSrc.c_str() + at + key.size());
}

int main(int argc, char** argv) {
  const std::string gfxPath = argc > 1 ? argv[1] : "src/Gfx.cpp";
  const std::string hdrPath = argc > 2 ? argv[2] : "src/MessageWrap.h";
  const std::string src = squeezed(gfxPath);
  CHECK(!src.empty());

  const std::string body = functionAround(src, "voidgfxMessage(");
  CHECK(!body.empty());

  // The title is drawn as before.
  CHECK(count(body, "gfxDrawCentered(title,90,3,titleColor);") == 1);
  // The message is wrapped with the header's own limits ...
  CHECK(count(body, "wrapLines(") == 1);
  CHECK(body.find("wrapLines(msg,smalltv::MSG_CHARS,") != std::string::npos);
  CHECK(body.find(",smalltv::MSG_LINES)") != std::string::npos);
  // ... each line is copied into a buffer of MSG_CHARS + 1 bytes ...
  CHECK(body.find("charline[smalltv::MSG_CHARS+1];") != std::string::npos);
  // ... the line records have room for MSG_LINES lines, and every one of the n lines is drawn.
  CHECK(body.find("smalltv::WrapLinelines[smalltv::MSG_LINES];") != std::string::npos);
  CHECK(body.find("for(uint8_ti=0;i<n;i++){smalltv::wrapCopy(msg,lines[i],line);") != std::string::npos);
  CHECK(count(body, "wrapCopy(msg,") == 1);
  // ... and drawn by gfxDrawCentered at MSG_Y + i * MSG_PITCH, size 2, gray, one call per line.
  CHECK(count(body, "gfxDrawCentered(line,smalltv::MSG_Y+i*smalltv::MSG_PITCH,2,C_GRAY);") == 1);
  // Two draw calls in all: the title and the line. The message itself is never passed.
  CHECK(count(body, "gfxDrawCentered(") == 2);
  CHECK(body.find("gfxDrawCentered(msg") == std::string::npos);
  // The screen is cleared before anything is drawn, and nothing is drawn without a display.
  CHECK(body.find("if(!gfx)return;") == 1);
  CHECK(body.find("fillScreen(C_BLACK)") != std::string::npos);
  CHECK(body.find("fillScreen(C_BLACK)") < body.find("gfxDrawCentered("));
  // The header is included in Gfx.cpp.
  CHECK(src.find("#include\"MessageWrap.h\"") != std::string::npos);

  // The header does not use the heap or Arduino: the messages are drawn when memory is short.
  const std::string hdr = plain(hdrPath);
  CHECK(!hdr.empty());
  CHECK(hdr.find("String") == std::string::npos);
  CHECK(hdr.find("std::") == std::string::npos);
  CHECK(hdr.find("new ") == std::string::npos);
  CHECK(hdr.find("malloc") == std::string::npos);
  CHECK(hdr.find("calloc") == std::string::npos);
  CHECK(hdr.find("realloc") == std::string::npos);
  CHECK(count(hdr, "#include") == 2);
  CHECK(hdr.find("#include <stdint.h>") != std::string::npos);
  CHECK(hdr.find("#include <stddef.h>") != std::string::npos);

  // MSG_CHARS is the number of characters of text size 2 that fill the screen; if the
  // screen or the font changes, this test breaks and the number is looked at again.
  const int chars = constValue(squeezed(hdrPath), "MSG_CHARS");
  const int width = defineValue(squeezed("src/config.h"), "TFT_WIDTH");
  const int fontW = defineValue(squeezed("src/Gfx.h"), "GFX_FONT_W");
  CHECK(chars > 0 && width > 0 && fontW > 0);
  CHECK(chars == width / (fontW * 2));

  if (failures) { std::printf("%d message wiring checks failed\n", failures); return 1; }
  std::printf("message wiring tests passed\n");
  return 0;
}
