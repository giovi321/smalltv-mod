#pragma once
#include "Mode.h"
#include "MinerData.h"

struct MinerStats {
  uint32_t attempts = 0, successes = 0, elapsed = 0, lastGood = 0;
  int http = 0;
  unsigned bytes = 0, heap = 0;
};

class MinerMode : public DisplayMode {
 public:
  const char* id() const override { return "miner"; }
  uint8_t modeConst() const override { return MODE_MINER; }
  void invalidate(const Settings& s) override;
  void wake(const Settings&) override { repaint_ = true; }
  void service(const Settings& s) override;
  void ack() { if (alert_.pending) { alert_.pending = false; repaint_ = true; } }
  const MinerStats& stats() const { return stats_; }
  const char* error() const { return reason_; }
 private:
  MinerStats stats_;
  miner::Reading data_;
  miner::Alert alert_;
  char host_[16] = {};
  char reason_[24] = {};
  uint8_t failures_ = 0;
  uint8_t frame_ = 0;
  uint32_t frameAt_ = 0;
  uint32_t last_ = 0;
  bool tried_ = false, online_ = false, repaint_ = true;
};
extern MinerMode g_minerMode;
