// The web server's route table (#254, src/RouteTable.h): which row takes a
// request and which one an upload, by the rules of the core's
// FunctionRequestHandler, and checks on WebPortal.cpp that the ESP8266 image
// registers one handler for the table and no route of its own with on().
//
// Build: see run.sh.
#include "RouteTable.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0, checks = 0;
#define CHECK(cond) do { ++checks; if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

enum Method { ANY, GET, HEAD, POST, DELETE_ };

static int g_called = 0;
static void f1() { g_called = 1; }
static void f2() { g_called = 2; }
static void f3() { g_called = 3; }
static void f4() { g_called = 4; }
static void f5() { g_called = 5; }
static void f6() { g_called = 6; }
static void up3() { g_called = 30; }
static void up6() { g_called = 60; }

static const smalltv::Route<Method> kTable[] = {
  {"/", GET, f1, nullptr},
  {"/api/config", GET, f2, nullptr},
  {"/api/config", POST, f3, up3},
  {"/api/config", POST, f4, nullptr},     // never reached: the row above takes it
  {"/gen_204", ANY, f5, nullptr},
  {"/update", POST, f6, up6},
};
static const size_t kCount = sizeof kTable / sizeof kTable[0];

static int call(Method m, const char* uri) {
  smalltv::Route<Method> r;
  g_called = 0;
  if (smalltv::routeFind(kTable, kCount, ANY, m, uri, r)) r.fn();
  return g_called;
}
static int upload(const char* uri) {
  smalltv::Route<Method> r;
  g_called = 0;
  if (smalltv::routeFindUpload(kTable, kCount, ANY, POST, uri, r)) r.ufn();
  return g_called;
}

static std::string slurp(const char* path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream s; s << f.rdbuf();
  return s.str();
}
static size_t count(const std::string& text, const char* what) {
  size_t n = 0;
  for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) n++;
  return n;
}

int main() {
  // ---- A: the row that takes a request ----------------------------------------
  CHECK(call(GET, "/") == 1);
  CHECK(call(GET, "/api/config") == 2);
  CHECK(call(POST, "/api/config") == 3);       // the first row that fits, not the second
  CHECK(call(DELETE_, "/api/config") == 0);    // no row for the method: the server's 404
  CHECK(call(POST, "/") == 0);
  CHECK(call(GET, "/update") == 0);
  // A row for any method.
  CHECK(call(GET, "/gen_204") == 5 && call(POST, "/gen_204") == 5 && call(HEAD, "/gen_204") == 5);
  // The whole URI, as written.
  CHECK(call(GET, "/api/config/") == 0);
  CHECK(call(GET, "/api/conf") == 0);
  CHECK(call(GET, "/API/CONFIG") == 0);
  CHECK(call(GET, "") == 0);
  // An empty table.
  { smalltv::Route<Method> r; CHECK(!smalltv::routeFind<Method>(kTable, 0, ANY, GET, "/", r)); }

  // ---- B: the row that receives an upload ---------------------------------------
  CHECK(upload("/api/config") == 30);
  CHECK(upload("/update") == 60);
  CHECK(upload("/") == 0);              // a GET route
  CHECK(upload("/gen_204") == 0);       // takes a POST, has no upload function
  CHECK(upload("/nothing") == 0);

  // ---- C: WebPortal.cpp ---------------------------------------------------------
  const std::string portal = slurp("src/WebPortal.cpp");
  CHECK(count(portal, "static const smalltv::Route<HTTPMethod> kRoutes[] PROGMEM = {") == 1);
  CHECK(count(portal, "server.addHandler(new RouteTableHandler());") == 1);
  // The only on() left is the ESP32's, which registers the rows of the table.
  CHECK(count(portal, "server.on(") == 2 && count(portal, "server.on(kRoutes[i].uri, kRoutes[i].method, kRoutes[i].fn") == 2);
  // The handler answers from the table in all four calls of the server.
  const size_t cls = portal.find("class RouteTableHandler"), end = portal.find("};", cls);
  CHECK(cls != std::string::npos && end != std::string::npos);
  const std::string handler = portal.substr(cls, end - cls);
  CHECK(count(handler, "smalltv::routeFind(kRoutes, kRouteCount, HTTP_ANY, method, uri.c_str(), r)") == 2);
  CHECK(count(handler, "smalltv::routeFindUpload(kRoutes, kRouteCount, HTTP_ANY, HTTP_POST, uri.c_str(), r)") == 2);
  // The routes of the page, the settings and the two uploads are rows.
  for (const char* row : {"{\"/\", HTTP_GET, handleRoot, nullptr}", "{\"/api/config\", HTTP_POST, handlePostConfig, nullptr}",
                          "{\"/api/status\", HTTP_GET, handleStatus, nullptr}",
                          "{\"/update\", HTTP_POST, handleUpdateDone, handleUpdateUpload}",
                          "{\"/api/rain/map\", HTTP_POST, rainMapWebPost, handleRainMapUpload}",
                          "{\"/generate_204\", HTTP_ANY, handleNotFound, nullptr}"})
    CHECK(count(portal, row) == 1);

  // ---- D: the native fallbacks of the _P functions ------------------------------
  // On the ESP8266 memcpy_P is a function, not a macro, so a fallback under
  // `#ifndef memcpy_P` fires there and makes every later memcpy_P the ROM's
  // memcpy: the status reply's writeFlash() then read its PSTR keys with it
  // and the device rebooted at the first GET /api/status (#267). The headers
  // WebPortal.cpp includes key the fallback to the platform, and stop the
  // ESP8266 build when the macro exists.
  for (const char* path : {"src/RouteTable.h", "src/JsonStream.h"}) {
    const std::string text = slurp(path);
    CHECK(!text.empty());
    CHECK(count(text, "#ifndef memcpy_P") == 0);
    CHECK(count(text, "#if defined(ARDUINO_ARCH_ESP8266) && defined(memcpy_P)") == 1);
  }
  {
    // RouteTable.h comes before JsonStream.h in WebPortal.cpp: its fallback is
    // in the #else of the platform test.
    const std::string rt = slurp("src/RouteTable.h");
    const size_t plat = rt.find("#if defined(ARDUINO_ARCH_ESP8266) || defined(ARDUINO_ARCH_ESP32)");
    const size_t els = rt.find("#else", plat), def = rt.find("#define memcpy_P memcpy", plat);
    CHECK(plat != std::string::npos && els != std::string::npos && def != std::string::npos && els < def);
  }

  std::printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
