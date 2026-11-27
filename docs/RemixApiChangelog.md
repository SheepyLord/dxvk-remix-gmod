## Remix API Changelog

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.4.2]

### Added
- MaterialInfoOpaqueEXT.displaceOut

### Changed
- renamed MaterialInfoOpaqueEXT.heightTextureStrength to MaterialInfoOpaqueEXT.displaceIn

### Fixed

### Removed


## [0.4.3]

### Added
- remixapi_MaterialInfoOpaqueSubsurfaceEXT.subsurfaceDiffusionProfile
- remixapi_MaterialInfoOpaqueSubsurfaceEXT.subsurfaceRadius
- remixapi_MaterialInfoOpaqueSubsurfaceEXT.subsurfaceRadiusScale
- remixapi_MaterialInfoOpaqueSubsurfaceEXT.subsurfaceMaxSampleRadius
- GameStateStore keys `__weather.drift_speed` and `__weather.drift_intensity` — plugin-controlled cloud-drift speed and intensity multipliers. Both default to 1.0 when unset. Smoothed inside the renderer with tau = 1.0s. See [`docs/integrators/weather-presets.md`](integrators/weather-presets.md) section 8 for the recommended per-preset values and integration pattern.

### Changed

### Fixed

### Removed
- `rtx.atmosphere.sunDisc` (GameStateStore/config key) — removed. The option had no consumer (the sun disc is rendered via the sun-as-distant-light / NEE path); setting it had no effect.


## [0.1000.0]

Remix Plus adopts its own ABI version line (reserved MINOR `1000`), distinct
from stock NVIDIA dxvk-remix `0.6.x`. Because the runtime treats every minor as
breaking while MAJOR is 0, this version makes the runtime reject binaries built
against stock Remix `0.6.x` or against older Remix Plus `0.6.x` — the
`remixapi_Interface` layout and `remixapi_InstanceCategoryBit` ABI differ
between them. Rebuild plugins/hosts against this header.

### Added
- `REMIXAPI_INSTANCE_CATEGORY_BIT_SMOOTH_NORMALS` (bit 24) — the upstream name
  for the category previously exposed (under the fork) only as `LEGACY_EMISSIVE`.
  Use `SMOOTH_NORMALS`; the old alias has been removed (see below).

### Changed
- `remixapi_InstanceCategoryBit` bit values now match upstream NVIDIA exactly.
  An earlier fork build had shifted `IGNORE_ALPHA_CHANNEL` to bit 8 (cascading
  bits 8–20 up by one) to mirror the internal `InstanceCategories` order; this
  is reverted. The C↔internal mapping in `toRtCategories()` is by-name, so the
  public bit values are free to — and now do — match upstream. **Breaking** for
  any consumer that had serialized or hard-coded the shifted bit values.
- `remixapi_Interface.SetCameraMediumMaterial` moved from the middle of the
  struct (between `SetupCamera` and `DrawInstance`) to immediately after
  `Present`, mirroring upstream's canonical layout (upstream `2bac8874`). Fork
  extension functions remain appended after it. **Breaking** struct-offset
  change; rebuild consumers. The `sizeof(remixapi_Interface)` sentinel is
  unchanged (move, not add/remove).
- `REMIXAPI_VERSION` is now `0.1000.0` (was `0.6.4`).

### Fixed
- `remixapi_AutoInstancePersistentLights` no longer emits a per-frame
  `LockDevice` + empty `EmitCs` on the native-D3D9 present path when no external
  (C-API) light has ever been registered and no C-API scene work is queued.
  This empty per-frame dispatch disturbed the light pipeline for native-only
  consumers, manifesting as "persistent lights break all lights / heavy
  flicker." Genuine C-API light consumers are unaffected (the persistent
  re-instancing path is preserved).

### Removed
- `REMIXAPI_INSTANCE_CATEGORY_BIT_LEGACY_EMISSIVE` is **removed**. Its name
  implied emissive behavior, but it routed to bit 24 / `InstanceCategories::SmoothNormals`
  — so any caller using it got a silent wrong-category result. Removing it turns
  that into a compile error; use `REMIXAPI_INSTANCE_CATEGORY_BIT_SMOOTH_NORMALS`.
  Source-only break — the bit layout, enum size, and struct offsets are unchanged
  (bit 24 still exists as `SMOOTH_NORMALS`), so no binary/ABI change and the
  `0.1000.0` version line is unaffected.

## [0.1000.1]

Merges upstream RTX Remix 1.6.1 (upstream API `0.6.5`). Additive: the runtime
reads the new fields only from clients that report `0.1000.1` or newer, so
`0.1000.0` binaries keep working unchanged.

