// RainMapWeb.h - the /api/rain/map routes: install, read and remove the map
// file under the radars (RainMap.h).
//
// WebPortal registers the routes and lends its login and reply helpers, so
// the host test (tests/rain/test_map_web.cpp) drives these same handlers.
// WebPortal also keeps the raw-body check (#176): a POST whose body is not a
// multipart form never reaches rainMapWebUpload(), and its final handler
// answers "No map file in the request".
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "Settings.h"

// HTTPUpload, as far as the map upload reads it.
struct RainMapUploadPart {
  enum Status : uint8_t { START, WRITE, END, ABORTED };
  Status         status;
  const uint8_t* buf;     // WRITE: the bytes of this piece
  size_t         size;    // WRITE: how many
  size_t         total;   // END: the size of the whole file
  size_t         declared = 0;   // START: the request's Content-Length (0: unknown)
};

struct RainMapWebHooks {
  // At the start of an upload: the request guard and the login, without an
  // answer (the upload callback cannot answer). Checked once and kept for
  // the request in an UploadLatch, as for the firmware upload.
  bool (*uploadAllowed)();
  // A final handler: the guard and the login; false when it has answered.
  bool (*requireAuth)();
  void (*sendJson)(JsonDocument& doc, int code);
  // A gzipped body from flash, with Content-Encoding: gzip.
  void (*sendGzip)(const char* type, const uint8_t* data, size_t len);
};

void rainMapWebBegin(const Settings& s, const RainMapWebHooks& hooks);
// Closes the upload's login latch; WebPortal calls it before every handleClient().
void rainMapWebCloseLatch();
void rainMapWebUpload(const RainMapUploadPart& part);   // POST /api/rain/map, the upload callback
void rainMapWebPost();                                  // POST /api/rain/map, the final handler
void rainMapWebGet();                                   // GET /api/rain/map
void rainMapWebDelete();                                // DELETE /api/rain/map
// GET /rainmap.js: the page's map builder (src/rainmap.js).
//
// All of these exist only where RAIN_MAP_SUPPORTED (RainMap.h): elsewhere
// WebPortal registers GET /api/rain/map alone, answering {"supported":false},
// and the page hides the map.
void rainMapWebScript();
