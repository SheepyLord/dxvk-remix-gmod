# AGENTS.md — dxvk-remix-nv

This file provides context for AI coding agents working in this repository.

## Project Overview

dxvk-remix is a fork of DXVK that overhauls the fixed-function D3D9 graphics pipeline for path-traced remastering of classic games.

The top-level runtime is built from the repo root and does **not** support x86 builds. Support for 32-bit games lives in `bridge/`, which contains the 32-bit bridge client plus the 64-bit bridge server/runtime handoff.

The repo remains Windows-first, but the Meson build and CI now contain x64, ARM64, and ARM64EC paths. Public-facing docs and release artifacts are still mostly x64-focused.

## Shell

Most repo build/deploy scripts are written for **PowerShell** or `cmd`, but agent sessions in this repo may run in a POSIX shell such as `bash` or `zsh`.

- Prefer POSIX-safe commands for repo inspection and editing.
- When invoking `.ps1`, `.bat`, or `.cmd` entry points, use the shell they expect. In PowerShell, use `;` to chain commands (not `&&`).
- If commands disagree across docs, trust the current Meson files and `tools/ci/gitlab/*.yml` first; use `.agents/skills/` as workflow guides, but verify exact command lines and build-dir names against CI when needed.

## Procedural Skills

Step-by-step workflows for common tasks are in `.agents/skills/`:

| Skill | Description |
|-------|-------------|
| `build-remix` | Build the project (first-time setup, incremental builds, reconfigure) |
| `deploy-and-test-game` | Deploy to a game target, launch, and debug |
| `run-unit-tests` | Build and run unit tests |
| `package-mod` | Package a mod |

Some additional image/capture test instructions are in `tests/rtx/dxvk_rt_testing/AGENTS.md` (private NVIDIA GitLab only).

Instructions for internal workflows, such as creating merge requests, are in `nv-private/AGENTS.md` (private NVIDIA GitLab only).

For exact current build/test command lines and build-dir names, prefer `tools/ci/gitlab/*.yml`; for example, unit-test CI currently uses `_CompUnitTest_x64`.

## Approach

- Solve a problem the way the codebase already solves similar ones, as closely as is reasonable. Depart from that only for a strong reason, and state it.
- Derive new values from the existing constants they depend on, so they follow changes.
- When several places must agree on a rule, prefer implementing it once and having them all call it, rather than duplicating it with a comment saying the copies must match. Keep the duplicate when sharing it would take a disproportionate refactor.
- Do not replace a simple convention with a search, tuned value or bespoke scheme unless its benefit has been shown to matter.

## C++ Coding Standards

Full guide: `docs/CONTRIBUTING-style-guide.md`

### Key Rules

- **Indentation**: 2 spaces, no tabs.
- **Line wrapping**: Keep reasonably short lines unwrapped to minimize diff churn.
- **Braces**: Always use braces for `if`, `else`, `for`, `while`, etc. Opening brace on the same line.
- **Naming**:
  - Member variables: `m_` prefix (e.g. `m_value`)
  - Pointers: `p` prefix (e.g. `pInput`, `m_pPointer`)
  - Variables and functions: `camelCase`
  - Functions: Prefer short verb + object names aligned with the subsystem; avoid encoding implementation steps in the identifier (see `docs/CONTRIBUTING-style-guide.md`, Naming Conventions).
  - Getters: Prefix a function that only returns a stored value, a constant, or one of several constants chosen by a flag with `get`. Use `calculate` only for functions that compute their result with more than a simple return.
  - Constants: `k` prefix and camelCase, i.e. `kConstantName`
  - Macros and defines: `UPPER_CASE`
  - Classes and structs: `PascalCase`
