// smalltv-mod — custom firmware for the GeekMagic SmallTV (ESP-12F / ESP8266)
//
// Three features, each a self-contained DisplayMode (see Mode.h), picked in the
// web UI and dispatched from the registry below:
//   - Ticker (features/ticker):  stock/crypto price, % change, sparkline.
//   - Usage  (features/usage):   Claude 5h/7d usage bars + animated mascot.
//   - Radar  (features/radar):   live ADS-B plane radar (compiled in when WITH_RADAR).
// Shared plumbing (WiFi, web UI, OTA, display core, settings) lives at src root.
//
// License: WTFPL
#include <Arduino.h>
#include "Platform.h"
#include "config.h"
#include "BuildInfo.h"
#include "Settings.h"
#include "Net.h"
#include "Gfx.h"
#include "WebPortal.h"
#include "OtaUpdate.h"
#include "Mode.h"
#include "Carousel.h"
#include "Clock.h"
#include "SunTimes.h"
#include "WarmGamma.h"
#include "WgClient.h"
#include "TcpOrphans.h"
#include "LoopWatch.h"
#ifdef BTN_PIN
#include "ButtonDebounce.h"
#endif
#if WITH_THEME
#include "features/theme/ThemeMode.h"
#include "features/theme/ThemeRefusal.h"
#endif
#if WITH_NOTIFY
#include "NotifyMode.h"
#endif

#if WITH_TICKER
#include "TickerMode.h"
#endif
#if WITH_USAGE
#include "UsageMode.h"
#endif
#if WITH_RADAR
#include "RadarMode.h"
#endif
#if WITH_RAIN
#include "RainMode.h"
#endif
#if WITH_CALENDAR
#include "CalMode.h"
#endif
#if WITH_HA
#include "HaBoot.h"
#include "HaScreens.h"
#include "HaMode.h"
#include "MqttClient.h"
#endif

#if WITH_MINER
#include "features/miner/MinerMode.h"
#endif

// ---- mode registry --------------------------------------------------------
// The compiled-in features, in display order. main.cpp holds no per-feature
// state of its own — each mode owns its fetch/render/dirty tracking.
static DisplayMode* kModes[] = {
#if WITH_TICKER
  &g_tickerMode,
#endif
#if WITH_MINER
  &g_minerMode,
#endif
#if WITH_USAGE
  &g_usageMode,
#endif
#if WITH_RADAR
  &g_radarMode,
#endif
#if WITH_RAIN
  &g_rainMode,
#endif
#if WITH_CALENDAR
  &g_calMode,
#endif
#if WITH_HA
  &g_haMode,
#endif
#if WITH_THEME
  &g_themeMode,
#endif
};
static const size_t kModeCount = sizeof(kModes) / sizeof(kModes[0]);

// ---- carousel -------------------------------------------------------------
// MODE_CAROUSEL rotates through the ticked features. The rules are in Carousel.h.
static smalltv::Carousel g_carousel(kModes, kModeCount);

static DisplayMode* activeMode(const Settings& s) {
  if (s.mode == MODE_CAROUSEL && kModeCount > 0) return g_carousel.service(s, millis());
  for (size_t i = 0; i < kModeCount; i++)
    if (kModes[i]->modeConst() == s.mode) return kModes[i];
  return kModeCount ? kModes[0] : nullptr;   // fall back to the first compiled mode
}

// True when a mode with this MODE_* constant is compiled in. For a saved mode
// that is not, activeMode() runs the first compiled mode, the ticker, so the
// ticker asks this to count that as "in use" and take its price block (#204).
// The carousel is no entry of kModes: it is never a fallback.
bool appModeCompiled(uint8_t mode) {
  for (size_t i = 0; i < kModeCount; i++)
    if (kModes[i]->modeConst() == mode) return true;
  return false;
}

