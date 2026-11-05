/* Copyright (c) 2026 native-loader contributors. SPDX-License-Identifier: MIT */
#pragma once
#include <string>
#include <string_view>
#include "rtx_option.h"

namespace dxvk {
  // Mods that hold generated fallbacks (the RTX fixes' ToPBR writes ~gmod_topbr) must never win over an
  // authored mod: whatever their folder names sort as, a listed mod ranks after every other mod for
  // material, mesh and light lookups (the first mod that has a replacement wins) and before them for asset
  // search paths (the last path wins). Mods load and reload independently, so this holds for a pack added
  // or hot-reloaded after the fallback wrote its material too.
  class RtxFallbackMods {
  public:
    RTX_OPTION("rtx.gmod", std::string, fallbackMods, "~gmod_topbr",
      "Comma-separated mod folder names holding generated fallback replacements. Every other mod wins over them. Names match without case.");

    // Whether folderName (UTF-8) is one of the comma-separated names in list, ignoring ASCII case and
    // the spaces around each name. Pure, for the unit test.
    static bool listed(std::string_view folderName, std::string_view list) {
      auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
      auto trim = [](std::string_view s) {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        return s;
      };
      folderName = trim(folderName);
      if (folderName.empty()) return false;
      while (!list.empty()) {
        const size_t comma = list.find(',');
        const std::string_view name = trim(list.substr(0, comma));
        if (name.size() == folderName.size()) {
          bool same = true;
          for (size_t i = 0; same && i < name.size(); ++i) same = lower(name[i]) == lower(folderName[i]);
          if (same) return true;
        }
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
      }
      return false;
    }

    static bool isFallback(std::string_view folderName) {
      // R19: copied under the update mutex (getCopy); the menu's mod rescan calls this on the game's thread.
      const std::string list = fallbackModsObject().getCopy();
      return listed(folderName, list);
    }
  };
}
