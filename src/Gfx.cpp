#include "Gfx.h"
#include "Platform.h"
#include "SunTimes.h"
#include "BacklightPlan.h"
#include "WarmGamma.h"
#include "MessageWrap.h"
#include <Arduino_GFX_Library.h>
#include <SPI.h>
#if !defined(SMALLTV_FAMILY_ESP32)
#include <sigma_delta.h>   // ESP8266 core: the hardware sigma-delta generator
#endif

// The SmallTV's ST7789 has its CS line tied to GND and only latches SPI in
// **mode 3**. Arduino_GFX's stock Arduino_ST7789 forces SPI_MODE2 on the ESP8266
// (wrong clock edge for this panel), so the controller never initializes and the
// screen stays black even with the backlight on. Subclass begin() to force mode 3
// — matching the known-good GeekMagic community firmwares. (On ESP32 the base
// class already selects mode 3, so the override is harmless there.)

// Runtime panel colour order, read by the setRotation override below. The board
// header's TFT_BGR is the factory default for that variant; the Display tab can
// override it, because units of the same model do turn up with red and blue
// swapped in the controller.
static bool g_bgr = (TFT_BGR != 0);

class Arduino_ST7789_SmallTV : public Arduino_ST7789 {
 public:
  using Arduino_ST7789::Arduino_ST7789;   // inherit constructors
  bool begin(int32_t speed = GFX_NOT_DEFINED) override {
    _override_datamode = SPI_MODE3;
    return Arduino_TFT::begin(speed);
  }

  // Arduino_ST7789 hardcodes the MADCTL RGB order, so re-issue MADCTL with the
  // BGR bit (0x08) tracking g_bgr on every rotation change. The MX/MY/MV values
  // below are the base class's own mapping (ST7789_MADCTL_RGB is 0x00), so with
  // g_bgr false this writes exactly what the library would have written. Only
  // rotations 0-3 are used by the SmallTV (setRotation(r & 3)).
  void setRotation(uint8_t r) override {
    Arduino_TFT::setRotation(r);           // updates _rotation + width/height
    uint8_t madctl;
    switch (_rotation) {
      case 1:  madctl = ST7789_MADCTL_MX | ST7789_MADCTL_MV; break;
      case 2:  madctl = ST7789_MADCTL_MX | ST7789_MADCTL_MY; break;
      case 3:  madctl = ST7789_MADCTL_MY | ST7789_MADCTL_MV; break;
      default: madctl = 0; break;          // case 0
    }
    if (g_bgr) madctl |= 0x08;              // BGR
    _bus->beginWrite();
    _bus->writeC8D8(ST7789_MADCTL, madctl);
    _bus->endWrite();
  }
};

// ---- colour correction ----------------------------------------------------
// Per-channel gain in percent, 100 = untouched. Kept as plain bytes so the
// all-default case is a single comparison on the hot drawing path.
static uint8_t g_rGain = 100, g_gGain = 100, g_bGain = 100;