- **Struct member ordering**: Place embedded struct members at the top of the containing struct, before scalar and vector fields, to make alignment and padding easier to manage. Follow the pattern in `RaytraceArgs`.
- **Conditions**: 
  - Prefer direct comparisons and positive predicates when they make a condition easier to read. For example, prefer `any(uv < 0.0f)` over `!all(uv >= 0.0f)` when equivalent. Preserve floating-point edge-case handling, including explicit NaN rejection when needed.
  - Test an integer flag by referencing the variable on its own, `if (flag)`, not `if (flag != 0)` or `if (bool(flag))`. This applies to every condition, including ternaries, in C++ and Slang, including `uint` flags in constant buffers. Bit tests like `(flags & kSomeBit) != 0` are unaffected.
  - In C++, convert a `bool` to an integer of 1 or 0 implicitly, in assignments, initializations and return values alike: `args.flag = enable;` and `return a && b;`, not `enable ? 1u : 0u` or `a && b ? 1u : 0u`. This includes `uint` flags in shader constant buffer argument structs.
  - Represent a setting with several named values as an `enum class`, and compare it against the enumerators, never against integer literals. When shaders read it, declare the enum in the shared C++/Slang header, as `SparseRenderingMode` is.
  - Put subjects first. Good: `if (pData == nullptr)`, Bad: `if (nullptr == pData)`.
  - Break long or complex ternaries after the condition, with `? A` and `: B` on the two following lines, each indented one level. Keep short ones on one line.
- **Includes**: Place them at the start of the file, after the copyright header, never partway through the code. Standard library first, then third-party, then local. Separate groups with blank lines.
- **Memory**: Prefer smart pointers (`std::unique_ptr`, `std::shared_ptr`). Use `Rc<T>` for GPU resources.
- **Enums**: Assign enum-typed variables with the named constant (`skyMode = SkyMode::Numos`), never a bare integer (`= 1`) or `static_cast<Enum>(1)`. Convert to an integer only at the CPU -> GPU boundary, via `static_cast<uint32_t>(value)` when populating a shader-args struct.
- **Common device objects**: Any class owned by `DxvkObjects` that may hold an `Rc<DxvkDevice>`, or a resource that holds one, MUST release it in `onDestroy()`.
  - Examples are `DxvkContext`, `RtxStagingDataAlloc`, async worker threads and renderer backends such as `ImGUI`.
  - `DxvkObjects::onDestroy()` must call the `onDestroy()` of every such class, because `DxvkDevice` cannot be destroyed while they hold it.
  - A leak is reported at exit as `common device objects were not disposed of`, and unit tests and bridge smoke tests fail on it.
  - See `docs/UnitTest.md` for the shutdown order.
- **Profiling**: Use `ScopedCpuProfileZone()` / `ScopedGpuProfileZone(ctx, "name")` for performance-critical code.
- **Comments**: Code is the primary documentation — write it to be read first. Add a comment only when the *why* is non-obvious: a hidden constraint, a subtle invariant, a workaround for a specific bug, or behaviour that would surprise a reader. Never describe what the code visibly does, restate the function name, or enumerate implementation steps. One short line is almost always enough; never write multi-line block comments on a function unless the contract cannot be expressed any other way.

### Utility Functions & Constants

Anonymous namespaces inside `.cpp` files are the standard mechanism for local (translation unit) utility/helper functions and constants — the C++ equivalent of `static` free functions. Before writing a new helper, search for an existing one:

- **Anonymous namespaces in nearby `.cpp` files.** Math helpers, string converters, interpolation functions, and small adapters are often already defined in an anonymous namespace in the `.cpp` that owns the subsystem. Check `rtx_atmosphere.cpp`, `rtx_fork_weather.cpp`, and any other `.cpp` relevant to the task before duplicating.
- **Shared utility headers.** General-purpose helpers live in `src/util/` (e.g. `util_vector.h`, `util_string.h`, `util_matrix.h`). Check these before writing a new standalone function.
- **Static helpers on existing classes.** Some utilities are `private static` methods on a class. Search the owning class before adding a free function.

If a suitable helper already exists, use it. If you must introduce a new one:

