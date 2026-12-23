// RouteTable.h: the web server's routes as one table in flash (#254).
//
// ESP8266WebServer::on() takes heap for every route, for as long as the
// server lives: the handler object (60 B, two std::function among them), a
// copy of the URI as a Uri object (16 B) and, for a URI over 11 characters,
// the String's text (32 B), each with the allocator's 4 B header rounded up
// to 8: 88 B a route, 128 B with a long URI. The 27 routes of WebPortal.cpp
// (14 with a long URI) came to 2,936 B of the standard ESP8266 image, held in
// about 70 small blocks.
//
// Here a route is a row of a constant table and the server gets one handler
// for all of them (WebPortal.cpp). The rules are those of the core's
// FunctionRequestHandler, on a table in place of a list of handlers:
//   - the first row whose method is `any` or the request's, and whose URI is
//     the request's, takes the request
//   - an upload goes to the upload function of the row that takes a POST of
//     that URI, if it has one
// Native code as well: tests/web/test_routes.cpp.
#pragma once
#include <stddef.h>
#include <string.h>
// The fallback is for the native test only. It must not be keyed to the
// macro memcpy_P being undefined: on the ESP8266 memcpy_P is a function
// (newlib's sys/string.h), so that test passed there and turned memcpy_P into
// memcpy for every file included after this one. In WebPortal.cpp that was
// JsonStream.h, whose writeFlash() then read the PSTR keys of /api/status
// with the ROM's memcpy: a byte read from flash, LoadStoreError, a reboot at
// the first status request.
#if defined(ARDUINO_ARCH_ESP8266) || defined(ARDUINO_ARCH_ESP32)
#include <pgmspace.h>
#else
#define memcpy_P memcpy
#endif
#if defined(ARDUINO_ARCH_ESP8266) && defined(memcpy_P)
#error "memcpy_P is a macro on the ESP8266: a fallback meant for native code redefined it"
#endif

namespace smalltv {

template <class Method>
struct Route {
  const char* uri;
  Method method;
  void (*fn)();
  void (*ufn)();   // receives the parts of an upload; null: the route takes none
};

// The row that takes `method` and `uri`, copied to `out`; false: none. The
// table may be in flash (PROGMEM): a row is read with memcpy_P.
template <class Method>
bool routeFind(const Route<Method>* table, size_t count, Method any, Method method, const char* uri, Route<Method>& out) {
  for (size_t i = 0; i < count; i++) {
    memcpy_P(&out, &table[i], sizeof out);
    if ((out.method == any || out.method == method) && !strcmp(out.uri, uri)) return true;
  }
  return false;
}

// The row whose upload function receives an upload to `uri`; false: none.
template <class Method>
bool routeFindUpload(const Route<Method>* table, size_t count, Method any, Method post, const char* uri, Route<Method>& out) {
  return routeFind(table, count, any, post, uri, out) && out.ufn;
}

}  // namespace smalltv
