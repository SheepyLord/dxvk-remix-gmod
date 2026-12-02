/*
* Copyright (c) 2026, the GMod native loader project. MIT licence, as the runtime this file belongs to.
*/
// Which executable names are Garry's Mod's game (ADR 0308 of the GMod native loader project).
// Standalone: cl /EHsc /std:c++17 /W4 /WX test_gmod_exe_name.cpp

#include "../../../src/util/util_gmod_exe.h"

#include <cstdio>

using dxvk::env::isGarrysModExeName;

namespace {
  int g_checks = 0;
  int g_failures = 0;

  void check(bool condition, const char* what, int line) {
    ++g_checks;
    if (!condition) {
      ++g_failures;
      std::printf("FAIL line %d: %s\n", line, what);
    }
  }
#define CHECK(condition) check((condition), #condition, __LINE__)
}

int main() {
  // The x86-64 branch's game, and the main, prerelease and dev branches' 64-bit game.
  CHECK(isGarrysModExeName("gmod.exe"));
  CHECK(isGarrysModExeName("gmod_win64.exe"));
  // Windows compares names without case.
  CHECK(isGarrysModExeName("GMod.exe"));
  CHECK(isGarrysModExeName("GMOD_WIN64.EXE"));
  // A later rename of the same kind.
  CHECK(isGarrysModExeName("gmod_x64.exe"));
  CHECK(isGarrysModExeName("gmod_.exe"));
  CHECK(isGarrysModExeName("gmod64.exe"));
  // Other programs, among them the game's own tools and other Source games.
  CHECK(!isGarrysModExeName("hl2.exe"));
  CHECK(!isGarrysModExeName("hlmv.exe"));
  CHECK(!isGarrysModExeName("gmodx.exe"));
  CHECK(!isGarrysModExeName("gmpublish.exe"));
  CHECK(!isGarrysModExeName("srcds_win64.exe"));
  CHECK(!isGarrysModExeName("mygmod.exe"));
  CHECK(!isGarrysModExeName("gmod"));
  CHECK(!isGarrysModExeName("gmod.exe.bak"));
  CHECK(!isGarrysModExeName("gmod.dll"));
  CHECK(!isGarrysModExeName(".exe"));
  CHECK(!isGarrysModExeName(""));

  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
