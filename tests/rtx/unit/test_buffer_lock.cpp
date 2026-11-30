#include <cstdio>

#include "../../../src/d3d9/rtx_fork_buffer_lock.h"

int main() {
  using namespace dxvk;
  int failures = 0;
  auto check = [&](bool passed, const char* description) {
    if (!passed) {
      std::fprintf(stderr, "Failed: %s\n", description);
      ++failures;
    }
  };

  // Exhaust the legacy predicate, including READONLY after a GPU write and NOOVERWRITE.
  for (unsigned flags = 0; flags < 64; ++flags) {
    const bool gpuWritten = flags & 1;
    const bool readOnly = flags & 2;
    const bool noOverwrite = flags & 4;
    const bool direct = flags & 8;
    const bool overlaps = flags & 16;
    const bool staged = flags & 32;
    const bool legacySkip = (!gpuWritten && (staged || readOnly || (!overlaps && !direct))) || noOverwrite;
    const BufferLockHazards hazards { gpuWritten, direct, staged, overlaps, !overlaps };
    check(hazards.needsProbe(false, readOnly, noOverwrite) == !legacySkip,
      "legacy range and lock flags");
  }

  const BufferLockHazards captureOnly { false, false, false, false, true };
  check(captureOnly.needsProbe(true, false, false), "borrow outside the uploaded range");
  check(!captureOnly.needsProbe(true, true, false), "readers can share the mapping");
  check(!captureOnly.needsProbe(true, false, true), "NOOVERWRITE promise");
  const BufferLockHazards privateUpload { false, false, true, true, false };
  check(!privateUpload.needsProbe(true, false, false), "staged upload reads its private copy");
  const BufferLockHazards transition { false, false, true, false, true };
  check(transition.needsProbe(true, false, false), "a read predating the staging transition");
  const BufferLockHazards direct { false, true, false, false, false };
  check(direct.needsProbe(true, false, false), "direct raster input");
  const BufferLockHazards writeback { true, false, true, false, false };
  check(writeback.needsProbe(true, true, false), "read-only lock after ProcessVertices");

  check(!bufferLockWaitTarget(true, 0, 0, false), "never submitted");
  check(!bufferLockWaitTarget(true, 7, 7, false), "last use just retired");
  check(!bufferLockWaitTarget(true, 5, 17, false), "retired ring slot with unrelated work queued");
  check(bufferLockWaitTarget(true, 18, 17, false) == 18, "unpublished GPU use");
  check(bufferLockWaitTarget(true, 18, 17, true) == 18, "old GPU use still busy while next use is queued");
  check(bufferLockWaitTarget(true, 5, 17, true) == 5, "GPU still reading a retired chunk");
  check(bufferLockWaitTarget(false, 5, 17, false) == UINT64_MAX, "disable on a warm slot");
  check(bufferLockWaitTarget(false, 18, 17, true) == UINT64_MAX, "disable with queued work");
  check(!needsCsChunkFlush(5, 17), "leave an unrelated open chunk alone");
  check(!needsCsChunkFlush(17, 17), "wait for dispatched chunk without submitting another");
  check(needsCsChunkFlush(18, 17), "submit last use in the open chunk");
  check(needsCsChunkFlush(UINT64_MAX, 17), "full drain submits the open chunk");

  BufferLockFrames frames(0);
  check(frames.waitTarget(3) == 3, "same-frame lock stops at its own command");
  frames.draw(3);
  frames.inject(5);
  check(frames.waitTarget(3, 3) == 5, "a queued mid-frame screenshot injection reads its captured streams");
  check(frames.waitTarget(3) == 3, "a buffer used only for upload has no injection dependency");
  check(frames.waitTarget(6, 6) == 6, "draw submitted after a screenshot injection");
  frames.closeFrame(8, 3);
  frames.closeFrame(15, 4);
  check(frames.waitTarget(0) == 0, "an unused mapping has no frame dependency");
  check(frames.waitTarget(3) == 8, "a retired draw still needs its unfinished frame end");
  check(frames.waitTarget(8) == 8, "last command of the first frame");
  check(frames.waitTarget(9) == 15, "next frame uses its own present");
  check(frames.waitTarget(16) == 16, "current frame has no dependency on a future present");
  for (uint64_t end = 20; end <= 100; end += 5) {
    frames.closeFrame(end, 4);
  }
  check(frames.waitTarget(3) == 8, "a backlog cannot evict a pending frame end");
  frames.closeFrame(105, 99);
  check(!bufferLockWaitTarget(true, frames.waitTarget(3), 99, false), "old ring slot skips both waits");
  check(frames.waitTarget(97) == 100, "retiring older frames keeps the next pending boundary");
  check(!frames.ready(2, 0), "an off-on toggle invalidates tracking even between two locks");
  frames.restart(2, 108, 7);
  check(!frames.ready(2, 6), "use legacy waits while the untracked frame is in flight");
  check(frames.ready(2, 7), "restore scoped waits when the untracked frame retires");
  frames.closeFrame(114, 108);
  check(frames.waitTarget(110) == 114, "first fully tracked frame after re-enabling");

  BufferLockFrames replay(0);
  replay.draw(6);
  replay.closeFrame(8, 8);
  replay.draw(12);
  check(replay.queuedReader(6, 10, false, false) == 0, "later unrelated geometry leaves an older ring slot alone");
  check(replay.queuedReader(6, 10, true, false) == 12, "delayed sky can replay on the next main-camera draw");
  check(replay.queuedReader(10, 8, false, false) == 12, "a later same-frame hit can read the first BLAS input");
  replay.inject(14);
  check(replay.queuedReader(6, 10, false, true) == 14, "a pending USD capture can export a retained skinned pose");
  replay.draw(16);
  check(replay.queuedReader(6, 10, false, false) == 16, "a post-injection draw can reuse an anti-culled BLAS");
  check(!planMappingWrite(8, 12, 12, 3, false).preserve, "retired implicit reader needs no preservation");
  check(!planMappingWrite(8, 12, 8, 2, false).preserve, "no retained view exists after publishing the last draw");
  check(!planMappingWrite(14, 12, 8, 3, false).preserve, "the nominal wait already includes the implicit reader");
  const auto writable = planMappingWrite(8, 12, 8, 3, false);
  check(writable.sequence == 8 && writable.preserve, "preserve the queued reader's bytes without waiting for later work");
  const auto pinned = planMappingWrite(8, 12, 8, 3, true);
  check(pinned.sequence == 12 && !pinned.preserve, "an exposed pointer waits through its queued reader");

  BufferLockStatistics stats;
  using namespace std::chrono_literals;
  const BufferLockStatistics::Clock::time_point start {};
  check(!stats.report(start), "no empty report");
  BufferLockCounts device;
  device.record({});
  device.record({ true, true, true });
  device.record({ true, false, false, true });
  stats.add(device);
  const auto first = stats.report(start);
  check(first && first->noWait == 1 && first->csWait == 2 && first->gpuWait == 1 && first->staged == 1 && first->preserved == 1,
    "count a lock once per wait type and count only a staging transition");
  BufferLockCounts secondDevice;
  secondDevice.record({ false, true, false });
  stats.add(secondDevice);
  check(!stats.report(start + 9999ms), "throttle changed counters for ten seconds");
  const auto second = stats.report(start + 10s);
  check(second && !second->noWait && !second->csWait && second->gpuWait == 1 && !second->staged && !second->preserved,
    "report only deltas since the previous line");
  check(!stats.report(start + 30s), "stay silent while idle");
  return failures ? 1 : 0;
}