uint16_t gfxTint(uint16_t c) {
  if (g_rGain == 100 && g_gGain == 100 && g_bGain == 100) return c;
  uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
  r = r * g_rGain / 100; if (r > 31) r = 31;
  g = g * g_gGain / 100; if (g > 63) g = 63;
  b = b * g_bGain / 100; if (b > 31) b = 31;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static Arduino_DataBus* bus = nullptr;
static Arduino_GFX*     gfx = nullptr;

Arduino_GFX* gfxDev() { return gfx; }

// Streamed full-window blit: see the comment in Gfx.h.
void gfxBlitBegin() {
  if (!gfx) return;
  Arduino_TFT* t = static_cast<Arduino_TFT*>(gfx);
  t->startWrite();
  t->writeAddrWindow(0, 0, TFT_WIDTH, TFT_HEIGHT);
}
void gfxBlitRow(uint16_t* row, uint32_t len) {
  if (!gfx) return;
  static_cast<Arduino_TFT*>(gfx)->writePixels(row, len);
}
void gfxBlitEnd() {
  if (!gfx) return;
  static_cast<Arduino_TFT*>(gfx)->endWrite();
}

// ---------------------------------------------------------------------------
// Backlight. The ESP32 family keeps analogWrite. The ESP8266 drives the pin
// with the hardware sigma-delta generator instead of the core's software PWM:
// that PWM runs from a timer interrupt, which Wi-Fi can delay, and a late edge
// shows as a flash at low levels. The generator needs no interrupt. The pin is
// never written while it is attached to the generator (BacklightPlan.h says
// why the two ends are a fixed level and not duty 0 or 255).
#if defined(SMALLTV_FAMILY_ESP32)
static void backlightBegin() {
  platformAnalogWriteInit(TFT_BL);
}
static void backlightSet(uint8_t steps, bool inverted) {
  analogWrite(TFT_BL, inverted ? 255 - steps : steps);
}
#else
static smalltv::BacklightPlan s_plan;
static bool s_planValid = false;

static void backlightBegin() {
  sigmaDeltaEnable();
  sigmaDeltaSetPrescaler(smalltv::BL_SD_PRESCALER);
  s_planValid = false;   // the first level is always applied
}
static void backlightSet(uint8_t steps, bool inverted) {
  const smalltv::BacklightPlan plan = smalltv::backlightPlan(steps, inverted);
  if (s_planValid && smalltv::backlightPlanSame(plan, s_plan)) return;
  if (plan.sigmaDelta) {
    sigmaDeltaWrite(0, plan.duty);   // the duty first, so the pin never carries the old one
    if (!sigmaDeltaIsPinAttached(TFT_BL)) sigmaDeltaAttachPin(TFT_BL);
  } else {
    sigmaDeltaDetachPin(TFT_BL);
    digitalWrite(TFT_BL, plan.level ? HIGH : LOW);
  }
  s_plan = plan;
  s_planValid = true;
}
#endif

// ---------------------------------------------------------------------------
// Warm night tint (WarmGamma.h). Compiled only for the panels it was run on
// (HAS_WARM_GAMMA in the board header); elsewhere gfxSetWarm() does nothing.
#if HAS_WARM_GAMMA
static smalltv::WarmGamma s_warm;

// WarmGamma's bus: a command byte, then its parameters as data.
struct WarmBus {
  Arduino_DataBus* b;
  void cmd(uint8_t c)  { b->writeCommand(c); }
  void data(uint8_t d) { b->write(d); }
};

void gfxSetWarm(bool on) {
  if (!bus || !s_warm.changes(on)) return;
  WarmBus wb = { bus };
  bus->beginWrite();
  s_warm.set(wb, on);
  bus->endWrite();
}
static void warmForget() { s_warm.forget(); }
#else
void gfxSetWarm(bool) {}
static void warmForget() {}
#endif

// ---------------------------------------------------------------------------
void gfxBegin(const Settings& s) {
#ifdef TFT_PWR_PIN
  // Boards with a switched panel power rail (NM-TV-154): energize the display
  // before anything else or the panel never comes up.
  pinMode(TFT_PWR_PIN, OUTPUT);
  digitalWrite(TFT_PWR_PIN, TFT_PWR_ON);
#endif
  // Backlight FIRST: do it before the panel/SPI init so the screen lights up even
  // if panel init has trouble. A dark backlight then means the sketch didn't get
  // this far (early crash / bad flash) — a useful boot indicator.
  pinMode(TFT_BL, OUTPUT);
  backlightBegin();
  gfxSetBrightness(s.brightness, s.backlightInverted);

#if defined(SMALLTV_FAMILY_ESP32)
  // Hardware SPI via the Arduino SPI library (IDF spi_master driver) on explicit
  // GPIOs. The register-level Arduino_ESP32SPI hangs in begin() on the C2, and
  // Arduino_SWSPI's fast-IO path doesn't cover the C2 — Arduino_HWSPI uses the
  // stock driver (what the working ESPHome config used) and honors SPI mode 3
  // (see the subclass). Pins come from the board header; a TFT_CS of -1 means
  // the panel's CS is tied to GND and is never toggled.
  bus = new Arduino_HWSPI(TFT_DC, TFT_CS, TFT_SCLK, TFT_MOSI, GFX_NOT_DEFINED, &SPI);
#else
  bus = new Arduino_HWSPI(TFT_DC, TFT_CS);   // ESP8266 HW-SPI (fixed SCLK/MOSI)
#endif
  // IPS=true so the panel colors are not inverted. The ST7789(V) has 240x320
  // RAM against 240x240 glass, so the rotation 2/3 row offset (TFT_ROW_OFFSET2,
  // 80) matters: without it a 180°-rotated image slides into the dead band.
  // Use the SmallTV variant so the SPI bus comes up in mode 3 (see class above).
  gfx = new Arduino_ST7789_SmallTV(bus, TFT_RST, 0 /*rotation*/, true /*IPS*/,
                                   TFT_WIDTH, TFT_HEIGHT,
                                   TFT_COL_OFFSET1, TFT_ROW_OFFSET1,
                                   TFT_COL_OFFSET2, TFT_ROW_OFFSET2);
  gfx->begin();
  // Colour order/inversion/gain before the first pixel, so the panel comes up
  // already corrected instead of flashing an uncorrected boot screen. This also
  // writes MADCTL for the configured rotation.
  gfxApplyColors(s);
  // The warm tint starts off on every panel init, whatever the panel kept
  // through a reset. The loop turns it back on if the night wants it.
  warmForget();
  gfxSetWarm(false);
  // Nothing in this UI ever wants wrapped text: overflowing labels used to
  // wrap around to x=0 on the next line (stray characters at the left edge).
  gfx->setTextWrap(false);
  gfx->fillScreen(C_BLACK);
}

void gfxSetBrightnessSteps(uint8_t steps, bool inverted) {
  backlightSet(steps, inverted);
}

void gfxSetBrightness(uint8_t pct, bool inverted) {
  gfxSetBrightnessSteps(brightnessSteps(pct), inverted);
}

void gfxSetRotation(uint8_t r) {
  if (gfx) gfx->setRotation(r & 3);
}

void gfxApplyColors(const Settings& s) {
  g_rGain = s.display.rGain;
  g_gGain = s.display.gGain;
  g_bGain = s.display.bGain;
  g_bgr = (s.display.colorOrder == COLOR_ORDER_BGR) ? true
        : (s.display.colorOrder == COLOR_ORDER_RGB) ? false
                                                    : (TFT_BGR != 0);
  if (!gfx) return;
  gfx->setRotation(s.rotation & 3);   // re-issues MADCTL with the new order
  gfx->invertDisplay(s.display.invert);
}

// ---- text helpers (built-in 6x8 font, integer scaled) ---------------------
int gfxTextW(const char* s, uint8_t size) { return (int)strlen(s) * GFX_FONT_W * size; }

void gfxDrawCentered(const char* s, int y, uint8_t size, uint16_t color) {
  if (!gfx) return;
  int x = (TFT_WIDTH - gfxTextW(s, size)) / 2;
  if (x < 0) x = 0;
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  gfx->setCursor(x, y);
  gfx->print(s);
}

// Largest size (<= maxSize) whose rendered width fits within maxW.
uint8_t gfxFitSize(const char* s, int maxW, uint8_t maxSize) {
  for (uint8_t sz = maxSize; sz > 1; sz--) {
    if (gfxTextW(s, sz) <= maxW) return sz;
  }
  return 1;
}

// ---------------------------------------------------------------------------
// The text of the message screen and of the second line of the boot screen is
// wrapped at spaces: 20 characters fill a line at size 2, and a longer text used to
// run off the edge. No heap: the long messages are drawn when memory is short.
static void gfxDrawWrapped(const char* msg) {
  smalltv::WrapLine lines[smalltv::MSG_LINES];
  const uint8_t n = smalltv::wrapLines(msg, smalltv::MSG_CHARS, lines, smalltv::MSG_LINES);
  char line[smalltv::MSG_CHARS + 1];
  for (uint8_t i = 0; i < n; i++) {
    smalltv::wrapCopy(msg, lines[i], line);
    gfxDrawCentered(line, smalltv::MSG_Y + i * smalltv::MSG_PITCH, 2, C_GRAY);
  }
}

void gfxBoot(const char* line1, const char* line2) {
  if (!gfx) return;
  gfx->fillScreen(C_BLACK);
  gfxDrawCentered(line1, 95, 3, C_WHITE);
  gfxDrawWrapped(line2);
}

void gfxApInfo(const char* ssid, const char* pass, const char* ip, const char* why) {
  if (!gfx) return;
  gfx->fillScreen(C_BLACK);
  gfxDrawCentered("SETUP MODE", 18, 3, C_YELLOW);
  if (why && why[0]) gfxDrawCentered(why, 44, gfxFitSize(why, 232, 2), C_RED);
  gfxDrawCentered("Join WiFi:", 64, 2, C_GRAY);
  gfxDrawCentered(ssid, 88, gfxFitSize(ssid, 232, 3), C_WHITE);
  if (pass && pass[0]) {
    gfxDrawCentered("Password:", 124, 2, C_GRAY);
    gfxDrawCentered(pass, 146, gfxFitSize(pass, 232, 2), C_WHITE);
  } else {
    gfxDrawCentered("(open network)", 124, 2, C_GRAY);
  }
  gfxDrawCentered("Then open:", 182, 2, C_GRAY);
  String url = String("http://") + ip;
  gfxDrawCentered(url.c_str(), 206, gfxFitSize(url.c_str(), 232, 2), C_GREEN);
}

void gfxStaInfo(const char* ssid, const char* ip, const char* host) {
  if (!gfx) return;
  gfx->fillScreen(C_BLACK);
  gfxDrawCentered("CONNECTED", 18, 3, C_GREEN);
  gfxDrawCentered("Network:", 62, 2, C_GRAY);
  gfxDrawCentered(ssid && ssid[0] ? ssid : "-", 84, gfxFitSize(ssid, 232, 3), C_WHITE);
  gfxDrawCentered("Open in browser:", 126, 2, C_GRAY);
  // IP shown big (always fits at size 2); mDNS name below as a friendlier option.
  gfxDrawCentered(ip && ip[0] ? ip : "-", 150, gfxFitSize(ip, 232, 3), C_GREEN);
  if (host && host[0]) {
    String url = String("http://") + host + ".local";
    gfxDrawCentered(url.c_str(), 188, gfxFitSize(url.c_str(), 232, 2), C_GRAY);
  }
}

void gfxMessage(const char* title, const char* msg, uint16_t titleColor) {
  if (!gfx) return;
  gfx->fillScreen(C_BLACK);
  gfxDrawCentered(title, 90, 3, titleColor);
  gfxDrawWrapped(msg);
}

// Persistent crash screen shown in safe mode (after an exception reset). Holds the
// crash PC + fault address still so they can be read, and the IP for OTA recovery.
void gfxCrash(const char* epc, const char* addr, const char* ip) {
  if (!gfx) return;
  gfx->fillScreen(C_BLACK);
  gfxDrawCentered("CRASH", 12, 4, C_RED);
  gfxDrawCentered("epc", 60, 2, C_GRAY);
  gfxDrawCentered(epc && epc[0] ? epc : "-", 80, 3, C_WHITE);
  gfxDrawCentered("addr", 124, 2, C_GRAY);
  gfxDrawCentered(addr && addr[0] ? addr : "-", 146, 2, C_WHITE);
  gfxDrawCentered("OTA flash to fix:", 182, 2, C_GRAY);
  gfxDrawCentered(ip && ip[0] ? ip : "-", 204, 2, C_GREEN);
}
