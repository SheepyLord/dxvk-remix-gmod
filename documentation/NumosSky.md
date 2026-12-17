# Enhanced sky

Sky and clouds: NUMOS by Kim2091 (Sparkles). The runtime embeds the Apache-2.0 library at `41842c6`.
The companion selects it as `rtx.skyMode = 2`. Its settings, quality levels, and eleven built-in weather
names are documented in [Enhanced sky options](../docs/RemixNumosAPI.md).

### Installed files

Distribute the whole `numos` folder next to the Remix runtime's `d3d9.dll`, which is `.trex/numos` for games that use the bridge.

| Path | Content |
|---|---|
| `numos/spirv/` | Shaders. Without them, the game's sky shows and the log has an error. |
| `numos/nightsky/` | Star, Milky Way and moon data, with `CREDITS.md`. |
| `numos/LICENSE`, `numos/NOTICE` | The Apache-2.0 license and notice of NUMOS. |
| `numos/THIRD_PARTY_NOTICES.md`, `numos/licenses/` | Notices of the code and data in NUMOS. |

`milkyway.bin` and `starlight_low.bin` are licensed CC BY-SA 3.0 IGO. Keep the credits with them, and share changed versions under that license.

## For developers

### Architecture

NUMOS is an unmodified pinned clone in `submodules/numos`. Its `docs/DESIGN.md` describes the library. Remix reaches it through these files.

| File | Role |
|---|---|
| `rtx_numos.*` | Owns the renderer, its inputs, outputs, bindings and lights. |
| `rtx_numos_gpu.*` | Implements `numos::IGpu` on DXVK. |
| `rtx_numos_settings.*` | Registers the library's settings table as RTX options. |
| `rtx_numos_weather.*` | Selects and blends the built-in weather in memory. |
| `rtx/algorithm/sky_provider.slangh` | Is the interface for the path tracer. |
| `rtx/pass/composite/composite_sky.slangh` | Composites the sky, clouds and haze. |
| `rtx/utility/sky_foreground.slangh` | Packs what the G-buffer found in front of the sky. |

### Frame flow

1. `prewarmShaders` registers the shaders once NUMOS is selected, so ray tracing waits for their compilation.
2. `updateLights` applies the lights that the previous frame emitted, before `SceneManager::prepareSceneData`.
3. `beginFrame` blends the weather, resolves the haze, and records the passes that come before path tracing.
4. `dispatchPostDepth` renders the screen space clouds from the G-buffer's linear view Z.
5. The composite draws the sky, clouds and haze with `composite_sky_provider.comp`.

Nothing of NUMOS is created before it is first selected. After switching back, its resources stay allocated until the device is destroyed, except the sky foreground image.

### Scale

NUMOS stores pre-exposed radiance, scaled by `radianceScale`. The renderer's radiance is unscaled, so ray tracing multiplies by `1 / radianceScale` and the composite converts around each NUMOS function.

`rtx.skyBrightness` applies only to the game's sky.

### Haze and volumetrics

At frame begin the device resolves the Enhanced `volumetrics` policy and the player's Remix fog switch. Value 0 pauses the froxel passes. Value 1 with Remix fog enabled bounds its medium to the camera's froxel range and passes that world-space distance to NUMOS as `volumetricsHandoffWorldUnits`. The library integrates its near field and light glow starting at that distance. The composite puts Remix light in front of the NUMOS air. With the player's switch off, value 1 uses the full NUMOS haze.

Value 2 keeps the original rule. While the player's switch is on, the adapter clears `aerialPerspective` and `fogVisibilityMeters` in the frame settings. Cloud distance haze is part of the cloud march. All three policies leave the player's saved options alone.

