#include "config.h"
#if WITH_NOTIFY
#include "NotifyPack.h"
#include "NotifyStream.h"
#include "NotifyAnims.h"
#include "Gfx.h"
#include <LittleFS.h>
#include <Arduino_GFX_Library.h>
#include <memory>
#include <new>

namespace notifyPack {
Header installed = {};

// Use the same decoder for validation and playback, with one scanline of
// output. Only an active custom notification keeps a file and scratch space.
struct Player {
  File file;
  Scratch scratch;

  bool process(const Header& h, int frame, int x, int y, uint16_t accent) {
    return stream(file, h, scratch, frame, accent, [=](unsigned line, uint16_t* row, unsigned w) {
      gfxDev()->draw16bitRGBBitmap(x, y + line, row, w, 1);
    });
  }
};

static std::unique_ptr<Player> openPlayer(const char* path) {
  std::unique_ptr<Player> player(new (std::nothrow) Player);
  if (player) {
    player->file = LittleFS.open(path, "r");
    if (!player->file) player.reset();
  }
  return player;
}

bool load(const char* path, Header& result) {
  auto check = openPlayer(path);
  return check && check->file.read(reinterpret_cast<uint8_t*>(&result), sizeof(result)) == sizeof(result)
         && result.valid(check->file.size(), notifyAnimFind) && check->process(result, -1, 0, 0, 0);
}

static std::unique_ptr<Player> playing;

void stop() {
  playing.reset();
}

bool draw(unsigned frame, int x, int y, uint16_t accent) {
  if (!playing && room()) playing = openPlayer(Path);
  return playing && playing->process(installed, frame, x, y, accent);
}
}
#endif
