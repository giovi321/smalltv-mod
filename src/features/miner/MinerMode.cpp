#include "config.h"
#if WITH_MINER
#include "MinerMode.h"
#include "Platform.h"
#include "MinerBody.h"
#include "Gfx.h"
#include <Arduino_GFX_Library.h>

MinerMode g_minerMode;

namespace {
// A temporary gap in a TCP reply is not EOF. Bound the entire body read,
// including chunk headers, even when the peer keeps trickling data.
struct MinerSource {
  Client& client;
  uint32_t start;
  bool closed() { return !client.connected() && !client.available(); }
  int get() {
    while (uint32_t(millis()-start) < 4500UL) {
      int c = client.read();
      if (c >= 0) return c;
      if (closed()) break;
      delay(1);
    }
    return -1;
  }
};

// Pass a Stream& to ArduinoJson so it can share the ticker's parser.
class MinerStream : public Stream {
 public:
  miner::Body<MinerSource> body;
  MinerStream(MinerSource& source, int length, bool chunked) : body(source,length,chunked) {}
  int available() override { return 0; }
  int peek() override { return -1; }
  size_t write(uint8_t) override { return 0; }
  int read() override { return body.read(); }
  size_t readBytes(char* dst, size_t n) override { return body.readBytes(dst,n); }
};

bool fetchMiner(const char* host, miner::Reading& next, char* reason, size_t size, MinerStats& stats) {
  reason[0] = 0;
  stats.http = 0;
  stats.bytes = 0;
  stats.heap = ESP.getFreeHeap();
  if (WiFi.status() != WL_CONNECTED) { strlcpy(reason,"No WiFi",size); return false; }
  if (stats.heap < 16000) { strlcpy(reason,"Low heap",size); return false; }
  WiFiClient client;
  client.setTimeout(4500);
  HTTPClient http;
  http.useHTTP10(false);
  const char* headers[] = {"Transfer-Encoding"};
  http.collectHeaders(headers, 1);
  http.setReuse(false);
  http.setTimeout(4500);
  if (!http.begin(client, String("http://") + host + "/api/system/info")) {
    strlcpy(reason,"HTTP init",size);
    return false;
  }
  bool ok = false;
  const int code = stats.http = http.GET();
  if (code != 200) snprintf(reason,size,"HTTP %d",code);
  else {
    MinerSource source{http.getStream(), millis()};
    const bool chunked = http.header("Transfer-Encoding").equalsIgnoreCase("chunked");
    MinerStream stream(source, http.getSize(), chunked);
    const char* error = "Bad framing";
    ok = miner::decode(static_cast<Stream&>(stream),next,&error) && stream.body.finish();
    stats.bytes = stream.body.bytes();
    if (!ok) snprintf(reason,size,"%.15s %uB",error,stats.bytes);
  }
  http.end();
  return ok;
}

uint16_t level(float v, float warn, float high, uint16_t normal) {
  return !isfinite(v) ? C_GRAY : v >= high ? C_RED : v >= warn ? C_YELLOW : normal;
}

void row(Arduino_GFX* g, int y, const char* label, float value, const char* unit,
         uint16_t color, bool two = false) {
  char buf[20] = "--";
  if (isfinite(value)) snprintf(buf, sizeof(buf), two ? "%.2f%s" : "%.1f%s", value, unit);
  uint8_t size = gfxFitSize(buf, 142, 2);
  g->drawFastHLine(4, y-6, 232, gfxTint(0x443B));
  g->setTextSize(2);
  g->setTextColor(C_WHITE);
  g->setCursor(6, y);
  g->print(label);
  g->setTextSize(size);
  g->setTextColor(isfinite(value) ? color : C_GRAY);
  g->setCursor(234-gfxTextW(buf,size), y);
  g->print(buf);
}

// The coin and warning stay fixed. Erase only the preceding sparks, never
// the whole screen on a frame tick. No GIF decoder or framebuffer needed.
void sparks(Arduino_GFX* g, uint8_t frame, bool erase) {
  static const int8_t wave[] = {0,6,11,15,16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6};
  static const uint16_t palette[] = {0x07FF,0xFAF2,0xFD20,0xAF5F};
  for (int j = 0; j < 4; ++j) {
    int t = (frame + j*8) % 32;
    int x = j%2 ? 217 : 21, y = j<2 ? 30 : 113;
    uint16_t color = erase ? C_BLACK : gfxTint(palette[j]);
    if (t < 8) {
      g->fillRect(x,y+42-6*t,2,5,color);
    } else if (t < 28) {
      int u = t-8;
      for (int i = 0; i < 16; ++i) {
        int r = (i%2 ? 13 : 19)*u/(u+3);
        int size = u<5 ? 3 : u<14 ? 2 : 1;
        g->fillRect(x+r*wave[i]/16,y+r*wave[(i+4)%16]/16+u*u/18,size,size,color);
      }
    }
  }
}

void shine(Arduino_GFX* g, uint8_t frame, uint16_t color) {
  int col = (frame%16)/2;
  if (col >= 5) return;
  g->setTextSize(5);
  g->setTextColor(color);
  g->setCursor(45+30*col,59);
  g->print("BLOCK"[col]);
  g->setCursor(45+30*col,103);
  g->print("FOUND"[col]);
}

void celebrate(Arduino_GFX* g, bool full, uint8_t frame) {
  const uint16_t gold = gfxTint(0xFD20);
  if (full) {
    g->fillScreen(C_BLACK);
    g->fillCircle(120,28,22,gold);
    g->fillCircle(120,28,19,gfxTint(0xA240));
    gfxDrawCentered("B",18,3,C_WHITE);
    for (int x : {115,122}) {
      g->drawFastVLine(x,14,4,C_WHITE);
      g->drawFastVLine(x,39,4,C_WHITE);
    }
    gfxDrawCentered("BLOCK",59,5,gold);
    gfxDrawCentered("FOUND",103,5,gold);
    g->drawFastHLine(32,178,176,gfxTint(0x354A));
    gfxDrawCentered("Check pool",186,3,C_WHITE);
    gfxDrawCentered("Not confirmed",215,2,gfxTint(0x867F));
  } else {
    const uint8_t prev = uint8_t(frame-1);
    sparks(g,prev,true);
    if (!(frame%2)) shine(g,prev,gold);
  }
  sparks(g,frame,false);
  if (full || !(frame%2)) shine(g,frame,C_WHITE);
}

void paint(const miner::Reading& r, bool online, bool stale, bool full, const char* reason) {
  Arduino_GFX* g = gfxDev();
  if (!g) return;
  if (full || !online) g->fillScreen(C_BLACK);
  const uint16_t gold = gfxTint(0xFD20), sky = gfxTint(0x867F);
  if (full || !online) {
    g->fillCircle(47, 18, 14, gold);
    g->setTextSize(2);
    g->setTextColor(C_WHITE);
    g->setCursor(42,11);
    g->print("B");
    for (int x : {44,49}) {
      g->drawFastVLine(x, 8, 3, C_WHITE);
      g->drawFastVLine(x, 25, 3, C_WHITE);
    }
    gfxDrawCentered("AxeOS", 7, 3, C_WHITE);
  }
  g->fillCircle(187,18,5,online ? (stale ? C_YELLOW : C_GREEN) : C_RED);
  if (!online) {
    gfxDrawCentered("OFFLINE", 86, 4, C_RED);
    gfxDrawCentered(reason, 153, gfxFitSize(reason,230,2), C_WHITE);
    return;
  }
  char buf[32];
  snprintf(buf,sizeof(buf),"%.2f",r.th);
  const uint8_t sz = gfxFitSize(buf,156,6);
  int x = (240 - gfxTextW(buf,sz) - 80)/2;
  if (!full) g->fillRect(0,36,240,72,C_BLACK);
  g->setTextColor(r.th > 0 ? C_GREEN : C_RED);
  g->setTextSize(sz);
  g->setCursor(x,39);
  g->print(buf);
  g->setTextSize(3);
  g->setTextColor(C_WHITE);
  g->setCursor(x+gfxTextW(buf,sz)+8,55);
  g->print("TH/s");
  if (stale) snprintf(buf,sizeof(buf),"STALE %.11s",reason);
  else snprintf(buf,sizeof(buf),"%.11s - 10 MIN",r.model);
  gfxDrawCentered(buf,89,2,stale ? C_YELLOW : sky);
  if (!full) for (int i=0;i<5;++i) g->fillRect(87,115+i*25,151,17,C_BLACK);
  row(g,115,"ASIC",r.asic," C",level(r.asic,65,70,C_GREEN));
  row(g,140,"VRM",r.vrm," C",level(r.vrm,70,80,C_GREEN));
  row(g,165,"POWER",r.watts," W",C_WHITE);
  row(g,190,"PING",r.ping," ms",level(r.ping,80,150,gfxTint(0x07FF)));
  row(g,215,"REJECT",r.rejects,"%",level(r.rejects,1,2,C_GREEN),true);
}
} // namespace

