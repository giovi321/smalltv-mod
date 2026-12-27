#pragma once
#include "config.h"
#if WITH_THEME
#include "Platform.h"
#include "Settings.h"
#if defined(SMALLTV_ESP8266)
// Free heap and largest block at the start of the last install's validation
// (finishUpload), for /api/status; 0 each until an install has happened.
void themeUploadReading(uint16_t& heap, uint16_t& blk);
#endif
// A factory reset switches every consent for the device location off, in RAM and in the theme index
// (which the next boot reads); the installed themes stay. WebPortal's handleFactory() calls it.
void themeLocationConsentOff();
// Closes the install's login latch; WebPortal calls it before every handleClient().
void themeWebCloseLatch();
// Another feature changed LittleFS usage. The next list or upload needs a fresh reading.
void themeWebStorageChanged();
void themeWebBegin(WebServerClass& server, Settings& settings, bool (*requireAuth)(), bool (*requestAllowed)(), bool (*loginValid)(), bool (*uploadInProgress)());
#endif
