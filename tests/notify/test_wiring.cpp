// WebPortal.cpp cannot run on a PC, so this reads its text (and NotifyMode's):
// a notification that could not get its heap block answers 503 with the reason,
// a full queue still answers 429, and NotifyMode takes its items from the heap
// only after the request has been checked and gives them back where a run ends.
// The behaviour itself is tests/notify/test_notify_heap.cpp; this is what that
// test cannot reach. Comments and white space are removed first.
// c++ -std=c++11 -Wall -Wextra -Werror -g tests/notify/test_wiring.cpp -o /tmp/smalltv-notify-wiring
#include <cstdio>
#include <fstream>
#include <iterator>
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
  // ---- the header: the items are not members any more ----------------------
  const std::string hdr = squeezed("src/features/notify/NotifyMode.h");
  CHECK(!hdr.empty());
  CHECK(hdr.find("NotifyItemcur_;") == std::string::npos);            // not an object ...
  CHECK(hdr.find("NotifyItemqueue_[") == std::string::npos);          // ... nor an array in the mode
  CHECK(hdr.find("NotifyItem*items_") != std::string::npos);          // one pointer to the block
  // The result list, in the order tests/notify/test_notify_heap.cpp counts.
  CHECK(hdr.find("NOTIFY_ACCEPTED,NOTIFY_REJECTED,NOTIFY_QUEUE_FULL,NOTIFY_NO_MEMORY,};") != std::string::npos
        || hdr.find("NOTIFY_ACCEPTED,NOTIFY_REJECTED,NOTIFY_QUEUE_FULL,NOTIFY_NO_MEMORY};") != std::string::npos);

  // ---- the source: one allocation, after validation, freed in retire -------
  const std::string src = squeezed("src/features/notify/NotifyMode.cpp");
  CHECK(!src.empty());
  const std::string request = body(src, "NotifyResultNotifyMode::request(constNotifyRequest&r)");
  const std::string retire  = body(src, "voidNotifyMode::retire()");
  CHECK(!request.empty() && !retire.empty());
  CHECK(count(src, "newNotifyItem[") + count(src, "new(std::nothrow)NotifyItem[") == 1);   // one site
  CHECK(count(src, "new(std::nothrow)NotifyItem[NOTIFY_QUEUE_DEPTH+1]") == 1);              // the whole run in one block
  CHECK(count(src, "new(std::nothrow)") == 1);                                              // and it cannot panic
  CHECK(count(src, "delete[]items_") == 1);                                                 // one release ...
  CHECK(retire.find("delete[]items_") != std::string::npos);                                // ... where a run ends
  CHECK(retire.find("items_=nullptr") != std::string::npos);
  const size_t take = request.find("new(std::nothrow)NotifyItem[");
  CHECK(take != std::string::npos);
  // Every refusal of the request itself comes before the allocation.
  CHECK(request.rfind("returnNOTIFY_REJECTED") != std::string::npos);
  CHECK(take != std::string::npos && request.rfind("returnNOTIFY_REJECTED") < take);
  // The expired run is retired before the new block is taken (one block, not two).
  CHECK(request.find("if(!owns())retire();") != std::string::npos);
  CHECK(request.find("if(!owns())retire();") < take);
  // A failed allocation answers on its own and arms nothing: nothing between the
  // allocation and its answer starts an item.
  CHECK(request.find("returnNOTIFY_NO_MEMORY;") != std::string::npos);
  CHECK(request.find("startItem(", take) == std::string::npos
        || request.find("returnNOTIFY_NO_MEMORY;") < request.find("startItem(", take));

  // ---- the web handler ------------------------------------------------------
  const std::string web = squeezed("src/WebPortal.cpp");
  const std::string handler = body(web, "staticvoidhandleNotify()");
  CHECK(!handler.empty());
  const size_t full = handler.find("caseNOTIFY_QUEUE_FULL:");
  const size_t nomem = handler.find("caseNOTIFY_NO_MEMORY:");
  CHECK(full != std::string::npos && nomem != std::string::npos);
  CHECK(handler.find("server.send(429,", full) < nomem);                     // a full queue is still 429
  // No memory is 503, and its reply text is in flash (send_P with PSTR): a string
  // literal in DRAM would take back 42 of the bytes this change frees on the ESP8266.
  CHECK(handler.find("server.send_P(503,", nomem) != std::string::npos);
  CHECK(handler.find("server.send_P(503,", nomem) < handler.find("caseNOTIFY_ACCEPTED:"));
  CHECK(handler.find("PSTR(", nomem) != std::string::npos);
  CHECK(handler.find("PSTR(", nomem) < handler.find("caseNOTIFY_ACCEPTED:"));
  {
    // The reason, as the client reads it (white space matters here, so the raw text).
    std::ifstream f("src/WebPortal.cpp");
    std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(all.find("\"{\\\"ok\\\":false,\\\"error\\\":\\\"notify: no memory\\\"}\"") != std::string::npos);
  }

  if (failures) { std::printf("%d failed\n", failures); return 1; }
  std::printf("notify wiring ok\n");
  return 0;
}