// True when at least one compiled-in mode is ticked in the carousel. When none
// is, the carousel stays on the page it is on (the first one, the ticker, at
// boot) and activeMode() returns it, so the ticker asks this to count that as
// "in use" too (#216).
bool appCarouselHasPage(const Settings& s) {
  for (size_t i = 0; i < kModeCount; i++)
    if (smalltv::carouselHas(s, kModes[i])) return true;
  return false;
}

#if WITH_HA
// True when Home Assistant is, or can become, the mode on screen: the mode
// itself, a page of the carousel, or the first compiled mode where
// activeMode() falls back to it (as appModeCompiled and appCarouselHasPage
// say for the ticker). The screen store is held only then (HaBoot.h, #254).
bool appHaShown(const Settings& s) {
  if (s.mode == MODE_HA) return true;
  const bool first = kModeCount && kModes[0]->modeConst() == MODE_HA;
  if (s.mode == MODE_CAROUSEL) return s.carouselHa || (first && !appCarouselHasPage(s));
  return first && !appModeCompiled(s.mode);
}

// The mode loop() last put on screen. An HTTPS fetch that is short of heap
// can take the screen store back while another page is shown (appReleaseForTls);
// it is taken again when the Home Assistant page comes back (#254).
static uint8_t g_onScreenMode = 0xFF;
static bool g_haTlsReleased = false;
static bool haStoreShown(const Settings& s) { return appHaShown(s) && !g_haTlsReleased; }
#endif

static Settings g_settings;
static String   g_resetReason;        // why the chip last reset (diagnostics)
static bool     g_safeMode = false;   // last reset was an exception -> don't re-enter the crash
static char     g_epcStr[16] = "";
static char     g_addrStr[16] = "";
static int g_lastBr = -1;        // last effective brightness written (-1 = none yet)
static uint32_t g_btnWakeUntil = 0;  // button wake overrides dimming until this millis()
#if HAS_LDR
static uint32_t g_lastAutoBr = 0;
static uint8_t  g_ldrCache   = DEFAULT_BRIGHTNESS;   // last LDR reading (2 s cadence)
#endif

// Single brightness resolver: night mode overrides auto-brightness overrides the
// manual level. Only writes the PWM when the effective target changes.
// The order is in resolveBrightness() (SunTimes.cpp), which the native tests
// cover. The result is in backlight steps (0..255) so the sun fade can move as
// finely as the PWM allows.
static uint8_t appEffectiveBrightness() {
  BrightnessInputs in = {};
  // A button wake press briefly lifts the screen to the manual level so a touch
  // reveals it even when night mode has dimmed or blanked the backlight.
  in.wake = g_btnWakeUntil && millis() < g_btnWakeUntil;
  in.sliderPct = g_settings.brightness;
  in.nightActive = clockNightActive();
  in.nightPct = g_settings.clock.nightLevel;
  in.overlap = g_settings.clock.sunOverlap;
  in.sunValid = clockSunSteps(g_settings, brightnessSteps(g_settings.brightness), in.sunSteps);
#if HAS_LDR
  if (g_settings.autoBrightness) {
    if (millis() - g_lastAutoBr > 2000) {
      g_lastAutoBr = millis();
      int raw = analogRead(LDR_PIN);
      g_ldrCache = (uint8_t)constrain(raw * 100 / ADC_MAX, 5, 100);
    }
    in.ldrOn = true;
    in.ldrPct = g_ldrCache;
  }
#endif
  return resolveBrightness(in);
}

int appBacklightSteps() { return g_lastBr; }   // last level written, 0..255 (-1: none yet)

void appApplyBrightness() {
  uint8_t t = appEffectiveBrightness();
  if ((int)t != g_lastBr) {
    g_lastBr = t;
    gfxSetBrightnessSteps(t, g_settings.backlightInverted);
  }
}