`skyHazeActive` needs aerial perspective, no API sky layer this frame (a dome light or a mesh of the Sky category drawn through the Remix API, which upstream's sky compositor puts in the sky; `RaytraceArgs::skyHostOverride`), and a camera outside of media. While it is set, every `calculateFog` site is skipped.

| Composite path | Haze distance |
|---|---|
| Opaque surface | View distance |
| Alpha blended surface, also over the sky | Its hit distance |
| Emissive or attenuating layers in front of a surface | The nearest such layer |
| PSR paths at active pixels | The virtual distance of each path |
| The rest of a PSR pixel, and inactive sparse PSR pixels | The PSR surface |
| Miss | The air up to the sky |

A miss skips the depth-based fog. In the paused policy, surface consumers see empty Remix radiance resources. Resuming creates fresh froxel histories.

### Sky paths

The sun and moons are distant lights, so their disks appear only on paths that no light sample follows.

The visible Sun and Moon use the same disc evaluator in the camera and a perfect mirror. Its rim spans
two traced pixels, with NUMOS's two-percent angular floor at high magnification. The solar centre
reaches at most 48 times the solar illuminance before atmospheric attenuation. Each moon has its own
limit relative to its phase-dependent illuminance. The pinned lunar shader still samples the lunar
surface at the real pixel footprint. Both the translucent lunar limb and the solid disc mask the
Sun and stars behind them. The screen clouds cover the camera sky and the cloud dome covers a PSR miss.

| Path | Disks | Indirect scale |
|---|---|---|
| Primary ray, drawn in the composite | Yes | No |
| PSR miss, evaluated in the G-buffer | Yes | No |
| SHaRC update at a G-buffer miss | No | No |
| Indirect miss after a diffuse lobe | No | Yes |
| Indirect miss after any other lobe | No | No |

The indirect integrator uses the fork’s existing `PathState.skyGatherEligible` flag for diffuse sky gathers.

### The Enhanced night

The camera composite and the primary-surface-replacement miss use the same celestial frame, lunar mask
and night radiance. With `rtx.atmosphere.numos.nightSkyImage` on, the four NightSky HD DDS layers
use the Night sky editor's weights, colours and master brightness. Choosing the physical catalogue
restores the library's ordinary visible night. Shooting stars and the Moon's Gaussian glow work with
either source. A solar occultation adds the chromosphere and corona around the existing disc.

The 96-byte `NumosNightArgs` slice is ready before the G-buffer. The camera binds it at 97, its four DDS
views at 98–101 and its wrap-U sampler at 102. The PSR miss uses 414 and the existing night-image
slots. The two modes share the texture cache, including zero-weight release and tier-specific filenames.

NUMOS couples the catalogue to both blurred direct starlight in the sky LUT and 40 S10 of stellar
illumination scattered by the air. Image mode clears its effective catalogue setting before the LUT
bake. The DXVK adapter restores the missing scattered light to the sky-view pass with the current
stellar gain and pre-exposed reference illuminance. The physical airglow, zodiacal light and lunar
lighting keep their library settings. The full-sphere Milky Way calibration uses the two shipped
assets before atmospheric extinction, exposure or tone mapping.

The NightSky HD image and shooting stars get another six stops (64×) after this conversion. The
catalogue and Gaia retain their physical scale. The Night brightness and Starlight controls still
apply to both sources. At solar contact the host integrates the uncovered limb-darkened photosphere
and applies the totality floor to the sunlight entering NUMOS. Its sky and cloud bakes and emitted
distant Sun therefore share one eclipse. The visible part of the Sun and its corona keep their
unocculted surface radiance behind the lunar mask. At high-Sun totality the host reveals real stars
using the transmitted daylight and draws their full field, since the daytime LUT contains no blurred
starlight to subtract.

### Lights

The sun, moons and lightning are externally tracked lights, one frame behind the renderer. Distant lights with `lightFlagCloudShadowed` get the cloud shadow in direct and indirect next event estimation, and in the volume integration. Resampling ignores the shadow.

`updateLights` has to run before `prepareSceneData`, whose garbage collection releases the light lock. The GPU resident scene skips that collection, so `updateLights` runs it after a change.

### Composite

The driver prewarms the Enhanced composite when Enhanced is selected. The Standard and game skies use the existing composite shader.

The G-buffer stores a `SkyForeground` per pixel in every sparse mode, as the attenuation and geometry flags are compacted. It holds the radiance, the nearest distance and the attenuation of transparent layers, or the distance of the PSR surface as a negative value. Only active pixels can separate the PSR paths. The sky behind transparent layers is weighted by their attenuation.

Volumetric in-scatter stays in front of the clouds. Particles store no distance. Over the sky they appear in front of the clouds and haze, and over a surface they take that surface's distance.

Where clouds cover a surface, the composite writes their depth and motion vectors for the passes that follow it. These include the depth copy of the Remix API. The clouds are reprojected without wind, so DLSS Super Resolution and XeSS also get the share of clouds and haze in the bias or responsive mask. Ray Reconstruction takes no mask. XeSS creates its context again when the use of the mask changes.

### Bindings

- The bindings 400 to 413 of `common_binding_indices.h` are reserved in every pass with common ray tracing bindings.
- The sky variant of the composite adds 42 to 46 and 70 to 94.
- The G-buffer writes the sky foreground at 158.

The Remix host bindings use the same `enhanced_` prefix as their declarations in the generated NUMOS headers.

### Shader includes

NUMOS carries copies of a few Remix helpers in `numos/util`. `src/dxvk/shaders/numos_shim` is earlier in the include path and maps them onto Remix's files, so a shader never gets both definitions. A NUMOS update that adds a helper there can need a new shim. `Camera` and `numos::Camera` have to keep the same layout.

Meson generates the ten host headers under the build's `src/dxvk/numos_host`. The generator follows include
paths from `numos_host.slangh`, rewrites declared names and host texture names as identifier tokens and isolates
preprocessor gates. Public `numos*` functions and `NUMOS_*` constants already have unique names.
The 41 standalone passes compile directly from the library clone.

### Threads

The render thread owns the renderer, its prewarm and the weather state. The companion changes RTX options.

### Settings

The options register during static initialization, before the config files load. Registration must not look options up, because reading the option map makes every later registration copy it. Deprecated keys of NUMOS are not registered.

### Build and updates

`scripts-common/numos_shaders.py` compiles the shaders of NUMOS with Remix's Slang compiler, checks them against the library's pass table, and installs them with the data and notices. A failed check means the compiler or the pin differs from that table.

For a library update, check the following files.

- The source list of `numos_lib` in `src/dxvk/meson.build`.
- The `numos/util` shims and the layouts of `Camera` and `AtmosphereArgs`.
- `numos_host.slangh`, its transitive headers in the Meson dependency list, and the resource names it expects.
- The NUMOS section of `ThirdPartyLicenses.txt`.
- `RtxOptions.md`, which has to be regenerated.

### Remix menus

Sky Tuning exposes Sky, Clouds, Haze, Night, Weather and Setup for an effective Enhanced sky. On Setup,
All settings searches the translated names, descriptions and option keys of the 221 live library fields.
The graphics settings window offers a shorter selection. The Weather presets window applies the library's
eleven built-in weathers or returns to the editable Custom settings. To tune fields controlled by a game
preset, select Custom settings and turn off Follow game weather.

The present thread requests a copy of the render thread's effective weather and diagnostics while a sky
page is open. Menu edits use deferred RTX option writes. The game can apply its weather and look again
on a map start or a change of weather.

## Below the horizon

With Enhanced haze active a miss into the planet ends on its Lambertian ground, whose
albedo per channel is `rtx.atmosphere.numos.groundColor` (near the sky's colour by default;
the library's grey `groundAlbedo` still drives the air's multiple scattering and the
light the ground gives cloud bases). The
sphere uses the sky's camera altitude, with cloud shadows evaluated in the cloud frame.
The near root in sky kilometres is converted back to host units. The air then converts
that distance using its own units per kilometre, so changing Haze World Scale changes
the air traversed without moving the ground. Both sides of a partially covered pixel
are shaded before blending across one traced pixel.

The cloud shadow map is sampled at the sky's actual ground hit translated into the
cloud frame. From within two fine shadow texels of ground level, a grazing pixel can
span many shadow texels. As its footprint grows from half a texel to one and a half,
the foreground ground shadow limits the direct key light. The diffuse sky light,
finite path length and one-pixel limb coverage keep their ordinary values.

The camera samples the regular finite-surface haze and screen clouds. A reflected or
transmitted sky miss shades its final segment in PSR. It samples the existing far-air
tables for its direction and ground distance, integrates height fog from the ray's
own altitude, and composites the main premultiplied cloud dome where a cloud layer
lies between the ray's origin and the ground: its base below the origin, its top
above the ground, faded across 50 m. The dome has no depth. From below every base
it holds clouds past the ground, and an eye under the cloud frame's planet surface
(a ground level measured on a roof over the player) sees the far side's deck through
the planet there; the camera's composite clips its screen clouds at the ground for
the same reason (`numos_ground_clouds.h`). The ordinary PSR
throughput carries this light back to the first surface. The composite applies the
camera-to-surface air there. The outgoing segment uses the atmosphere table baked
at camera height and omits the post-depth near field's local lamps and scene shadows.
This path needs no per-pixel ground storage. With haze off the ordinary NUMOS sky
is used. Indirect sky lighting keeps the library's own ground.

With **No Horizon** selected, the eye-level lower hemisphere uses a 512 × 128
RGBA16F table. Its texels are the lower rows of NUMOS's 512 × 256 sky view.
The path length and transmission use the mirrored elevation, while the Sun,
each moon, zodiacal light and celestial catalogue use the actual sightline.
The table is baked on first use and whenever the main renderer bakes its sky
view. The image night gets its usual stellar in-scatter correction. Both
halves sample their own side of the horizon when filtering the final texel.

Camera misses see a second NUMOS renderer's screen clouds in the opposite
direction. Both camera rotations are point-reflected about their respective
eyes, retaining view-space depth and jitter. The renderer starts each frame
with the main wind, evolution and clocks and the measured ground. It uses
all-sky depth, with aerial perspective, probes, lightning, secondary dome and
night assets disabled. Its clouds are converted to the main pre-exposure.
Motion follows a cloud's positive apparent depth and the previous eye's
reflection point. Real surfaces use the main depth-clipped clouds and air.

Across the last half degree the camera and dome clouds fade into the shared
horizon air. The real near field and its local lights give way to mirrored
far air over two degrees below eye level. At steeper angles the mirrored
height fog starts at the host volumetric handoff. The night image, meteors,
catalogue stars and lit moons retain their celestial directions. The Sun and
its corona set. Secondary rays use the main cloud dome at the antipode.
Disabling the option releases the second renderer and lower table.
