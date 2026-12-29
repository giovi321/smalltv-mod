#pragma once
#include "config.h"
#if WITH_THEME
#include "ThemeData.h"

// Starts one self-contained worker. The caller keeps at most one request alive.
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>& request);
// Would the heap gate of startThemeDataFetch still let a fetch through if `extra` more bytes were
// taken? ThemeMode asks it before it fills the URL of a "location" source, which holds a second copy
// of the URL for a moment, so that the fill stays inside what the gate checks.
bool themeFetchRoom(uint32_t extra);
// How the fetches since boot ended (refused for memory, and the last one).
const smalltv::FetchStats& themeFetchStats();
// A fetch that ended before it reached the client (FetchStats outcome: 2 failed,
// 3 no location, 4 no consent). ThemeMode calls it when the URL could not be
// filled or the user has not allowed the theme to send the device location.
void themeFetchNote(int outcome);
// Diagnostic for #264, ESP32 boards: the last fetch that reached the client.
// phase 1 client, 2 begin, 3 request (connect, handshake, headers), 4 body, 5 done;
// http is HTTPClient's GET() result, tls mbedTLS's last error (0 none); heapStart and
// heapMin the free heap at the start and its lowest point during the fetch; stackFree
// the fetch task's unused stack in bytes; ms the whole fetch. Not on the ESP8266.
struct ThemeFetchDiag {
  volatile uint8_t phase = 0;
  volatile bool https = false;
  volatile int16_t http = 0;
  volatile int32_t tls = 0;
  volatile uint32_t heapStart = 0, heapMin = 0, stackFree = 0, ms = 0;
  volatile uint16_t count = 0;
};
const ThemeFetchDiag& themeFetchDiag();
#endif