#ifdef BTN_PIN
// Capacitive touch button (e.g. NM-TV-154, GPIO32). 
// touchRead() returns a capacitance count that drops when a finger is present; the press
// threshold is calibrated from an idle baseline (recomputed if the configured
// sensitivity changes), since counts vary per unit. A short and a long press
// each run a configurable action (Settings.button). Non-blocking except for the
// deliberate ~1 s screen-off blink.
static uint32_t g_btnInfoUntil = 0;   // network-info screen shown until this millis()

static void buttonBlinkOff() {
  gfxSetBrightness(0, g_settings.backlightInverted);   // blank the panel
  delay(1000);
  g_lastBr = -1;                       // force the next tick to restore brightness
  appApplyBrightness();
}

static void buttonShowNetInfo() {
  gfxStaInfo(netSSID().c_str(), netIP().c_str(), g_settings.hostname.c_str());
  g_btnInfoUntil = millis() + BTN_INFO_MS;
}

static void buttonWake() {
  g_btnWakeUntil = millis() + BTN_WAKE_MS;  // the brightness resolver lifts dimming for this window
  g_lastBr = -1;                            // force the next tick to apply it
  appApplyBrightness();
}

static void buttonAckNotify() {
#if WITH_MINER
  g_minerMode.ack();
#endif
#if WITH_NOTIFY
  g_notifyMode.dismiss();   // expire the active overlay now; the next one (or the feature) takes over
#endif
}

static void buttonGoHome() {
  g_carousel.resume();                 // back to the normal rotation
  if (g_settings.mode == MODE_CAROUSEL && kModeCount > 0) {
    g_carousel.home(g_settings, millis());
  } else {
    DisplayMode* m = activeMode(g_settings);
    if (m) m->invalidate(g_settings);
  }
}

static void buttonNext() {
#if WITH_HA
  // Home Assistant mode rotates its own screens: step through them directly.
  if (g_settings.mode == MODE_HA) { g_haMode.nextPage(); return; }
#endif
  if (g_settings.mode != MODE_CAROUSEL || kModeCount == 0) return;
  g_carousel.step(g_settings, millis());   // advance, and stop the auto-rotation
}

static void buttonAction(uint8_t act) {
  switch (act) {
    case BTN_ACT_SCREEN_OFF: buttonBlinkOff();    break;
    case BTN_ACT_HOME:       buttonGoHome();      break;
    case BTN_ACT_NEXT:       buttonNext();        break;
    case BTN_ACT_NETINFO:    buttonShowNetInfo(); break;
    case BTN_ACT_WAKE:       buttonWake();        break;
    case BTN_ACT_ACK:        buttonAckNotify();   break;
    default: break;                                 // BTN_ACT_NONE
  }
}

// The pad is sampled by a task of its own, every BTN_SAMPLE_MS, whatever the
// loop is doing: sampled once per loop pass, a pass that waited seconds on
// the network (a rain radar refresh, #167) swallowed any tap made meanwhile.
// The task only reads the pad and debounces (ButtonDebounce.h); each press
// it completes is queued, and the loop runs its action on its next pass.
#ifndef ARDUINO_ARCH_ESP32
#error "The touch button's sampling task needs an ESP32 (FreeRTOS, touchRead)"
#endif
static QueueHandle_t    g_btnQueue = nullptr;
static volatile uint8_t g_btnSens  = DEFAULT_BTN_SENS;   // the setting, for the task

static void buttonTask(void*) {
  smalltv::ButtonDebounce db(BTN_CONFIRM, BTN_LONG_MS);
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    const uint8_t press = db.sample(touchRead(BTN_PIN), millis(), g_btnSens);
    if (press != smalltv::BUTTON_NONE) xQueueSend(g_btnQueue, &press, 0);   // queue full: dropped
    vTaskDelayUntil(&last, pdMS_TO_TICKS(BTN_SAMPLE_MS));
  }
}