- Place it in an anonymous namespace in the `.cpp` where it is first used — not in a header, and not as a file-scope non-`const` global.
- If the same helper is later needed in a second `.cpp`, move it to `src/dxvk/rtx_render/rtx_utils.h` (the shared RTX utility header) rather than duplicating it. Two files sharing a helper is the signal to consolidate.

### Subsystem Integration & Object Access

Render subsystems (auto-exposure, particle system, volumetrics, etc.) are DXVK objects owned by the engine, not singletons. When integrating a feature, conform to this pattern (do **not** replicate global-singleton / free-function-hook patterns):

- **Own via common objects.** Register a device-scoped subsystem as a member of `DxvkObjects` in `src/dxvk/dxvk_objects.h` — `Active<T>` or lazily constructed via `Lazy<T>` — exposed through a `metaXxx()` accessor, and reach it via `getCommonObjects()->metaXxx()` (or `m_common->metaXxx()`). Subsystem classes derive from `CommonDeviceObject`.
- **No global singletons or static hooks.** Do not add file-scope mutable globals (e.g. `g_activeInstance`), `static` "current instance" pointers, or free functions that reach into `RtxContext` private members via `friend`. Integrate logic as methods on the owning class (`RtxContext`) or on the subsystem itself, taking `RtxContext&` and other dependencies as explicit parameters. Fetch the objects you need through their accessors — never through a global.
- **Per-scene instances live on their manager.** Objects tied to scene state (e.g. the terrain baker) are owned by the relevant manager (`SceneManager`) and retrieved via an accessor (`getSceneManager().getTerrainBaker()`), then passed in as parameters and not discovered through a global.
- **Transient state variables.** Keep these within their respective classes, if they need to be accessed by other objects then add getter/setter methods and use `DxvkObjects` patterns to access the instance of the object. Don't store these state variables in RtxOptions even if they need to be displayed in the ImGUI interface.
- **Don't use RTX_OPTIONS or config layers to pass per-frame computed values between subsystems.** RTX_OPTIONS model authored configuration with layer resolution, serialization, and .conf-file override semantics — writing per-frame blended or derived values into them corrupts that model (.conf overrides will silently win, and reading back the "current live value" round-trips through the option layer rather than through the computation that produced it). Instead: store the computed output as a typed member on the subsystem that produces it, expose it via a getter, and pass it to downstream consumers via an explicit parameter or a frame-local override pointer set once at the top of the frame before any dispatches run. Config options remain the source of authored defaults and per-preset tuning; the per-frame computed result is a separate value that lives alongside them.
- **ImGui UI has direct access to subsystem state.** Follow the style guide's `friend class ImGUI` pattern (see `docs/CONTRIBUTING-style-guide.md`, RTX Options): declare `friend class ImGUI;` on the subsystem class so ImGUI can reach private members directly, without requiring the subsystem to expose a typed public API purely for the UI's benefit. Do NOT route ImGui commands through any shared intermediary (a string KV store, a global queue, an untyped message bus) — that conflates the UI path with the external plugin path and loses type safety. When a subsystem also has an external plugin API (e.g. cross-thread setters called from `remixapi_*`), those typed public methods exist for the plugin's benefit; ImGUI may use them too, but they are not the reason they exist.

### Changes to Upstream-Derived DXVK Code

Use NV-DXVK start/end blocks for changes to upstream-derived DXVK code, based on origin rather than directory. Mark every new change to upstream-derived code, including short changes, includes and declarations, even where older changes nearby are unmarked.

Remix-owned files do not use these blocks. Reuse an enclosing block without nesting. Extend an adjacent block for the same divergence. Use a separate block for an unrelated change.

Keep copyright and license notices in upstream-derived and vendored code exactly as written, including any contact details in them.

