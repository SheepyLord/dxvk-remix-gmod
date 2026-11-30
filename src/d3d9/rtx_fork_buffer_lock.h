#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace dxvk {

  class BufferLockFrames {
  public:
    explicit BufferLockFrames(uint64_t revision) : m_revision(revision) { }

    uint64_t revision() const { return m_revision; }
    uint64_t resumeSubmission() const { return m_resumeSubmission; }

    void restart(uint64_t revision, uint64_t frameEnd, uint64_t submission) {
      m_revision = revision;
      m_resumeSubmission = submission;
      m_retiredEnd = frameEnd;
      m_injection = 0;
      m_lastDraw = 0;
      m_postInjectionDraw = 0;
      m_ends.clear();
    }

    bool ready(uint64_t revision, uint64_t completedSubmission) {
      if (revision != m_revision || completedSubmission < m_resumeSubmission) {
        return false;
      }
      m_resumeSubmission = 0;
      return true;
    }

    void closeFrame(uint64_t end, uint64_t executed) {
      m_injection = 0;
      if (end <= executed) {
        m_retiredEnd = end;
        m_ends.clear();
        return;
      }
      m_ends.push_back(end);
      const auto pending = std::upper_bound(m_ends.begin(), m_ends.end(), executed);
      if (pending != m_ends.begin()) {
        m_retiredEnd = *(pending - 1);
        m_ends.erase(m_ends.begin(), pending);
      }
    }

    void inject(uint64_t sequence) { m_injection = sequence; }

    void draw(uint64_t sequence) {
      m_lastDraw = sequence;
      if (m_injection) {
        m_postInjectionDraw = sequence;
      }
    }

    uint64_t lastFrameEnd() const { return m_ends.empty() ? m_retiredEnd : m_ends.back(); }
    uint64_t injection() const { return m_injection; }

    uint64_t queuedReader(uint64_t lastCapture, uint64_t flush,
                          bool mayReplay, bool mayExport) const {
      const uint64_t end = lastFrameEnd();
      if (mayReplay) {
        return std::max({m_lastDraw, flush, end, m_injection});
      }
      // Same-frame BLAS hits can consult the original input of the first matching draw.
      const uint64_t cachedDraw = lastCapture > end ? m_lastDraw : m_postInjectionDraw;
      return mayExport ? std::max({cachedDraw, end, m_injection}) : cachedDraw;
    }

    uint64_t waitTarget(uint64_t lastUse, uint64_t lastCapture = 0) const {
      if (lastCapture > lastFrameEnd() && lastCapture <= m_injection) {
        return std::max(lastUse, m_injection);
      }
      if (lastUse <= m_retiredEnd || m_ends.empty() || lastUse > m_ends.back()) {
        return lastUse;
      }
      return *std::lower_bound(m_ends.begin(), m_ends.end(), lastUse);
    }

  private:
    // Retain every unfinished frame, even when a stalled CS falls behind the normal present latency.
    std::vector<uint64_t> m_ends;
    uint64_t m_retiredEnd = 0;
    uint64_t m_injection = 0;
    uint64_t m_lastDraw = 0;
    uint64_t m_postInjectionDraw = 0;
    uint64_t m_revision;
    uint64_t m_resumeSubmission = 0;
  };

  struct BufferLockWaits {
    bool cs = false;
    bool gpu = false;
    bool staged = false;
    bool preserved = false;
  };

  struct BufferLockCounts {
    uint64_t noWait = 0;
    uint64_t csWait = 0;
    uint64_t gpuWait = 0;
    uint64_t staged = 0;
    uint64_t preserved = 0;

    void record(const BufferLockWaits& waits) {
      noWait += !waits.cs && !waits.gpu;
      csWait += waits.cs;
      gpuWait += waits.gpu;
      staged += waits.staged;
      preserved += waits.preserved;
    }
  };

  class BufferLockStatistics {
  public:
    using Clock = std::chrono::steady_clock;

    void add(const BufferLockCounts& counts) {
      m_counts.noWait += counts.noWait;
      m_counts.csWait += counts.csWait;
      m_counts.gpuWait += counts.gpuWait;
      m_counts.staged += counts.staged;
      m_counts.preserved += counts.preserved;
    }

    std::optional<BufferLockCounts> report(Clock::time_point now) {
      if (!m_counts.noWait && !m_counts.csWait && !m_counts.gpuWait) {
        return std::nullopt;
      }
      if (now < m_nextReport) {
        return std::nullopt;
      }
      const BufferLockCounts counts = m_counts;
      m_counts = {};
      m_nextReport = now + std::chrono::seconds(10);
      return counts;
    }

  private:
    BufferLockCounts m_counts;
    Clock::time_point m_nextReport {};
  };

  struct BufferLockHazards {
    bool gpuWritten;
    bool direct;
    bool staged;
    bool uploadOverlap;
    bool mappingOverlap;

    constexpr bool needsProbe(bool scoped, bool readOnly, bool noOverwrite) const {
      const bool reads = scoped ? direct || mappingOverlap : !staged && (direct || uploadOverlap);
      return !noOverwrite && (gpuWritten || (!readOnly && reads));
    }
  };

  // No target means that the CS has published all uses and the mapping is idle.
  constexpr std::optional<uint64_t> bufferLockWaitTarget(
          bool scoped, uint64_t lastUse, uint64_t executed, bool inUse) {
    if (!scoped) {
      return UINT64_MAX;
    }
    if (lastUse > executed || inUse) {
      return lastUse;
    }
    return std::nullopt;
  }

  constexpr bool needsCsChunkFlush(uint64_t target, uint64_t dispatched) {
    return target > dispatched;
  }

  struct BufferMappingWrite {
    uint64_t sequence;
    bool preserve;
  };

  constexpr BufferMappingWrite planMappingWrite(uint64_t target, uint64_t reader, uint64_t executed,
                                                uint32_t references, bool fixedAddress) {
    // The D3D9 buffer and LockBuffer's local Rc each own one reference after the target has executed.
    if (reader <= target || reader <= executed || references <= 2) {
      return { target, false };
    }
    return fixedAddress ? BufferMappingWrite { reader, false } : BufferMappingWrite { target, true };
  }

}