### Added
- remixapi_MaterialInfoOpaqueEXT.enableDlssControlMask
- remixapi_MaterialInfoOpaqueEXT.dlssControlMaskIntensity
- remixapi_MaterialInfoOpaqueEXT.dlssControlMaskToneStrength
- remixapi_MaterialInfoOpaqueEXT.dlssControlMaskStructuralStrength

### Changed
- `REMIXAPI_VERSION` is now `0.1000.1` (was `0.1000.0`).

## [0.1000.2]

Merges upstream dxvk-remix `main` of 2026-11-14 (upstream API `0.6.11`). Additive:
the runtime reads the new material fields only from clients that report
`0.1000.2` or newer, and writes a `0.1000.0` or `0.1000.1` client only the
interface it knows (the 41 functions up to `GetGameValue`), so their binaries
keep working unchanged.

### Added
- remixapi_MaterialInfoOpaqueEXT and remixapi_MaterialInfoTranslucentEXT:
  textureScrollRate, textureScrollAngle, textureScale_hasvalue,
  textureScale_value, textureOffset, textureRotation (upstream 0.6.6)
- remixapi_Interface.SetWaterSim and remixapi_Interface.AddWaterDisturbance,
  appended after the fork's functions (upstream 0.6.11 appends them after
  SetCameraMediumMaterial)
- remixapi_WaterSimInfo, remixapi_WaterDisturbanceInfo,
  remixapi_InstanceInfoParticleObjectPickingEXT,
  remixapi_InstanceInfoParticleSpawnDistributionEXT,
  remixapi_InstanceInfoParticleScreenSizeEXT, as struct types 29 to 33
  (28 to 32 upstream, where the fork's types already stand)
- REMIXAPI_INSTANCE_CATEGORY_BIT_SLUDGE as `1 << 28` (`1 << 27` upstream,
  which the fork's LEGACY_EMISSIVE holds)
- remixapi_dxvk_CopyRenderingOutputType values WORLD_POSITION_RAW,
  TEXCOORDS_RAW, NORMAL_F32 and COVERAGE

### Changed
- `REMIXAPI_VERSION` is now `0.1000.2` (was `0.1000.1`).
- remixapi_InitializeLibrary writes the part of remixapi_Interface that the
  client's version knows, sized by `remixapi_version::clientInterfaceSize`.

## [0.1000.3]

Merges upstream dxvk-remix `main` of 2026-11-23 (upstream API `0.6.13`). Additive:
a `0.1000.2` client is written only the interface it knows (the 43 functions up to
`AddWaterDisturbance`), and `0.1000.0` and `0.1000.1` clients the 41 functions up to
`GetGameValue`, so their binaries keep working unchanged.

### Added
- remixapi_SceneInstanceHandle and remixapi_Interface.SceneInstanceAdd,
  SceneInstanceUpdate, SceneInstanceRemove and UpdateMaterial, appended after
  AddWaterDisturbance (upstream 0.6.12 appends them after AddWaterDisturbance too,
  where its interface is shorter). They require `rtx.gpuResidentScene`
  (experimental, off by default) and return `REMIXAPI_ERROR_CODE_GENERAL_FAILURE`
  while it is off. See [GpuResidentScene.md](GpuResidentScene.md).
- remixapi_InstanceInfoParticleSpawnMaskEXT as struct type 34 (33 upstream,
  where the fork's PARTICLE_SCREEN_SIZE_EXT stands): emitter-material alpha or
  luminance birth masking. See [particle-spawn-masking.md](particle-spawn-masking.md).

### Changed
- `REMIXAPI_VERSION` is now `0.1000.3` (was `0.1000.2`).

### Added on 2026-11-26

- `SetConfigVariable` accepts sky mode 2 and the `rtx.atmosphere.numos.` settings for the Enhanced sky,
  its in-memory weather and its cloud motion vectors. See [Enhanced sky options](RemixNumosAPI.md).

- Enhanced camera sun rays and their four diagnostic views are controlled by the `rtx.atmosphere.numos.rays.` namespace.

- `rtx.atmosphere.numos.volumetrics` selects Enhanced mist, a near/far handoff, or the original fog selection.

- `rtx.atmosphere.numos.rainbow.` controls sunlit rain in the Enhanced composite.

### Changed on 2026-11-26

- `rtx.atmosphere.numos.rays.strength` uses a shared RGB limit that retains at least a quarter of each
  sky channel. Its default and range remain 1 and 0–4.

### Added on 2026-11-27

- `rtx.atmosphere.numos.nightSkyImage` selects the Night sky editor's image or the NUMOS catalogue for the Enhanced camera sky and perfect reflections. [Enhanced sky options](RemixNumosAPI.md)
