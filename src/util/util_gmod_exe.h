/*
* Copyright (c) 2026, the GMod native loader project. MIT licence, as the runtime this file belongs to.
*/
#pragma once

// Which executable names are Garry's Mod's game (ADR 0308 of the GMod native loader project).
//
// The x86-64 branch's 64-bit game is bin\win64\gmod.exe. The main, prerelease and dev branches keep theirs in
// the game folder as gmod_win64.exe, beside a 32-bit gmod.exe. The runtime's Garry's Mod behaviour (the wait for
// embedded Chromium, the managed texture defaults) was keyed on the first name alone, so on the other branches
// it was silently off. A later game update may rename the executable again: "gmod", or "gmod_" and anything,
// or "gmod" and a number, with ".exe", in any case, is the game.

#include <cctype>
#include <string>
#include <string_view>

namespace dxvk::env {

  inline bool isGarrysModExeName(std::string_view exeName) {
    std::string name(exeName);
    for (char& c : name)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    constexpr std::string_view suffix = ".exe";
    if (name.size() <= suffix.size() || name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0)
      return false;
    name.resize(name.size() - suffix.size());
    if (name.rfind("gmod", 0) != 0)
      return false;
    // "gmod", "gmod_<anything>", or "gmod" and a number ("gmod64")
    if (name.size() == 4 || name[4] == '_')
      return true;
    for (std::size_t i = 4; i < name.size(); ++i)
      if (!std::isdigit(static_cast<unsigned char>(name[i])))
        return false;
    return true;
  }

}