void MinerMode::invalidate(const Settings& s) {
  if (strcmp(host_,s.minerIP)) {
    strlcpy(host_,s.minerIP,sizeof(host_));
    alert_ = miner::Alert{};
    tried_ = online_ = false;
    failures_ = 0;
    stats_ = MinerStats{};
    reason_[0] = 0;
  }
  if (!s.minerAlerts) alert_.pending = false;
  repaint_ = true;
}

void MinerMode::service(const Settings& s) {
  if (strcmp(host_,s.minerIP)) invalidate(s);
  if (!miner::localIP(host_)) {
    if (repaint_) gfxMessage("Miner IP", "Set in AxeOS tab", C_YELLOW);
    repaint_ = false;
    return;
  }
  const uint32_t interval = failures_ && failures_ < 3 ? 3000UL : uint32_t(s.minerPoll)*1000UL;
  if (!tried_ || millis()-last_ >= interval) {
    miner::Reading next;
    const uint32_t start = millis();
    ++stats_.attempts;
    bool ok = fetchMiner(host_,next,reason_,sizeof(reason_),stats_);
    stats_.elapsed = millis() - start;
    if (ok) {
      ++stats_.successes;
      stats_.lastGood = millis();
      data_ = next;
      const bool wasPending = alert_.pending;
      alert_.observe(next,s.minerAlerts);
      repaint_ |= wasPending != alert_.pending;
    }
    if (ok) failures_ = 0;
    else if (failures_ < 3) ++failures_;
    const bool visible = ok || (online_ && failures_ < 3 && millis()-stats_.lastGood <= 120000UL);
    repaint_ |= visible != online_;
    online_ = visible;
    tried_ = true;
    last_ = millis();
  } else if (!repaint_ && !alert_.pending) return;
  if (alert_.pending) {
    const uint32_t now = millis();
    if (!repaint_ && now-frameAt_ < 65UL) return;
    Arduino_GFX* g = gfxDev();
    if (!g) return;
    if (repaint_) frame_ = 0;
    celebrate(g,repaint_,frame_++);
    frameAt_ = now;
  } else {
    paint(data_,online_,failures_ != 0,repaint_,reason_);
  }
  repaint_ = false;
}
#endif
