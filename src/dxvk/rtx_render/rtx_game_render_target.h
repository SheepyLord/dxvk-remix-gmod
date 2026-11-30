#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace dxvk {

  enum class GameTargetUse {
    BindColor, BindDepth, SetTexture, StretchSrc, StretchDst, ReadbackSrc, ReadbackDst,
    ColorFill, Clear, UpdateSurface, UpdateTexture, Lock, ResolveDepthSrc, ResolveDepthDst,
    RaytracedTarget, RaytracedMaterial, CaptureColor, CaptureDepth, RenderingOutput, VkImage, Preview,
    Count
  };

  struct GameTargetCount {
    uint64_t first = 0;
    uint64_t last = 0;
    uint64_t count = 0;

    void record(uint64_t frame) {
      first = count ? std::min(first, frame) : frame;
      last = std::max(last, frame);
      ++count;
    }
  };

  struct GameTargetSnapshot {
    std::array<GameTargetCount, size_t(GameTargetUse::Count)> uses = {};
    uint64_t id = 0;
    uint64_t created = 0;
    uint64_t bytes = 0;
    uint64_t imageBytes = 0;
    uint32_t width = 0, height = 0, depth = 0, layers = 0, levels = 0, samples = 0;
    uint32_t format = 0, usage = 0, type = 0;
    bool released = false;
  };

  class GameTargetRecord {
  public:
    explicit GameTargetRecord(const GameTargetSnapshot& initial) : m_data(initial) { }

    void record(GameTargetUse use, uint64_t frame) {
      std::lock_guard lock(m_mutex);
      m_data.uses[size_t(use)].record(frame);
    }

    void setImageBytes(uint64_t bytes) {
      std::lock_guard lock(m_mutex);
      m_data.imageBytes = bytes;
    }

    void release() {
      std::lock_guard lock(m_mutex);
      m_data.released = true;
    }

    GameTargetSnapshot snapshot() const {
      std::lock_guard lock(m_mutex);
      return m_data;
    }

  private:
    GameTargetSnapshot m_data;
    mutable std::mutex m_mutex;
  };

  class GameTargetLog {
  public:
    std::shared_ptr<GameTargetRecord> add(GameTargetSnapshot data) {
      std::lock_guard lock(m_mutex);
      data.id = ++m_lastId;
      return m_records.emplace_back(std::make_shared<GameTargetRecord>(data));
    }

    bool reportDue(std::chrono::steady_clock::time_point now) {
      std::lock_guard lock(m_mutex);
      if (now < m_nextReport) {
        return false;
      }
      m_nextReport = now + std::chrono::seconds(10);
      return true;
    }

    std::vector<GameTargetSnapshot> snapshot() {
      std::vector<GameTargetSnapshot> rows;
      {
        std::lock_guard lock(m_mutex);
        rows.reserve(m_records.size());
        m_records.erase(std::remove_if(m_records.begin(), m_records.end(), [&](const auto& record) {
          rows.push_back(record->snapshot());
          // An already queued capture can outlive the game's last COM reference.
          return record.use_count() == 1;
        }), m_records.end());
      }
      std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.bytes != b.bytes ? a.bytes > b.bytes : a.id < b.id;
      });
      return rows;
    }

  private:
    std::mutex m_mutex;
    std::vector<std::shared_ptr<GameTargetRecord>> m_records;
    std::chrono::steady_clock::time_point m_nextReport = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    uint64_t m_lastId = 0;
  };
}