static void buttonService() {
  static bool started = false;
  g_btnSens = g_settings.button.sensitivity;   // a change makes the task calibrate again
  if (!started) {
    if (!g_btnQueue) g_btnQueue = xQueueCreate(BTN_QUEUE_LEN, sizeof(uint8_t));
    // Above the loop's priority, on its core: a busy pass cannot starve it.
    started = g_btnQueue && xTaskCreatePinnedToCore(buttonTask, "button", BTN_TASK_STACK, nullptr,
                                                    BTN_TASK_PRIO, nullptr, ARDUINO_RUNNING_CORE) == pdPASS;
    if (!started) return;   // tried again on the next pass
  }
  uint8_t press;
  while (xQueueReceive(g_btnQueue, &press, 0) == pdTRUE)
    buttonAction(press == smalltv::BUTTON_LONG ? g_settings.button.longAction
                                               : g_settings.button.shortAction);
}
#endif

// Exposed to the web portal (/api/status) so the last reset reason is visible.
const char* appResetReason() { return g_resetReason.c_str(); }

// Called by the web portal after settings are applied: re-init every mode and
// force a fresh repaint so a mode/URL/symbol change takes effect immediately.
void appInvalidate() {
  for (size_t i = 0; i < kModeCount; i++) kModes[i]->invalidate(g_settings);
}

// Called by the web portal before a request that needs a lot of heap, such as
// a settings save: every mode frees what it can rebuild on its next service().
void appRelease() {
  for (size_t i = 0; i < kModeCount; i++) kModes[i]->freeForRequest();
}

// Called by the TLS gate (TlsGate.cpp) right before a handshake. The carousel
// keeps a theme loaded while another page is on screen, and that heap is what
// the handshake and the Wi-Fi SDK need (#134). Frees it only when short; the
// theme reloads with its data state when its page comes back.
void appReleaseForTls(uint32_t needFree, uint32_t needBlock) {
#if WITH_THEME
  g_themeMode.release(needFree, needBlock);
#endif
#if WITH_HA && defined(SMALLTV_FAMILY_ESP8266)
  // Still short: the Home Assistant screen store (5,792 B), unless its page is
  // on screen. The screens are in /ha_screens.json and retained on the broker,
  // and come back when the page is shown again, as after a boot (#254).
  if ((ESP.getFreeHeap() < needFree || platformMaxFreeBlock() < needBlock) &&
      g_onScreenMode != MODE_HA && haScreensHeld()) {
    g_haTlsReleased = true;
    haStoreSync(false);
  }
#endif
  (void)needFree; (void)needBlock;
}

#if WITH_THEME && defined(SMALLTV_FAMILY_ESP8266)
// Called by ThemeMode after it dropped a theme for lack of memory (ThemeMargin.h):
// put the settings back to the previous mode, or at least take the theme out of
// them, and save, so no boot loads it again. Called from the loop with the theme
// already dropped, so the heap for the save is there (as in MqttClient). The
// refusal of a reload of a theme that passed changes nothing (ThemeRefusal.h).
void appThemeRefused(smalltv::PassedTheme& history, bool hasPrev, uint8_t prevMode, const String& prevId, const String& refusedId) {
  smalltv::Selection sel{g_settings.themeId.c_str(), g_settings.mode, g_settings.carouselTheme};
  if (!history.refused(sel, hasPrev, prevMode, prevId.c_str(), refusedId.c_str(), MODE_THEME)) return;
  g_settings.themeId = sel.themeId.c_str();
  g_settings.mode = sel.mode;
  g_settings.carouselTheme = sel.carouselTheme;
  saveSettings(g_settings);   // atomic: a failed save leaves the old file, and the refusal comes again at the next boot
  appInvalidate();
}
#endif

