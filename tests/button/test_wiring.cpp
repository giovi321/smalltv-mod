// main.cpp cannot run on a PC, so this reads its text: the touch pad is read
// only by the button task, never by the loop's buttonService() (a loop pass
// that waits seconds on the network must not decide whether a tap counted,
// #167), and src/config.h's constants are the ones tests/button/
// test_debounce.cpp uses. Comments and white space are removed first.
// c++ -std=c++11 -Wall -Wextra -Werror -g tests/button/test_wiring.cpp -o /tmp/smalltv-button-wiring
#include <cstdio>
#include <fstream>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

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
static int count(const std::string& hay, const std::string& needle) {
  int n = 0;
  for (size_t p = hay.find(needle); p != std::string::npos; p = hay.find(needle, p + needle.size())) ++n;
  return n;
}
// The body of the function whose definition starts with `head`.
static std::string body(const std::string& src, const std::string& head) {
  const size_t at = src.find(head);
  if (at == std::string::npos) return "";
  const size_t open = src.find('{', at);
  int depth = 0;
  for (size_t i = open; i < src.size(); ++i) {
    if (src[i] == '{') ++depth;
    else if (src[i] == '}' && --depth == 0) return src.substr(open, i - open + 1);
  }
  return "";
}

int main() {
  const std::string src = squeezed("src/main.cpp");
  CHECK(!src.empty());
  const std::string task = body(src, "staticvoidbuttonTask(void*)");
  const std::string service = body(src, "staticvoidbuttonService()");
  CHECK(!task.empty() && !service.empty());
  CHECK(count(src, "touchRead(") == 1);                       // the only one ...
  CHECK(count(task, "db.sample(touchRead(BTN_PIN),") == 1);   // ... in the task, one a sample
  CHECK(task.find("db.sample(") != std::string::npos);
  CHECK(task.find("vTaskDelayUntil(") != std::string::npos);  // on its own clock
  CHECK(service.find("touchRead") == std::string::npos);
  CHECK(service.find("delay(") == std::string::npos);
  CHECK(service.find("xTaskCreatePinnedToCore(buttonTask") != std::string::npos);
  CHECK(service.find("xQueueReceive(g_btnQueue,&press,0)") != std::string::npos);   // never waits

  // The values test_debounce.cpp is written for.
  const std::string cfg = squeezed("src/config.h");
  CHECK(cfg.find("#defineBTN_CONFIRM3") != std::string::npos);
  CHECK(cfg.find("#defineBTN_LONG_MS1000") != std::string::npos);
  CHECK(cfg.find("#defineBTN_SAMPLE_MS30") != std::string::npos);
  // The sensitivity: the ESP32 boards (the ones with a button) take it from
  // BTN_TOUCH_RATIO in their board header.
  CHECK(cfg.find("#ifdefBTN_TOUCH_RATIO#defineDEFAULT_BTN_SENSBTN_TOUCH_RATIO") != std::string::npos);
  CHECK(squeezed("src/board_esp32.h").find("#defineBTN_TOUCH_RATIO85") != std::string::npos);
  CHECK(squeezed("src/board_esp32_pro.h").find("#defineBTN_TOUCH_RATIO85") != std::string::npos);

  std::printf("button wiring: %s\n", failures ? "FAILED" : "all as wanted");
  return failures ? 1 : 0;
}
