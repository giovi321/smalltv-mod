// Shared by tests/theme/test_data_client.cpp: the real
// src/features/theme/ThemeDataClient.cpp is compiled against the ESP8266 core
// model in tests/theme/netshim, and driven through startThemeDataFetch().
// No device and no network: the "server" is the scripted g_server.
#pragma once
#include "ThemeDataClient.h"
#include <cstdio>
#include <string>

uint32_t g_now = 1000;
Server g_server;
EspClass ESP;
WiFiClass WiFi;
MDNSClass MDNS;
UpdateClass Update;
bool HTTPClient::storeCopy = true;     // the ESP8266 core copies the client in begin()

static int g_checks = 0, g_failed = 0;
#define CHECK(cond, ...) do { ++g_checks; if (!(cond)) { ++g_failed; \
    std::printf("FAIL %s:%d: %s\n     ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// One data source with one field "t" read from the key "t".
static smalltv::ThemeDataSource oneSource(const std::string& url) {
  smalltv::ThemeDataSource s;
  s.id = "w"; s.url = url;
  smalltv::ThemeDataField f; f.id = "t"; f.path = "t";
  s.fields.push_back(f);
  return s;
}
// `{"pad":"xxx...","t":21.5}`: about `size` bytes, the wanted value last, so
// the parse needs the whole reply.
static std::string reply(size_t size) {
  std::string head = "{\"pad\":\"", tail = "\",\"t\":21.5}";
  size_t fill = size > head.size() + tail.size() ? size - head.size() - tail.size() : 0;
  return head + std::string(fill, 'x') + tail;
}
static std::string headers(size_t length, bool withLength = true) {
  std::string h = "HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n";
  if (withLength) h += "Content-Length: " + std::to_string(length) + "\r\n";
  return h + "\r\n";
}

struct Result {
  bool ok = false;
  uint32_t elapsed = 0;
  std::string value;
  unsigned refusedTotal = 0;
  int last = 0;                       // FetchStats::last: 0 none, 1 ok, 2 refused, 3 failed
};
// Runs one fetch of `url` with the current g_server script, ESP.freeHeap and ESP.maxBlock.
static Result runFetch(const std::string& url) {
  auto request = std::make_shared<smalltv::DataFetch>(oneSource(url), 0);
  Result r;
  const uint32_t before = g_now;
  const unsigned refusedBefore = themeFetchStats().refused;
  const bool started = startThemeDataFetch(request);
  r.elapsed = g_now - before;
  r.ok = started && request->finished() && request->success;
  for (const auto& v : request->values) if (v.key == "w.t") r.value = v.value;
  r.refusedTotal = themeFetchStats().refused - refusedBefore;
  r.last = themeFetchStats().last;
  return r;
}
inline const char* lastName(int last) { return last == 1 ? "Ok" : last == 2 ? "Refused" : last == 3 ? "Failed" : "none"; }