See [the full rule](documentation/CONTRIBUTING-style-guide.md#changes-to-upstream-derived-dxvk-code) for provenance checks, scoped profiling and application-defaults exceptions, and vendored-library conventions.

```cpp
// NV-DXVK start: Brief description of change
// ... changed code ...
// NV-DXVK end
```

### Adding New Source Files

- New `.cpp` and `.h` files under `src/dxvk/` must be added to the `dxvk_src` list in `src/dxvk/meson.build` (alphabetically, keep related `.cpp` / `.h` entries adjacent).
- New unit tests in `tests/rtx/unit/` must be added to `tests/rtx/unit/meson.build`.
- The RTX shader compile pipeline is configured from the repo-root `meson.build` and scans `src/dxvk/shaders/rtx/`, so most new shader entry files do not need separate Meson registration.

### Adding New Exports

- Declare exported Remix functions with the `REMIXAPI` macro, not `DLLEXPORT`, and give them the `REMIXAPI_CALL` calling convention.
- Add a shim for each new export to `src/d3d9/d3d9_rtx_shim.cpp`, so it is shimmed correctly on WoA.

### Changing the Remix API

- Follow the rules in the Extensibility section of `documentation/RemixSDK.md` for every change to `public/include/remix/remix_c.h`: bump `REMIXAPI_VERSION_PATCH`, only append interface pointers and struct fields, ensure a zero-initialized new field leaves behavior unchanged, and add a changelog entry.

## RTX Options

- Add new options in the relevant feature class (e.g. `RtCamera`, `RtxGlobalVolumetrics`), not in `rtx_options.h`, and access them as `FeatureClass::option()`. Options self-register by their category string so the C++ home does not affect config/UI/serialization.
- Prefer `RTX_OPTION` / `RTX_OPTION_ENV` in the owning feature class or option struct.
- Use categorized string names: `RTX_OPTION("rtx.category", type, name, default, "Description.")`.
- Bind ImGui controls directly to the backing option via its `optionObject()` accessor (e.g. `RemixGui::DragFloat("…", &RtxAtmosphere::sunElevationObject(), …)`), rather than mutable `static` local UI state synced back on an "Apply" button.
- **Prefer `option.setDeferred(value)` over `option.setImmediately(value)`.** `setDeferred` queues the write for end-of-frame layer resolution (the standard path); `setImmediately` additionally force-resolves every layer the same frame and is discouraged. Only use `setImmediately` when a value written this frame must be re-read within the same frame and a one-frame delay is genuinely unacceptable — most UI edits, presets, and per-frame blends are fine with `setDeferred`.
- Name RTX-related environment variables with an `RTX_` prefix, not `DXVK_`, as in `RTX_OPTION_ENV("rtx.bloom", bool, enable, true, "RTX_BLOOM_ENABLE", ...)`.
- Enumerate enum values in descriptions: `0: First, 1: Second, ...`.
- Write descriptions so that modders and game developers can understand them. Start with what the option does and what it changes for the user, such as quality, performance, memory or stutters. Technical details that engine engineers need may follow, but keep them brief. Internal implementation details belong in code comments.
- Regenerate `RtxOptions.md` by running with `DXVK_DOCUMENTATION_WRITE_RTX_OPTIONS_MD=1`.

## Shader Code

Full guide: `src/dxvk/shaders/rtx/README.md`

Shaders use [Slang](https://github.com/shader-slang/slang) (GLSL-compatible). All RTX shaders live in `src/dxvk/shaders/rtx/`.

### File Extensions

| Extension | Purpose |
|-----------|---------|
| `*.h` | Structure definitions shared across files (and sometimes with CPU) |
| `*.slangh` | Implementations and helpers (this is what other files include) |
| `*.slang` | Generic or multi-stage shader entry files |
| `*.comp.slang` | Compute shaders |
| `*.vert.slang` | Vertex shaders |
| `*.frag.slang` | Fragment / pixel shaders |
| `*.rgen.slang` | Ray generation shaders |
| `*.rchit.slang` | Ray closest hit shaders |
| `*.rahit.slang` | Ray any hit shaders |
| `*.rmiss.slang` | Ray miss shaders |

### Naming

Files and folders use `lower_snake_case`, named after the primary type or functionality they provide.

### Shared C++/Shader Headers

Files in `src/dxvk/shaders/rtx/` with `.h` extension are often shared between C++ and Slang/HLSL via `#ifdef __cplusplus` guards or the `cpu_gpu_compat.h` helpers. Key examples:
- `rtx/pass/instance_definitions.h` — TLAS instance masks and custom-index encoding
- `rtx/utility/shader_types.h` — `vec4`, `vec3`, `vec2`, `uint` types compatible in both C++ and Slang
- `rtx/utility/cpu_gpu_compat.h` — cross-compile compatibility macros and helpers for dual-compile headers
- `rtx/pass/common_binding_indices.h` — Binding index constants

When modifying shared headers, ensure both C++ and Slang code paths remain consistent. For new dual-compile headers that need shared macros/utilities, include `rtx/utility/cpu_gpu_compat.h` at the top and `rtx/utility/cpu_gpu_compat_undef.h` at the end. GPU struct size/layout constants (e.g. `kSurfaceGPUSize`) must match the actual packed buffer layouts.

### Optional Feature Code

If you are adding a significant shader code path gated on an optional feature, read **`docs/ShaderVariants.md`** before writing any code — optional feature code must be a compile-time shader variant, not an unconditional `#define`.

### Slang Conventions

- Put opening braces on the next line for shader functions, conditionals and loops, including single-statement bodies. The same-line brace rule above applies to C++ only.
- Declare only one variable per declaration.
- `mat4x3` for 3x4 matrices (3 rows of 4 columns, row-major in Slang).
- `f16vec3` / `float16_t` for half-precision where appropriate.
- `BUFFER_ARRAY(bufferName, bufferIndex, elementIndex)` macro for bindless buffer access.
- `BINDING_INDEX_INVALID` sentinel for missing buffer bindings.
- Struct properties use getter/setter patterns with bitfield packing (see `surface.h`).

### C++ GPU Conventions

- `Matrix4` for 4x4 matrices, `Vector4` for 4-component vectors.
- `vec4` from `shader_types.h` is `alignas(16)` — 16 bytes, compatible with GPU layout.
- GPU buffer writes use `memcpy` for matrix rows or direct `vec4` assignment.

## Pull Requests

- Squash into a single commit before submitting.
- Limit changes to those required for the PR goal — no drive-by style fixes.
- Do not add AI-tool attribution to commit messages, MR descriptions or code comments, including `Co-Authored-By` trailers naming AI tools.
- Do not put email addresses or other personal information, such as names or usernames of non-contributors, local paths containing user names or machine names, in commit messages, MR descriptions, code or comments. This includes `Co-authored-by` trailers. Give only the co-author's name in them.
- Credit contributors in `src/dxvk/imgui/dxvk_imgui_about.cpp` under the appropriate category (A-Z by last name). NVIDIA employees belong in their respective category, such as "Engineering", "Art", or "Production", not "Github Contributors". Check existing credits before adding a name to avoid duplicates.


## Key Directories

| Path | Description |
|------|-------------|
| `src/dxvk/rtx_render/` | Core RTX rendering/runtime code |
| `src/dxvk/rtx_render/graph/` | Remix graph system and graph components |
| `src/dxvk/shaders/rtx/` | RTX shader code, shared CPU/GPU headers, and pass entry points |
| `src/dxvk/imgui/` | ImGui integration and developer UI |
| `src/usd-plugins/` | USD schema plugins built with the runtime |
| `src/util/` | Shared utility code |
| `public/include/` | Public Remix API / SDK headers |
| `bridge/` | 32-bit to 64-bit bridge |
| `tests/rtx/unit/` | Unit tests |
| `tests/rtx/apps/` | Small runtime/API test applications |
| `tests/rtx/dxvk_rt_testing/` | Image/capture regression tests and tooling (private NVIDIA GitLab) |
| `docs/` | Project documentation |
