#include <cstdio>
#include <thread>

#include "../../../src/dxvk/rtx_render/rtx_game_render_target.h"

int main() {
  using namespace dxvk;
  int failures = 0;
  auto check = [&](bool passed, const char* message) {
    if (!passed) {
      std::fprintf(stderr, "Failed: %s\n", message);
      ++failures;
    }
  };

  GameTargetLog log;
  GameTargetSnapshot data;
  data.bytes = 16;
  auto small = log.add(data);
  data.bytes = 64;
  auto large = log.add(data);
  auto equal = log.add(data);
  auto rows = log.snapshot();
  check(rows.size() == 3 && rows[0].id == 2 && rows[1].id == 3 && rows[2].id == 1,
    "unused targets sorted by logical bytes, with stable identities for identical descriptors");
  check(rows[0].uses[size_t(GameTargetUse::BindColor)].count == 0, "creation is not a bind");

  std::thread capture([&] {
    for (uint64_t frame = 100; frame > 0; --frame) {
      large->record(GameTargetUse::CaptureColor, frame);
    }
  });
  large->record(GameTargetUse::BindColor, 0);
  large->record(GameTargetUse::BindColor, 7);
  large->record(GameTargetUse::CaptureColor, 0);
  capture.join();
  large->setImageBytes(128);
  rows = log.snapshot();
  const auto& bind = rows[0].uses[size_t(GameTargetUse::BindColor)];
  const auto& read = rows[0].uses[size_t(GameTargetUse::CaptureColor)];
  check(bind.first == 0 && bind.count == 2 && bind.last == 7, "first use in frame zero and repeated binds");
  check(read.first == 0 && read.count == 101 && read.last == 100, "concurrent reads can arrive out of frame order");
  check(rows[0].bytes == 64 && rows[0].imageBytes == 128, "logical and allocated bytes are independent");

  auto queued = small;
  small->release();
  small.reset();
  check(log.snapshot().back().released, "queued capture retains its released target's record");
  queued->record(GameTargetUse::CaptureDepth, 12);
  queued.reset();
  check(log.snapshot().back().uses[size_t(GameTargetUse::CaptureDepth)].last == 12, "final row includes queued use");
  check(log.snapshot().size() == 2, "finished targets retire after one final row");
  const auto now = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  check(log.reportDue(now) && !log.reportDue(now + std::chrono::seconds(9)) &&
    log.reportDue(now + std::chrono::seconds(10)), "ten second reporting cadence");
  return failures ? 1 : 0;
}