#if WITH_THEME
// Called by ThemeMode once a theme picked in the web UI has loaded and passed
// the memory check (ThemeSelection.h): the select request left the setting
// unsaved, so a crash during the first load could not bring the theme back.
// Called from the loop, with the theme released when the heap is short.
void appThemeAccepted() {
  // Atomic: a failed save leaves the old file, and the old theme comes back at
  // the next boot. The select request has already answered 200, so the failure
  // is told here: in the log, and in /api/themes and /api/status (themeError).
  if (!saveSettings(g_settings)) {
    Serial.println("[theme] could not save the selected theme");
    g_themeMode.saveFailed();
  }
}
#endif

static void bootProgress(const char* msg) {
  gfxBoot("SmallTV", msg);
}

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println(FW_NAME " " FW_VERSION_FULL);

  // Capture why we (re)booted. On a reboot loop this is the key clue, and the
  // device's UART isn't exposed — so we also show it on screen below. On the
  // ESP8266 we also keep the crash PC (epc1) for addr2line decoding; the
  // ESP32-C2 (RISC-V) doesn't expose it, so epc/addr come back empty there.
  PlatformReset pr = platformResetInfo();
  platformCrashRecordBegin();   // keep the registers/uptime of an abnormal reset in RTC memory
  Serial.print("[boot] reset reason: ");
  Serial.println(pr.reason);

  if (pr.wasCrash) {
    g_safeMode = true;                   // crashed last boot -> stay out of the crash path
    strlcpy(g_epcStr,  pr.epc,  sizeof(g_epcStr));
    strlcpy(g_addrStr, pr.addr, sizeof(g_addrStr));
    char rich[80];
    snprintf(rich, sizeof(rich), "%s epc %s addr %s", pr.reason.c_str(),
             g_epcStr[0] ? g_epcStr : "-", g_addrStr[0] ? g_addrStr : "-");
    g_resetReason = rich;
  } else {
    g_resetReason = pr.reason;
  }

  Serial.println("[boot] settings");
  settingsBegin();
  loadSettings(g_settings);

#if WITH_HA
  // Home Assistant's memory (the screen store and the MQTT client) is taken
  // here, before the display, the Wi-Fi and the web server fragment the heap,
  // and only when a broker host is set. If the heap says no, or this is safe
  // mode, Home Assistant stays off and /api/status says why.
  haBoot(haWanted(g_settings), g_safeMode);
  // The screen store goes back at once when Home Assistant is not shown, so
  // what is taken next does not sit above a hole (#254).
  haStoreSync(appHaShown(g_settings));
#endif

  Serial.println("[boot] display");
  gfxBegin(g_settings);
  gfxBoot(g_safeMode ? "Crashed" : "SmallTV", FW_VERSION_FULL);

  Serial.println("[boot] net");
  netAllowRetry(!g_safeMode);   // a retry's reboot would clear the crash flag
  netBegin(g_settings, bootProgress);
  // Arm SNTP now that WiFi (STA) is up — but only if night mode is enabled, so a
  // ticker-only device doesn't pay the SNTP heap cost (which can starve the cash.ch
  // TLS handshake on the ESP8266). clockReapply arms it iff needed. Skipped after a
  // crash so a fault in here can't boot-loop before the web server starts (the
  // device then comes up in safe mode, OTA-recoverable, instead of needing UART).
  // ...unless a WireGuard tunnel is configured, which needs the clock and only
  // exists on an ESP32 where the heap argument for the skip does not apply.
  if (!g_safeMode || wgNeedsClock(g_settings)) clockReapply(g_settings);

  // Optional WireGuard tunnel (ESP32 targets). Arms the state machine only;
  // the bring-up itself runs from loop(), so nothing here can delay the web
  // server. A crash last boot feeds the three-strikes hold that keeps a bad
  // tunnel config from locking the device out of its own web UI.
  wgBegin(g_settings, g_safeMode);

  // A GitHub update queued from the web UI runs now, before the features claim
  // the heap (the download needs a 16 KB TLS buffer that only fits at boot).
  // On success it reboots into the new image; a no-op stub on the ESP32 targets.
  // A build with the update off (-DFW_NO_GITHUB_UPDATE) skips all of it.
