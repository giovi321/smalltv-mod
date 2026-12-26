// WebPortal.h — HTTP config UI, REST API, and OTA endpoint
#pragma once
#include <Arduino.h>
#include "Settings.h"

void webPortalBegin(Settings& settings);
void webPortalLoop();
bool webPortalRebootDue();   // main polls this and calls ESP.restart()
// True while an upload, a firmware write or a GitHub update runs; the loop
// watch (LoopWatch.h) times nothing then. Safe to call outside the loop.
bool webPortalBusy();
