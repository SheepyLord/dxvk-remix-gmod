/* SPDX-License-Identifier: MIT */
#include <array>
#include <cstdio>
#include <limits>
#include <random>
#include <unordered_set>

#include "../../../src/dxvk/rtx_render/rtx_texture_category_memo.h"

int main() {
  dxvk::TextureCategoryMemo memo;
  std::array<std::unordered_set<uint64_t>, 28> sets;
  std::array<uint64_t, 128> hashes;
  std::mt19937_64 random(0x76af);
  for (auto& hash : hashes) {
    hash = random();
  }
  hashes[0] = 0;
  hashes[1] = 1024;
  hashes[2] = std::numeric_limits<uint64_t>::max();

  for (auto& set : sets) {
    for (auto hash : hashes) {
      if (random() % 4 == 0) {
        set.insert(hash);
      }
    }
  }
  for (uint32_t round = 0; round < 32; ++round) {
    for (uint32_t draw = 0; draw < 2048; ++draw) {
      const uint64_t hash = hashes[random() % hashes.size()];
      const bool camera = (random() & 1) != 0;
      uint32_t expected = camera ? 1u << 31 : 0;
      for (uint32_t bit = 0; bit < sets.size(); ++bit) {
        if (sets[bit].count(hash)) {
          expected |= 1u << bit;
        }
      }
      if (!memo.find(hash, camera)) {
        memo.store(hash, camera, expected);
      }
      if (*memo.find(hash, camera) != expected) {
        std::fprintf(stderr, "Wrong category mask in round %u, draw %u\n", round, draw);
        return 1;
      }
    }
    for (auto& set : sets) {
      const uint64_t hash = hashes[random() % hashes.size()];
      if (!set.erase(hash)) {
        set.insert(hash);
      }
    }
    memo.clear();
    for (auto hash : hashes) {
      if (memo.find(hash, false) || memo.find(hash, true)) {
        std::fputs("An invalidated entry survived\n", stderr);
        return 1;
      }
    }
  }
  return 0;
}
