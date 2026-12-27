#include "config.h"
#if WITH_NOTIFY
#include "NotifyPack.h"
#include "NotifyStream.h"
#include "Gfx.h"
#include "Platform.h"
#include <LittleFS.h>
#include <Arduino_GFX_Library.h>

namespace notifyPack {
Header installed = {};

bool draw(unsigned frame, int x, int y, uint16_t accent) {
  // Scope the handle to one draw. Expiry, dismissal and preemption cannot
  // leave a file open when main stops calling the overlay.
  if (ESP.getFreeHeap() < 5120 || platformMaxFreeBlock() < 1536) return false;
  File file = LittleFS.open(Path, "r");
  if (!file) return false;
  return stream(file, installed, frame, accent, [=](unsigned line, uint16_t* row, unsigned w) {
    gfxDev()->draw16bitRGBBitmap(x, y + line, row, w, 1);
  });
}
}
#endif
