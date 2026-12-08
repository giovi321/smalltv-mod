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
// Closes the install's login latch; WebPortal calls it before every handleClient().
void themeWebCloseLatch();
void themeWebBegin(WebServerClass& server, Settings& settings, bool (*requireAuth)(), bool (*requestAllowed)(), bool (*loginValid)(), bool (*uploadInProgress)());
#endif
