// gfxMessage() and gfxBoot() in src/Gfx.cpp cannot run on this machine, so this
// reads their text: that both draw their text through gfxDrawWrapped(), which
// draws the lines of src/MessageWrap.h, and that neither hands the whole text to
// gfxDrawCentered any more (which cuts a text of more than 20 characters off at
// the edge). Only these three functions are read. Comments and all white space
// are removed first, so a reformat, a comment, or a Windows checkout (CRLF)
// changes nothing. It also reads src/MessageWrap.h (no heap, no Arduino), the
// screen and font sizes in src/config.h and src/Gfx.h, and the buffer in
// src/Net.cpp that holds "WiFi: <name>" (the longest boot text), which must
// wrap into at most MSG_LINES lines.
// c++ -std=c++11 -Wall -Wextra -Werror -g tests/message/test_wiring.cpp -o /tmp/smalltv-message-wiring
// Run it from the repository root; optional arguments name other copies of Gfx.cpp,
// MessageWrap.h and Net.cpp.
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
  const std::string netPath = argc > 3 ? argv[3] : "src/Net.cpp";
  const std::string src = squeezed(gfxPath);
  CHECK(!src.empty());
  const size_t npos = std::string::npos;

  // The helper: wraps the text and draws every line. Defined once, static, and before gfxBoot.
  const std::string helper = functionAround(src, "voidgfxDrawWrapped(");
  CHECK(!helper.empty());
  CHECK(count(src, "voidgfxDrawWrapped(") == 1);
  CHECK(count(src, "staticvoidgfxDrawWrapped(constchar*msg){") == 1);
  CHECK(src.find("staticvoidgfxDrawWrapped(") != npos);
  CHECK(src.find("staticvoidgfxDrawWrapped(") < src.find("voidgfxBoot("));
  CHECK(src.find("staticvoidgfxDrawWrapped(") < src.find("voidgfxMessage("));
  // The message is wrapped with the header's own limits ...
  CHECK(count(helper, "wrapLines(") == 1);
  CHECK(helper.find("wrapLines(msg,smalltv::MSG_CHARS,") != npos);
  CHECK(helper.find(",smalltv::MSG_LINES)") != npos);
  // ... each line is copied into a buffer of MSG_CHARS + 1 bytes ...
  CHECK(helper.find("charline[smalltv::MSG_CHARS+1];") != npos);
  // ... the line records have room for MSG_LINES lines, and every one of the n lines is drawn.
  CHECK(helper.find("smalltv::WrapLinelines[smalltv::MSG_LINES];") != npos);
  CHECK(helper.find("for(uint8_ti=0;i<n;i++){smalltv::wrapCopy(msg,lines[i],line);") != npos);
  CHECK(count(helper, "wrapCopy(msg,") == 1);
  // ... and drawn by gfxDrawCentered at MSG_Y + i * MSG_PITCH, size 2, gray, one call per line.
  CHECK(count(helper, "gfxDrawCentered(line,smalltv::MSG_Y+i*smalltv::MSG_PITCH,2,C_GRAY);") == 1);
  // One draw call in all. The message itself is never passed.
  CHECK(count(helper, "gfxDrawCentered(") == 1);
  CHECK(helper.find("gfxDrawCentered(msg") == npos);
  // The helper is called twice in all, once with each text, and from nowhere else.
  CHECK(count(src, "gfxDrawWrapped(") == 3);                 // the definition and the two calls
  CHECK(count(src, "gfxDrawWrapped(msg);") == 1);
  CHECK(count(src, "gfxDrawWrapped(line2);") == 1);

  // gfxMessage: nothing is drawn without a display; the screen is cleared before anything is drawn;
  // the title as before; the text through the helper.
  const std::string body = functionAround(src, "voidgfxMessage(");
  CHECK(!body.empty());
  CHECK(body.find("if(!gfx)return;") == 1);
  CHECK(body.find("fillScreen(C_BLACK)") != npos);
  CHECK(body.find("fillScreen(C_BLACK)") < body.find("gfxDrawCentered("));
  CHECK(count(body, "gfxDrawCentered(title,90,3,titleColor);") == 1);
  CHECK(count(body, "gfxDrawWrapped(msg);") == 1);
  CHECK(count(body, "gfxDrawWrapped(") == 1);
  CHECK(count(body, "gfxDrawCentered(") == 1);               // the title only
  CHECK(body.find("gfxDrawCentered(msg") == npos);
  CHECK(body.find("gfxDrawCentered(title") < body.find("gfxDrawWrapped("));

  // gfxBoot: the same shape. Title at y 95, size 3, white; the second line through the helper.
  const std::string boot = functionAround(src, "voidgfxBoot(");
  CHECK(!boot.empty());
  CHECK(boot.find("if(!gfx)return;") == 1);
  CHECK(boot.find("fillScreen(C_BLACK)") != npos);
  CHECK(boot.find("fillScreen(C_BLACK)") < boot.find("gfxDrawCentered("));
  CHECK(count(boot, "gfxDrawCentered(line1,95,3,C_WHITE);") == 1);
  CHECK(count(boot, "gfxDrawWrapped(line2);") == 1);
  CHECK(count(boot, "gfxDrawWrapped(") == 1);
  CHECK(count(boot, "gfxDrawCentered(") == 1);               // the title only
  CHECK(boot.find("gfxDrawCentered(line2") == npos);
  CHECK(boot.find("gfxDrawCentered(line1") < boot.find("gfxDrawWrapped("));
  CHECK(boot.find("fillScreen(C_BLACK)") < boot.find("gfxDrawWrapped("));

  // The buffer for "WiFi: <name>" in Net.cpp: the worst text is "WiFi:" on a line of its own, then
  // one word of N - 1 - 6 characters, which needs (MSG_LINES - 1) lines of MSG_CHARS at most.
  // Missing anchors fail the test; it must never pass without having found the buffer.
  const std::string net = plain(netPath);
  const size_t fmt = net.find("\"WiFi: %s\"");
  CHECK(fmt != npos);
  const size_t bufAt = fmt == npos ? npos : net.rfind("char msg[", fmt);
  CHECK(bufAt != npos);
  if (fmt != npos && bufAt != npos) {
    CHECK(fmt - bufAt < 200);                                // the buffer and its snprintf are close
    const int bufN = std::atoi(net.c_str() + bufAt + 9);
    CHECK(bufN > 7);
    const std::string netSq = squeezed(netPath);
    CHECK(netSq.find("snprintf(msg,sizeof(msg),\"WiFi:%s\"") != npos);
    const int lines = constValue(squeezed(hdrPath), "MSG_LINES");
    const int chars = constValue(squeezed(hdrPath), "MSG_CHARS");
    CHECK(lines > 1 && chars > 0);
    CHECK(bufN - 1 - 6 <= (lines - 1) * chars);
  }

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