#if FW_GITHUB_UPDATE
  if (otaBootRequested()) {
    Serial.println("[boot] github update");
    gfxBoot("SmallTV", "updating...");
    otaBootUpdate(g_settings);
    gfxBoot("SmallTV", "update failed");   // still here -> failed; details in the web UI
    delay(1200);
  }
#endif

  Serial.println("[boot] web");
  webPortalBegin(g_settings);

#if WITH_HA
  mqttBegin(g_settings);   // arms the client; the connect itself runs from loop()
#endif

  Serial.println("[boot] modes");
  for (size_t i = 0; i < kModeCount; i++) kModes[i]->begin(g_settings);
  Serial.println("[boot] done");

  if (netMode() == NET_AP) {
    gfxApInfo(g_settings.apSsid.c_str(), g_settings.apPass.c_str(), netIP().c_str(), netFailReason());
  } else if (g_safeMode) {
    // Last boot crashed: show the crash address (persistent) and keep the web
    // server up for OTA recovery — don't enter the render path that crashed.
    gfxCrash(g_epcStr, g_addrStr, netIP().c_str());
  } else {
    // Show which network we joined and how to reach the web UI, long enough to read.
    gfxStaInfo(netSSID().c_str(), netIP().c_str(), g_settings.hostname.c_str());
    delay(3500);
  }

  // From here on, a loop() that makes no pass for 60 s outside an update or
  // an upload restarts the device with a "Loop stalled" record (LoopWatch.h).
  // Not earlier: the Wi-Fi connect and the boot update above may take longer.
  platformLoopWatchBegin(webPortalBusy);
}

