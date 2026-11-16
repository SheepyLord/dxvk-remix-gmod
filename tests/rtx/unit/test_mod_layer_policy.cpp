/*
* Copyright (c) 2026, the GMod native loader project. MIT licence, as the runtime this file belongs to.
*/
// What a Remix Logic graph in a mod may do with option layers (runtime patch 0101 of the GMod native loader project):
// a config file only in its own folder below rtx-remix/mods, only rendering options, and a value that fails to parse
// refused instead of thrown. Standalone: cl /EHsc /std:c++17 /W4 /WX test_mod_layer_policy.cpp

#include "../../../src/dxvk/rtx_render/rtx_mod_layer_policy.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace dxvk::mod_layer_policy;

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

  const char* const kModFolder = "H:/Games/GarrysMod/rtx-remix/mods/mymod";
  const char* const kModsRoot = "H:\\Games\\GarrysMod\\rtx-remix\\mods";

  OptionFacts facts(const char* name, ValueKind kind) {
    OptionFacts option;
    option.name = name;
    option.kind = kind;
    return option;
  }

  OptionFacts ranged(const char* name, double minValue, double maxValue) {
    OptionFacts option = facts(name, ValueKind::Int);
    option.hasMin = true;
    option.hasMax = true;
    option.minValue = minValue;
    option.maxValue = maxValue;
    return option;
  }

  void testAuthoredPaths() {
    for (const char* allowed : { "opts.conf", "./opts.conf", "sub/opts.conf", "sub\\opts.conf", "../shared/opts.conf",
                                 "layers/indoor lighting.conf" }) {
      CHECK(authoredPathAllowed(allowed));
    }
    std::string reason;
    CHECK(!authoredPathAllowed("\\\\host\\share\\x.conf", &reason));
    CHECK(!reason.empty());
    for (const char* refused : { "", "/x.conf", "\\x.conf", "C:/x.conf", "c:\\x.conf", "C:x.conf", "//host/share/x.conf",
                                 "\\\\?\\C:\\x.conf", "\\\\.\\pipe\\x", "omniverse://host/x.conf", "file:x.conf",
                                 "opts.conf:stream", "op\tts.conf", "a|b.conf", "a*.conf", "a\"b.conf" }) {
      CHECK(!authoredPathAllowed(refused));
    }
    CHECK(!authoredPathAllowed(std::string(5000, 'a')));
  }

  void testInsideTheModsFolder() {
    CHECK(insideFolder("H:/Games/GarrysMod/rtx-remix/mods/mymod/opts.conf", kModFolder));
    CHECK(insideFolder("h:\\games\\garrysmod\\RTX-REMIX\\mods\\MyMod\\sub\\opts.conf", kModFolder));
    CHECK(insideFolder("H:/Games/GarrysMod/rtx-remix/mods/mymod/sub/../opts.conf", kModFolder));
    for (const char* refused : {
           "H:/Games/GarrysMod/rtx-remix/mods/mymod",                    // the folder itself
           "H:/Games/GarrysMod/rtx-remix/mods/other/opts.conf",          // another mod
           "H:/Games/GarrysMod/rtx-remix/mods/mymod/../other/opts.conf",
           "H:/Games/GarrysMod/rtx-remix/mods/mymod/../../../user.conf",
           "H:/Games/GarrysMod/rtx-remix/mods/mymod2/opts.conf",         // a longer name, not a folder below
           "H:/Games/GarrysMod/rtx-remix/mods/mymod./opts.conf",         // Windows reads "mymod."
           "H:/Games/GarrysMod/rtx-remix/mods/mymod/opts.conf:evil",     // a stream
           "H:/Games/GarrysMod/user.conf", "C:/Windows/win.ini", "D:/Games/GarrysMod/rtx-remix/mods/mymod/opts.conf",
           "//host/share/x.conf", "\\\\host\\share\\x.conf", "opts.conf" }) {
      CHECK(!insideFolder(refused, kModFolder));
    }
    std::string reason;
    CHECK(!insideFolder("H:/Games/GarrysMod/rtx-remix/mods/mymod/opts.conf", "", &reason));
    CHECK(reason == "the mod's folder is unknown");
    CHECK(parentFolder("H:/a/b/mod.usda") == "H:/a/b");
    CHECK(parentFolder("H:\\a\\mod.usda") == "H:\\a");
    CHECK(parentFolder("mod.usda").empty());
    CHECK(joinedNormal("H:/Games/m", "./sub/../x.conf") == "h:/games/m/x.conf");
    CHECK(joinedNormal("//nas/s/m", "x") == "//nas/s/m/x");
    CHECK(joinedNormal("relative", "x").empty());
    CHECK(joinedNormal("H:/m", "C:/x").empty());
    CHECK(insideFolder(joinedNormal(kModFolder, "sub/opts.conf"), kModFolder));
  }

  void testConfigPaths() {
    CHECK(configPathAllowed("H:/Games/GarrysMod/rtx-remix/mods/mymod/opts.conf", kModsRoot));
    CHECK(configPathAllowed("h:/games/garrysmod/rtx-remix/mods/mymod/sub/x.txt", kModsRoot));
    CHECK(configPathAllowed("H:\\Games\\GarrysMod\\rtx-remix\\mods\\mymod\\opts.conf", "H:/Games/GarrysMod/rtx-remix/mods/"));
    CHECK(configPathAllowed("H:/Games/GarrysMod/rtx-remix/mods/mymod/opts.conf", "H:/Games/GarrysMod/./rtx-remix/mods"));
    // The game on a share: its own share only.
    CHECK(configPathAllowed("//NAS/Steam/GarrysMod/rtx-remix/mods/m/x.conf", "\\\\nas\\steam\\GarrysMod\\rtx-remix\\mods"));
    CHECK(!configPathAllowed("//other/Steam/GarrysMod/rtx-remix/mods/m/x.conf", "\\\\nas\\steam\\GarrysMod\\rtx-remix\\mods"));
    std::string reason;
    CHECK(!configPathAllowed("\\\\host\\share\\x.conf", kModsRoot, &reason));
    CHECK(reason == "the path is not a file in a mod's folder below rtx-remix/mods");
    for (const char* refused : {
           "", "opts.conf", "rtx-remix/mods/m/x.conf", "//host/share/rtx-remix/mods/m/x.conf",
           "\\\\?\\H:\\Games\\GarrysMod\\rtx-remix\\mods\\m\\x.conf", "\\\\.\\pipe\\x",
           "H:/Games/GarrysMod/rtx-remix/mods",                     // the folder itself
           "H:/Games/GarrysMod/rtx-remix/mods/opts.conf",           // not in a mod's folder
           "H:/Games/GarrysMod/rtx-remix/mods/m/../../../user.conf", // ".." refused outright
           "H:/Games/GarrysMod/rtx-remix/mods/./m/x.conf",
           "H:/Games/GarrysMod/rtx-remix/mods-evil/m/x.conf",
           "H:/Games/GarrysMod/rtx-remix/mods/m/x.conf:ads",
           "H:/Games/GarrysMod/rtx-remix/mods/m./x.conf", "H:/Games/GarrysMod/rtx-remix/mods/m /x.conf",
           "C:/Windows/System32/x.conf", "D:/Games/GarrysMod/rtx-remix/mods/m/x.conf", "C:x.conf" }) {
      CHECK(!configPathAllowed(refused, kModsRoot));
    }
    CHECK(!configPathAllowed("H:/Games/GarrysMod/rtx-remix/mods/m/x.conf", ""));
    CHECK(!configPathAllowed("H:/Games/GarrysMod/rtx-remix/mods/m/x.conf", "rtx-remix/mods"));
  }

  void testOptionsAModMaySet() {
    // The options the review named (finding 1), each refused whatever kind it is given: the 14 path options the GMod
    // fixes keep from Lua (ADR 0112), the water rings' texture, the splash, captures, keys, the interface language,
    // the replacement switches and the sky probe.
    const char* const named[] = {
      "rtx.atmosphere.moonAlbedoTexture", "rtx.atmosphere.moonNormalTexture", "rtx.atmosphere.starMapTexture",
      "rtx.atmosphere.starMapGalaxyTexture", "rtx.atmosphere.starMapNebulaTexture", "rtx.baseGameModPathRegex",
      "rtx.baseGameModRegex", "rtx.cameraSequence.filePath", "rtx.captureInstanceStageName",
      "rtx.captureTimestampReplacement", "rtx.neuralRadianceCache.cudaDllDepsDirectoryPath",
      "rtx.nsight.graphicsCaptureInstallPath", "rtx.nsight.graphicsCaptureOutputDir",
      "rtx.nsight.graphicsCaptureOutputFile", "rtx.waterSim.rings.texture", "rtx.welcomeMessage",
      "rtx.splashMessageDisplayTimeSeconds", "rtx.hideSplashMessage", "rtx.captureInstances", "rtx.captureMaxFrames",
      "rtx.capture.correctBakedTransforms", "rtx.captureHotKey", "rtx.remixMenuKeyBinds", "rtx.crashHotkey",
      "rtx.gpuCrashHotkey", "rtx.enableCrashHotkey", "rtx.freeCam.keyMoveForward", "rtx.gui.language",
      "rtx.enableReplacementAssets", "rtx.enableReplacementLights", "rtx.enableReplacementMaterials",
      "rtx.enableReplacementMeshes", "rtx.enableReplacementInstancerMeshRendering", "rtx.skyProbeSide",
      "rtx.ignoreTextures", "rtx.showUI", "rtx.graph.enable", "rtx.enableRaytracing", "rtx.geometryAssetHashRuleString",
      "rtx.gmod.fallbackMods", "rtx.neuralRadianceCache.enableCustomNetworkConfig", "rtx.automation.disableBlockingDialogBoxes",
    };
    for (const char* name : named) {
      for (const ValueKind kind : { ValueKind::Bool, ValueKind::Float, ValueKind::String }) {
        CHECK(!optionAllowed(facts(name, kind)));
      }
      CHECK(!optionAllowed(ranged(name, 0, 60)));
    }
    // What a mod's layer is for: the sky, the weather, fog, exposure, tone mapping, bloom, post effects.
    for (const char* name : { "rtx.atmosphere.sunSize", "rtx.atmosphere.sunDiskEnable", "rtx.volumetrics.enable",
                              "rtx.tonemap.exposureBias", "rtx.autoExposure.enabled", "rtx.postfx.vignetteIntensity",
                              "rtx.weather.precipitation.intensity", "rtx.skyBrightness", "rtx.emissiveIntensity",
                              "rtx.fogColorScale", "rtx.maxFogDistance", "rtx.enableFog", "rtx.fogIgnoreSky",
                              "rtx.vertexColorStrength", "rtx.lightConversionIntensityFactor", "RTX.ATMOSPHERE.SUNSIZE" }) {
      CHECK(optionAllowed(facts(name, ValueKind::Float)));
      CHECK(optionAllowed(facts(name, ValueKind::Bool)));
      CHECK(optionAllowed(facts(name, ValueKind::FloatVector)));
    }
    // Look-alike names are not listed ones.
    CHECK(!optionAllowed(facts("rtx.atmospherex.sunSize", ValueKind::Float)));
    CHECK(!optionAllowed(facts("rtx.skyBrightnessScale", ValueKind::Float)));
    CHECK(!optionAllowed(facts("atmosphere.sunSize", ValueKind::Float)));
    CHECK(!optionAllowed(facts("", ValueKind::Float)));
    // In the listed namespaces: no text, list, key or integer vector; no debugging option; nothing named as a file.
    for (const ValueKind kind : { ValueKind::String, ValueKind::HashSet, ValueKind::HashVector, ValueKind::VirtualKeys,
                                  ValueKind::IntVector }) {
      CHECK(!optionAllowed(facts("rtx.atmosphere.sunSize", kind)));
    }
    CHECK(!optionAllowed(facts("rtx.atmosphere.debugDispatchSkyLuts", ValueKind::Bool)));
    CHECK(!optionAllowed(ranged("rtx.atmosphere.aerialPerspectiveSceneShadowDebug", 0, 2)));
    CHECK(!optionAllowed(facts("rtx.atmosphere.cloudNoiseTexture", ValueKind::Float)));
    CHECK(!optionAllowed(facts("rtx.postfx.lutFile", ValueKind::Float)));
    // An integer only with a declared range of at most 1024 values: counts and sizes without one exhaust memory or
    // hang the GPU, modes without one index past their tables.
    CHECK(optionAllowed(ranged("rtx.atmosphere.dayOfYear", 1, 365)));
    CHECK(optionAllowed(ranged("rtx.atmosphere.aerialPerspectiveLutResolution", 8, 256)));
    CHECK(optionAllowed(ranged("rtx.bloom.steps", 1, 8)));
    CHECK(optionAllowed(ranged("rtx.bloom.steps", 0, 1024)));
    CHECK(!optionAllowed(ranged("rtx.bloom.steps", 0, 1025)));
    CHECK(!optionAllowed(ranged("rtx.volumetrics.restirFroxelDepthSlices", 1, 65535)));
    CHECK(!optionAllowed(ranged("rtx.bloom.steps", 8, 1)));  // a max below the min (an unsigned max read as -1)
    CHECK(!optionAllowed(facts("rtx.atmosphere.cloudViewSamples", ValueKind::Int)));
    CHECK(!optionAllowed(facts("rtx.weather.precipitation.maxParticles", ValueKind::Int)));
    CHECK(!optionAllowed(facts("rtx.tonemap.tonemapOperator", ValueKind::Int)));
    OptionFacts onlyMin = facts("rtx.postfx.motionBlurSampleCount", ValueKind::Int);
    onlyMin.hasMin = true;
    onlyMin.minValue = 1;
    CHECK(!optionAllowed(onlyMin));
    // Never the player's own settings or runtime state.
    OptionFacts user = ranged("rtx.volumetrics.froxelDepthSlices", 1, 64);
    user.userSetting = true;
    CHECK(!optionAllowed(user));
    OptionFacts userFloat = facts("rtx.postfx.motionBlurIntensity", ValueKind::Float);
    userFloat.userSetting = true;
    CHECK(!optionAllowed(userFloat));
    OptionFacts runtime = facts("rtx.atmosphere.sunSize", ValueKind::Bool);
    runtime.noSave = true;
    CHECK(!optionAllowed(runtime));
    std::string reason;
    CHECK(!optionAllowed(facts("rtx.welcomeMessage", ValueKind::String), &reason));
    CHECK(reason == "not a rendering option a mod may set");
  }

  // The file the review's reproduction loads through RtxOptionLayerAction: only the rendering option applies.
  void testTheReviewsLayerFile() {
    struct Entry { OptionFacts option; bool applies; };
    const std::vector<Entry> file = {
      { facts("rtx.ignoreTextures", ValueKind::HashSet), false },                              // = zz
      { facts("rtx.neuralRadianceCache.cudaDllDepsDirectoryPath", ValueKind::String), false }, // = \\host\share
      { facts("rtx.atmosphere.moonAlbedoTexture", ValueKind::String), false },                 // = \\host\share\m.dds
      { facts("rtx.welcomeMessage", ValueKind::String), false },                               // = %s%s%s%s
      { ranged("rtx.splashMessageDisplayTimeSeconds", 0, 60), false },                         // = 2147483647
      { facts("rtx.captureHotKey", ValueKind::VirtualKeys), false },
      { facts("rtx.atmosphere.sunSize", ValueKind::Float), true },                             // = 1.2
    };
    for (const Entry& entry : file) {
      CHECK(optionAllowed(entry.option) == entry.applies);
    }
  }

  void testValuesThatFailToParse() {
    std::string error;
    CHECK(!parsedWithoutThrow([]() { (void)std::stoull("zz", nullptr, 16); }, &error));
    CHECK(!error.empty());
    CHECK(parsedWithoutThrow([]() { (void)std::stoull("0x1F", nullptr, 16); }));
    CHECK(!parsedWithoutThrow([]() { (void)std::stoull("99999999999999999999999", nullptr, 16); }, &error));
    volatile int code = 42;  // read at run time, so the throw below is not seen to be certain
    CHECK(!parsedWithoutThrow([&code]() { if (code != 0) { throw static_cast<int>(code); } }, &error));
    CHECK(error == "an unknown error");
    // As the runtime reads a hash list: into a copy, kept only whole, so a bad entry leaves the value as it was.
    std::vector<uint64_t> value = { 1 };
    std::vector<uint64_t> parsed = value;
    const bool whole = parsedWithoutThrow([&parsed]() {
      for (const char* text : { "0x2", "zz", "0x3" }) {
        parsed.push_back(std::stoull(text, nullptr, 16));
      }
    });
    if (whole) {
      value = parsed;
    }
    CHECK(!whole);
    CHECK(value.size() == 1 && value[0] == 1);
  }
}

int main() {
  testAuthoredPaths();
  testInsideTheModsFolder();
  testConfigPaths();
  testOptionsAModMaySet();
  testTheReviewsLayerFile();
  testValuesThatFailToParse();
  if (g_failures != 0) {
    std::printf("FAILED mod layer policy: %d of %d checks\n", g_failures, g_checks);
    return 1;
  }
  std::printf("PASS mod layer policy: %d checks\n", g_checks);
  return 0;
}
