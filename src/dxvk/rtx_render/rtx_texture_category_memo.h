/* SPDX-License-Identifier: MIT */
#pragma once

#include <array>
#include <cstdint>

namespace dxvk {

  enum class TextureCategoryPath { Direct, Miss, Hit };

  class TextureCategoryMemo {
  public:
    const uint32_t* find(uint64_t hash, bool camera) const {
      const auto& entry = m_entries[index(hash, camera)];
      return entry.valid && entry.hash == hash && entry.camera == camera ? &entry.flags : nullptr;
    }

    void store(uint64_t hash, bool camera, uint32_t flags) {
      m_entries[index(hash, camera)] = { hash, flags, camera, true };
    }

    void clear() {
      m_entries.fill({});
    }

  private:
    struct Entry {
      uint64_t hash;
      uint32_t flags;
      bool camera;
      bool valid;
    };

    static constexpr uint32_t kCapacity = 1024;
    static uint32_t index(uint64_t hash, bool camera) {
      return uint32_t(hash ^ (hash >> 32) ^ uint32_t(camera)) % kCapacity;
    }

    std::array<Entry, kCapacity> m_entries {};
  };

}