void loop() {
  // The heartbeat of the loop watch, and the stage marks below for the crash
  // record: a store each.
  platformLoopBeat();
  platformLoopStage(LOOP_STAGE_NET);
  netLoop();
  platformLoopStage(LOOP_STAGE_WEB);
  webPortalLoop();

#ifdef BTN_PIN
  platformLoopStage(LOOP_STAGE_BUTTON);
  buttonService();
  // The network-info screen (a long-press action) holds for BTN_INFO_MS, then
  // the current mode repaints over it. Handled here so it works in AP mode too.
  if (g_btnInfoUntil && millis() >= g_btnInfoUntil) {
    g_btnInfoUntil = 0;
    if (netMode() == NET_AP) {
      gfxApInfo(g_settings.apSsid.c_str(), g_settings.apPass.c_str(), netIP().c_str(), netFailReason());
    } else {
      DisplayMode* m = activeMode(g_settings);
      if (m) m->wake(g_settings);
    }
  }
#endif

  if (webPortalRebootDue()) {
    // A restart does not pulse the panel's reset line, and the loader or
    // another firmware never writes the digital gamma: switch the tint off.
    gfxSetWarm(false);
    delay(120);
    ESP.restart();
  }

  // Before the safe-mode return on purpose: if the crash had nothing to do with
  // the tunnel, remote access survives it, and if it did, the three-strikes hold
  // stops the retries by itself.
  platformLoopStage(LOOP_STAGE_WG);
  wgService(g_settings);

  if (g_safeMode) {
    delay(5);
    return;  // crashed last boot: web UI stays up for OTA recovery, no rendering
  }

#if WITH_HA
  // After the safe-mode return on purpose: a fault in here (e.g. a malformed
  // retained screen that re-arrives on every connect) must not boot-loop the
  // device past its own recovery page. Self-gates on WiFi STA + broker config.
  platformLoopStage(LOOP_STAGE_MQTT);
  mqttLoop();
  // The screen store follows the settings: given back when Home Assistant is
  // taken off, or for an HTTPS fetch while another page is on screen (HaBoot.h,
  // #254). It is taken again below, when the Home Assistant page is next shown.
  haStoreSync(haStoreShown(g_settings));
#endif

  // Closed connections that got no answer and that lwIP would retransmit for
  // about 38 minutes, 1 KB each (#254, TcpOrphans.h).
  platformLoopStage(LOOP_STAGE_TCP);
  tcpOrphansService();

  if (netMode() == NET_AP) {
    // Setup mode: AP info stays on screen, redrawn when a background retry
    // of the saved networks fails with a new reason.
    static uint16_t shownFail = netFailSeq();
    if (netFailSeq() != shownFail) {
      shownFail = netFailSeq();
      gfxApInfo(g_settings.apSsid.c_str(), g_settings.apPass.c_str(), netIP().c_str(), netFailReason());
    }
    delay(5);
    return;
  }

#ifdef BTN_PIN
  if (g_btnInfoUntil) {
    delay(5);
    return;  // network-info screen is up; don't let the mode repaint over it
  }
#endif

  // --- STA mode: the active feature fetches + renders itself ---

  // Night-mode state machine (NTP-trust gate), then apply the effective brightness
  // (night override / auto-brightness / manual level).
  platformLoopStage(LOOP_STAGE_CLOCK);
  clockService(g_settings);
  appApplyBrightness();
  // Warm tint while night mode is active, if the setting is on (WarmGamma.h).
  // Written only when it changes.
  gfxSetWarm(smalltv::warmWanted(g_settings.clock.nightWarm, clockNightActive()));

#if WITH_THEME
  platformLoopStage(LOOP_STAGE_THEME_SAVE);
  // The settings saves that ThemeMode::service() only asks for, made here at
  // the top of the loop, not under service()'s frame (a save is deep: LittleFS).
  // Above the notification block on purpose: an overlay must not delay them.
#if defined(SMALLTV_FAMILY_ESP8266)
  // A theme that was refused for lack of memory (service() only dropped it):
  // put the settings right and save them.
  g_themeMode.applyRefusal(g_settings);
#endif
  // A picked theme that loaded and passed: save the pick.
  g_themeMode.applyAccepted(g_settings);
#endif

  // On expiry the carousel dwell is credited back the time it was hidden, so it
  // resumes on the same feature with the same remaining slice. heldMs() spans
  // the whole run rather than the last request in it, so a queue that chained
  // four overlays credits back all four.
#if WITH_NOTIFY
  static bool wasNotifying = false;
  if (g_notifyMode.active()) {
    // The overlay pauses the active mode: same release as a carousel switch.
    if (!wasNotifying) {
      // Read the current page without activeMode(), which may rotate the carousel.
      if (g_settings.mode == MODE_CAROUSEL) {
        g_carousel.release();
      } else {
        for (size_t i = 0; i < kModeCount; i++)
          if (kModes[i]->modeConst() == g_settings.mode) kModes[i]->freeForRequest();
      }
    }
    wasNotifying = true;
    platformLoopStage(LOOP_STAGE_NOTIFY);
    g_notifyMode.service(g_settings);
    delay(5);
    return;
  }
  bool restore = wasNotifying;
  if (wasNotifying) {
    wasNotifying = false;
    g_carousel.credit(g_notifyMode.heldMs());
  }
#else
  const bool restore = false;
#endif

  DisplayMode* m = activeMode(g_settings);
#if WITH_HA
  // Before the page draws, so the Home Assistant page finds its store.
  g_onScreenMode = m ? m->modeConst() : 0xFF;
  if (g_onScreenMode == MODE_HA && g_haTlsReleased) {
    g_haTlsReleased = false;
    haStoreSync(haStoreShown(g_settings));
  }
#endif
  if (m) {
    platformLoopStage(LOOP_STAGE_MODE, m->modeConst());
    if (restore) m->wake(g_settings);
    m->service(g_settings);
  }

  platformLoopStage(LOOP_STAGE_IDLE);
  delay(5);
}
