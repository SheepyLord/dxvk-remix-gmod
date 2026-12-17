/*
* Copyright (c) 2021-2026, NVIDIA CORPORATION. All rights reserved.
*
* Permission is hereby granted, free of charge, to any person obtaining a
* copy of this software and associated documentation files (the "Software"),
* to deal in the Software without restriction, including without limitation
* the rights to use, copy, modify, merge, publish, distribute, sublicense,
* and/or sell copies of the Software, and to permit persons to whom the
* Software is furnished to do so, subject to the following conditions:
*
* The above copyright notice and this permission notice shall be included in
* all copies or substantial portions of the Software.
*
* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
* IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
* FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
* THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
* LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
* FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
* DEALINGS IN THE SOFTWARE.
*/

#define RTX_REMIX_PNEXT_CHECK_STRUCTS

#include "rtx_asset_data_manager.h"
#include "rtx_asset_replacer.h"
#include "rtx_light_manager.h"
#include "rtx_lights.h"
#include "rtx_objectpicking.h"
#include "rtx_option.h"
#include "rtx_option_manager.h"
#include "rtx_globals.h"
#include "rtx_gpu_resident_scene.h"
#include "rtx_options.h"
#include "rtx_debug_view.h"
#include "rtx_fork_game_state.h"
#include "rtx_weather.h"
#include "rtx_vr.h"
// NV-DXVK start: poster (GMod)
#include "rtx_poster.h"
#include "rtx_poster_instance.h"
// NV-DXVK end

#include "../dxvk_device.h"
#include "../dxvk_objects.h"
#include "../imgui/dxvk_imgui.h"
#include "rtx_context.h"
#include "rtx_ray_portal_manager.h"
#include "rtx_texture_manager.h"

#include <remix/remix_c.h>
#include "rtx_remix_api_buffer.h"
#include "rtx_remix_pnext.h"

#include "../dxvk_image.h"
#include "../dxvk_util.h"

#include "../../util/util_math.h"
#include "../../util/util_remix_api_texture.h"
#include "../../util/util_remix_api_version.h"
#include "../../util/util_vector.h"
#include "../../util/util_pack.h"
#include "../../util/util_string.h"
#include "../../util/util_sentry.h"

#include "../../d3d9/d3d9_swapchain.h"
#include "../../d3d9/d3d9_texture.h"

#include "rtx_option_layer.h"
#include "../../util/util_hash_set_layer.h"
#include "../../util/xxHash/xxhash.h"

#include "rtx_fork_hooks.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace dxvk {
  HRESULT CreateD3D9(
          bool           Extended,
          IDirect3D9Ex** ppDirect3D9Ex,
          bool           WithExternalSwapchain,
          bool           WithDrawCallConversion,
          bool           WithRemixAPI);

  extern bool g_allowSrgbConversionForOutput;
  extern bool g_forceKeepObjectPickingImage;
  extern bool g_remixApiEditorModeEnabled;   // defined in rtx_scene_manager.cpp

  extern std::array<uint8_t, 3> g_customHighlightColor;
}

namespace dxvk {
  // Because DrawCallState/LegacyMaterialData hide needed fields as private
  struct RemixAPIPrivateAccessor {
    static std::unique_ptr<ExternalDrawState> toRtDrawState(const remixapi_InstanceInfo& info);
  };
}

namespace {
  uint64_t s_apiVersion{ 0 };
  IDirect3D9Ex* s_dxvkD3D9 { nullptr };
  dxvk::D3D9DeviceEx* s_dxvkDevice { nullptr };
  // Lock order invariant:
  //   s_mutex is taken BEFORE dxvk::RtxOptionImpl::getUpdateMutex().
  // Any code path that needs both must respect this order. RtxOption mutators
  // (setValue / addHash / clearHash / removeHash and friends) internally
  // acquire the RtxOption update mutex, so callers that already hold s_mutex
  // (e.g. mutateTextureHashOption via remixapi_AddTextureHash /
  // remixapi_RemoveTextureHash) must not invert this order. Conversely, any
  // lambda enqueued via EmitCs that runs under the RtxOption update mutex
  // must not re-enter s_mutex.
  dxvk::mutex s_mutex {};
  std::atomic<uint64_t> s_nextMeshId { 1 };

  // Retained lights (SceneLightAdd) are LightManager's externally tracked lights, which are lit until they are removed.
  // The API thread checks the handed out ids under s_mutex, and only the command stream thread touches the lights.
  uint64_t s_nextRetainedLightId { 1 };
  std::unordered_set<uint64_t> s_retainedLightIds;
  std::unordered_map<uint64_t, dxvk::RtLight*> s_retainedLights;

  // Config layer handles are ids, which the API thread checks under s_mutex.
  // A layer stays registered while the API holds a reference, so the pointer stays valid until the last API release.
  // The layer registry is not owned by a device, so the ids stay valid across device registrations.
  struct ApiConfigLayer {
    dxvk::RtxOptionLayer* layer;
    uint32_t refCount;
  };
  uint64_t s_nextConfigLayerId { 1 };
  std::unordered_map<uint64_t, ApiConfigLayer> s_configLayers;
  std::unordered_map<const dxvk::RtxOptionLayer*, uint64_t> s_configLayerIds;

  // Frame-boundary callback state removed in migration #7c.
  // s_inFrame, s_beginCallback, s_endCallback, s_presentCallback now live in
  // rtx_fork_api_entry.cpp (anonymous namespace). Access via fork_hooks:
  //   notifyBeginScene()        — DrawInstance / DrawLightInstance call sites
  //   registerCallbacks()       — remixapi_RegisterCallbacks body
  //   shutdownCallbacks()       — remixapi_Shutdown
  //   presentCallbackDispatch() — remixapi_Present after native Present call

  // Global pending queues; applied to the device at safe points (frame/present)
  struct PendingLightUpdate { remixapi_LightHandle handle; std::optional<dxvk::RtLight> rtLight; };
  struct PendingDomeUpdate {
    remixapi_LightHandle handle;
    dxvk::Matrix4        transform;
    std::filesystem::path texturePath;
    dxvk::Vector3        radiance;
    // 0.1000.4: the dome's opacity and blend over the sky; an older client's dome replaces the sky (1), as before.
    float                opacity = 1.f;
    BlendType      blendType = BlendType::kAlpha;
  };
  struct PendingLightCreate {
    remixapi_LightHandle handle;
    std::optional<dxvk::RtLight> rtLight;
    bool isDome;
    dxvk::Vector3 radiance;
    dxvk::Matrix4 transform;
    std::filesystem::path texturePath;
    float opacity = 1.f;
    BlendType blendType = BlendType::kAlpha;
  };
  // Owned copy of a mesh surface buffered by remixapi_CreateMeshBatched
  // so the source pointers can safely go out of scope before the render
  // thread consumes them.
  struct OwnedSurface {
    std::vector<remixapi_HardcodedVertex> vertices;
    std::vector<uint32_t> indices;
    bool hasSkinning;
    uint32_t bonesPerVertex;
    std::vector<float> blendWeights;
    std::vector<uint32_t> blendIndices;
    remixapi_MaterialHandle material;
  };
  struct PendingMeshCreate {
    remixapi_MeshHandle handle;
    uint64_t hash;
    std::vector<OwnedSurface> surfaces;
  };
  // PendingScreenOverlay struct and s_pendingScreenOverlay optional were removed
  // in migration #7b. They now live exclusively in rtx_fork_api_entry.cpp
  // (anonymous namespace), where both the writer (fork_hooks::drawScreenOverlay)
  // and reader (fork_hooks::presentScreenOverlayFlush) reside.
  std::vector<PendingLightCreate> s_pendingLightCreates;
  std::vector<PendingLightUpdate> s_pendingLightUpdates;
  std::vector<PendingDomeUpdate>  s_pendingDomeUpdates;
  std::vector<remixapi_LightHandle> s_pendingLightDestroys;
  std::vector<PendingMeshCreate>    s_pendingMeshCreates;
  // Runtime-owned instance definitions. These deliberately store only the
  // base InstanceInfo so every pointer in the cached record remains valid.
  std::unordered_map<remixapi_PersistentInstanceHandle, remixapi_InstanceInfo> s_persistentInstances;
  std::atomic<uint64_t> s_nextPersistentInstanceHandle { 1 };
  // Persistent-instance lifecycle changes are collected from arbitrary API
  // call sites and applied on the CS thread by the native Present safe point.
  std::unordered_map<remixapi_PersistentInstanceHandle, remixapi_InstanceInfo> s_pendingPersistentInstanceUpserts;
  std::unordered_set<remixapi_PersistentInstanceHandle> s_pendingPersistentInstanceDestroys;
  // Track handles that were updated or created this frame to prevent re-adding after deletion in the same frame
  std::unordered_set<remixapi_LightHandle> s_handlesDeletedThisFrame;
  // Sticky: set once any external (C-API) light is registered. Used to gate the
  // per-frame persistent-light re-instancing on the native-D3D9 present path so
  // native-only consumers (no C-API lights) skip it entirely. See
  // remixapi_AutoInstancePersistentLights.
  std::atomic<bool> s_externalLightApiUsed { false };


  dxvk::D3D9DeviceEx* tryAsDxvk() {
    return s_dxvkDevice;
  }

  dxvk::WeatherBlender* getWeatherBlender(dxvk::D3D9DeviceEx* device) {
    return device
      ? device->GetDXVKDevice()->getCommon()->getSceneManager().getWeatherBlender()
      : nullptr;
  }

  void applyWeatherGameValue(dxvk::WeatherBlender* blender, const char* key, const char* value) {
    if (!blender || std::strncmp(key, "__weather.", 10) != 0) {
      return;
    }

    const char* sub = key + 10;
    if (std::strcmp(sub, "target") == 0) {
      blender->setTargetPreset(value);
      return;
    }

    char* end = nullptr;
    const float parsed = std::strtof(value, &end);
    if (end == value) {
      return;
    }

    if (std::strcmp(sub, "blend_seconds") == 0) {
      blender->setBlendSeconds(parsed);
    } else if (std::strcmp(sub, "drift_speed") == 0) {
      blender->setDriftSpeed(parsed);
    } else if (std::strcmp(sub, "drift_intensity") == 0) {
      blender->setDriftIntensity(parsed);
    }
  }

  void applyStoredWeatherGameValues(dxvk::D3D9DeviceEx* device) {
    dxvk::WeatherBlender* blender = getWeatherBlender(device);
    if (!blender) {
      return;
    }

    auto& store = dxvk::fork_game_state::GameStateStore::get();
    const char* keys[] = {
      "__weather.target",
      "__weather.blend_seconds",
      "__weather.drift_speed",
      "__weather.drift_intensity",
    };

    for (const char* key : keys) {
      std::string value;
      if (store.tryGet(key, value)) {
        applyWeatherGameValue(blender, key, value.c_str());
      }
    }
  }

  bool getWeatherGameValue(dxvk::D3D9DeviceEx* device, const char* key, std::string& value) {
    dxvk::WeatherBlender* blender = getWeatherBlender(device);
    if (!blender || std::strncmp(key, "__weather.", 10) != 0) {
      return false;
    }

    const char* sub = key + 10;
    if (std::strcmp(sub, "target") == 0) {
      value = blender->getTargetPreset();
    } else if (std::strcmp(sub, "current") == 0) {
      value = blender->getCurrentPreset();
    } else if (std::strcmp(sub, "previous") == 0) {
      value = blender->getPreviousPreset();
    } else if (std::strcmp(sub, "blend_progress") == 0) {
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), "%.4f", blender->getBlendProgress());
      value = buffer;
    } else if (std::strcmp(sub, "blend_seconds") == 0) {
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), "%.6f", blender->getBlendSeconds());
      value = buffer;
    } else if (std::strcmp(sub, "drift_speed") == 0) {
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), "%.6f", blender->getDriftSpeed());
      value = buffer;
    } else if (std::strcmp(sub, "drift_intensity") == 0) {
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), "%.6f", blender->getDriftIntensity());
      value = buffer;
    } else {
      return false;
    }
    return true;
  }


  // from rtx_mod_usd.cpp
  XXH64_hash_t hack_getNextGeomHash() {
    // This helper also runs from CS callbacks. It must not acquire s_mutex,
    // which API calls may hold while synchronizing the CS thread.
    static std::atomic<uint64_t> s_id { UINT64_MAX };
    const uint64_t id = s_id.fetch_sub(1, std::memory_order_relaxed) - 1;
    return XXH64(&id, sizeof(id), 0);
  }


  template<typename T>
  size_t sizeInBytes(const T* values, size_t count) {
    return sizeof(T) * count;
  }


  bool isHResultAliasedWithRemixErrorCode(HRESULT hr) {
    switch (hr) {
    case REMIXAPI_ERROR_CODE_HRESULT_NO_REQUIRED_GPU_FEATURES:
    case REMIXAPI_ERROR_CODE_HRESULT_DRIVER_VERSION_BELOW_MINIMUM:
    case REMIXAPI_ERROR_CODE_HRESULT_DXVK_INSTANCE_EXTENSION_FAIL:
    case REMIXAPI_ERROR_CODE_HRESULT_VK_CREATE_INSTANCE_FAIL:
    case REMIXAPI_ERROR_CODE_HRESULT_VK_CREATE_DEVICE_FAIL: return true;
    default: return false;
    }
  }


  namespace convert {
    using namespace dxvk;

    std::string tostr(const remixapi_MaterialHandle& h) {
      static_assert(sizeof(h) == sizeof(uint64_t));
      return std::to_string(reinterpret_cast<uint64_t>(h));
    }

    Matrix4 tomat4(const remixapi_Transform& transform) {
      const auto& m = transform.matrix;
      return Matrix4 {
        m[0][0], m[1][0], m[2][0], 0.f,
        m[0][1], m[1][1], m[2][1], 0.f,
        m[0][2], m[1][2], m[2][2], 0.f,
        m[0][3], m[1][3], m[2][3], 1.f
      };
    }

    Vector2 tovec2(const remixapi_Float2D& v) {
      return Vector2{ v.x, v.y };
    }

    Vector3 tovec3(const remixapi_Float3D& v) {
      return Vector3 { v.x, v.y, v.z };
    }

    Vector3d tovec3d(const remixapi_Float3D& v) {
      return Vector3d{ v.x, v.y, v.z };
    }

    std::vector<float> toAnimatedFloat1D(const remixapi_AnimatedFloat1D& animated) {
      std::vector<float> result;
      if (animated.pData && animated.numberElements > 0) {
        result.reserve(animated.numberElements);
        for (uint32_t i = 0; i < animated.numberElements; ++i) {
          result.push_back(animated.pData[i]);
        }
      }
      return result;
    }

    std::vector<vec2> toAnimatedFloat2D(const remixapi_AnimatedFloat2D& animated) {
      std::vector<vec2> result;
      if (animated.pData && animated.numberElements > 0) {
        result.reserve(animated.numberElements);
        for (uint32_t i = 0; i < animated.numberElements; ++i) {
          result.push_back(vec2(animated.pData[i].x, animated.pData[i].y));
        }
      }
      return result;
    }

    std::vector<vec3> toAnimatedFloat3D(const remixapi_AnimatedFloat3D& animated) {
      std::vector<vec3> result;
      if (animated.pData && animated.numberElements > 0) {
        result.reserve(animated.numberElements);
        for (uint32_t i = 0; i < animated.numberElements; ++i) {
          result.push_back(vec3(animated.pData[i].x, animated.pData[i].y, animated.pData[i].z));
        }
      }
      return result;
    }

    std::vector<vec4> toAnimatedFloat4D(const remixapi_AnimatedFloat4D& animated) {
      std::vector<vec4> result;
      if (animated.pData && animated.numberElements > 0) {
        result.reserve(animated.numberElements);
        for (uint32_t i = 0; i < animated.numberElements; ++i) {
          result.push_back(vec4(animated.pData[i].x, animated.pData[i].y, animated.pData[i].z, animated.pData[i].w));
        }
      }
      return result;
    }

    constexpr bool tobool(remixapi_Bool b) {
      return !!b;
    }

    std::filesystem::path topath(remixapi_Path p) {
      if (!p) {
        return {};
      }
      return p;
    }

    // A dome's opacity and blend type over the sky arrived in 0.1000.4 (upstream 0.7.0). An older client's dome struct
    // ends at colorTexture: its dome replaces the sky and lights the scene through it, as the fork's dome path did
    // (opacity 1, alpha blending).
    bool hasDomeBlend() {
      return s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 1000, 4);
    }

    bool isValidDomeBlend(const remixapi_LightInfoDomeEXT& dome) {
      return !hasDomeBlend() || (
        std::isfinite(dome.opacity) &&
        dome.blendType >= static_cast<int>(BlendType::kMinValue) &&
        dome.blendType <= static_cast<int>(BlendType::kMaxValue));
    }

    float todomeopacity(const remixapi_LightInfoDomeEXT& dome) {
      return hasDomeBlend() ? std::clamp(dome.opacity, 0.f, 1.f) : 1.f;
    }

    BlendType todomeblendtype(const remixapi_LightInfoDomeEXT& dome) {
      return hasDomeBlend() ? static_cast<BlendType>(dome.blendType) : BlendType::kAlpha;
    }

    // --

    struct PreloadSource {
      std::filesystem::path albedoTexture;
      std::filesystem::path normalTexture;
      std::filesystem::path tangentTexture;
      std::filesystem::path emissiveTexture;
      std::filesystem::path transmittanceTexture;
      std::filesystem::path roughnessTexture;
      std::filesystem::path metallicTexture;
      std::filesystem::path heightTexture;
      std::filesystem::path subsurfaceTransmittanceTexture;
      std::filesystem::path subsurfaceThicknessTexture;
      std::filesystem::path subsurfaceSingleScatteringAlbedoTexture;
      std::filesystem::path subsurfaceRadiusTexture;
    };

    PreloadSource makePreloadSource(const remixapi_MaterialInfo& info) {
      // TODO: C++20 designated initializers
      if (auto extOpaque = pnext::find<remixapi_MaterialInfoOpaqueEXT>(&info)) {
        auto extSubsurface = pnext::find<remixapi_MaterialInfoOpaqueSubsurfaceEXT>(&info);
        return PreloadSource {
          topath(info.albedoTexture),   // albedoTexture;
          topath(info.normalTexture),   // normalTexture;
          topath(info.tangentTexture),  // tangentTexture;
          topath(info.emissiveTexture), // emissiveTexture;
          {},                           // transmittanceTexture;
          topath(extOpaque->roughnessTexture),  // roughnessTexture;
          topath(extOpaque->metallicTexture),   // metallicTexture;
          topath(extOpaque->heightTexture),     // heightTexture;
          topath(extSubsurface ? extSubsurface->subsurfaceTransmittanceTexture          : nullptr), // subsurfaceTransmittanceTexture;
          topath(extSubsurface ? extSubsurface->subsurfaceThicknessTexture              : nullptr), // subsurfaceThicknessTexture;
          topath(extSubsurface ? extSubsurface->subsurfaceSingleScatteringAlbedoTexture : nullptr), // subsurfaceSingleScatteringAlbedoTexture;
          topath(s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 5, 1) && extSubsurface ? extSubsurface->subsurfaceRadiusTexture : nullptr), // subsurfaceRadiusTexture;
        };
      }
      if (auto extTranslucent = pnext::find<remixapi_MaterialInfoTranslucentEXT>(&info)) {
        return PreloadSource {
          topath(info.albedoTexture),   // albedoTexture;
          topath(info.normalTexture),   // normalTexture;
          topath(info.tangentTexture),  // tangentTexture;
          topath(info.emissiveTexture), // emissiveTexture;
          topath(extTranslucent->transmittanceTexture), // transmittanceTexture;
          {}, // roughnessTexture;
          {}, // metallicTexture;
          {}, // heightTexture;
          {}, // subsurfaceTransmittanceTexture;
          {}, // subsurfaceThicknessTexture;
          {}, // subsurfaceSingleScatteringAlbedoTexture;
          {}, // subsurfaceRadiusTexture;
        };
      }
      if (auto extPortal = pnext::find<remixapi_MaterialInfoPortalEXT>(&info)) {
        return PreloadSource {
          topath(info.albedoTexture),   // albedoTexture;
          topath(info.normalTexture),   // normalTexture;
          topath(info.tangentTexture),  // tangentTexture;
          topath(info.emissiveTexture), // emissiveTexture;
          {}, // transmittanceTexture;
          {}, // roughnessTexture;
          {}, // metallicTexture;
          {}, // heightTexture;
          {}, // subsurfaceTransmittanceTexture;
          {}, // subsurfaceThicknessTexture;
          {}, // subsurfaceSingleScatteringAlbedoTexture;
          {}, // subsurfaceRadiusTexture;
        };
      }
      return {};
    }

    MaterialData toRtMaterialFinalized(dxvk::DxvkContext& ctx, const MaterialData& materialWithoutPreload, const PreloadSource& preload) {
      auto preloadTexture = [&ctx](const std::filesystem::path& path)->TextureRef {
        if (path.empty()) {
          return {};
        }

        // Fork hook: support "0x<hex>" pseudo-paths that refer to API-uploaded
        // textures by handle (CreateTextureFromFile, CreateTextureFromMemory) or by
        // image hash (remixapi_CreateTexture).
        TextureRef hashRef;
        if (dxvk::fork_hooks::textureHashPathLookup(ctx, path, hashRef)) {
          return hashRef;
        }

        auto assetData = AssetDataManager::get().findAsset(path.string());
        if (assetData == nullptr) {
          return {};
        }
        auto uploadedTexture = ctx.getCommonObjects()->getTextureManager()
          .preloadTextureAsset(assetData, dxvk::ColorSpace::AUTO, false);
        return TextureRef { uploadedTexture };
      };

      // The GPU-resident scene creates surface materials without a draw call to take a sampler from,
      // so its materials carry their own sampler.
      auto finalize = [&ctx](MaterialData material) {
        if (!ctx.getCommonObjects()->getSceneManager().tryGpuResidentScene()) {
          return material;
        }
        DxvkSamplerCreateInfo info {};
        material.populateSamplerInfo(info);
        Rc<DxvkSampler> sampler = ctx.getCommonObjects()->getResources().getSampler(
          info.magFilter,
          VK_SAMPLER_MIPMAP_MODE_LINEAR,
          info.addressModeU,
          info.addressModeV,
          VK_SAMPLER_ADDRESS_MODE_REPEAT,
          info.borderColor);
        std::visit([&](auto& value) { value.setSamplerOverride(sampler); }, material.m_data);
        return material;
      };

      switch (materialWithoutPreload.getType()) {
      case MaterialDataType::Opaque:
      {
        const auto& src = materialWithoutPreload.getOpaqueMaterialData();
        return finalize(MaterialData { OpaqueMaterialData{
          preloadTexture(preload.albedoTexture),
          preloadTexture(preload.normalTexture),
          preloadTexture(preload.tangentTexture),
          preloadTexture(preload.heightTexture),
          preloadTexture(preload.roughnessTexture),
          preloadTexture(preload.metallicTexture),
          preloadTexture(preload.emissiveTexture),
          preloadTexture(preload.subsurfaceTransmittanceTexture),
          preloadTexture(preload.subsurfaceThicknessTexture),
          preloadTexture(preload.subsurfaceSingleScatteringAlbedoTexture),
          preloadTexture(preload.subsurfaceRadiusTexture),
          TextureRef(),
          src.getAnisotropyConstant(),
          src.getEmissiveIntensity(),
          src.getEmissiveAdaptiveIntensity(),
          src.getAlbedoConstant(),
          src.getOpacityConstant(),
          src.getRoughnessConstant(),
          src.getMetallicConstant(),
          src.getEmissiveColorConstant(),
          src.getEnableEmission(),
          src.getEmissiveAlphaMask(),
          src.getEmissiveAlphaInvert(),
          src.getEmissiveColorTint(),
          src.getSkyLitParticle(), // fork (2026-07-26): sky-lit particle flag rides through preload
          src.getSpriteSheetRows(),
          src.getSpriteSheetCols(),
          src.getSpriteSheetFPS(),
          src.getEnableThinFilm(),
          src.getAlphaIsThinFilmThickness(),
          src.getThinFilmThicknessConstant(),
          src.getUseLegacyAlphaState(),
          src.getBlendEnabled(),
          src.getBlendType(),
          src.getInvertedBlend(),
          src.getAlphaTestType(),
          src.getAlphaTestReferenceValue(),
          src.getDisplaceIn(),
          src.getDisplaceOut(),
          src.getSubsurfaceTransmittanceColor(),
          src.getSubsurfaceMeasurementDistance(),
          src.getSubsurfaceSingleScatteringAlbedo(),
          src.getSubsurfaceVolumetricAnisotropy(),
          src.getSubsurfaceDiffusionProfile(),
          src.getSubsurfaceRadius(),
          src.getSubsurfaceRadiusScale(),
          src.getSubsurfaceMaxSampleRadius(),
          src.getFilterMode(),
          src.getWrapModeU(),
          src.getWrapModeV(),
          src.getEnableDLSSControlMask(),
          src.getDLSSControlMaskIntensity(),
          src.getDLSSControlMaskToneStrength(),
          src.getDLSSControlMaskStructuralStrength(),
          src.getTextureScrollRate(),
          src.getTextureScrollAngle(),
          src.getTextureScale(),
          src.getTextureOffset(),
          src.getTextureRotation()
        } });
      }
      case MaterialDataType::Translucent: 
      {
        const auto& src = materialWithoutPreload.getTranslucentMaterialData();
        return finalize(MaterialData { TranslucentMaterialData {
          preloadTexture(preload.normalTexture),
          preloadTexture(preload.transmittanceTexture),
          preloadTexture(preload.emissiveTexture),
          src.getRefractiveIndex(),
          src.getTransmittanceColor(),
          src.getTransmittanceMeasurementDistance(),
          src.getEnableEmission(),
          src.getEmissiveIntensity(),
          src.getEmissiveColorConstant(),
          src.getSpriteSheetRows(),
          src.getSpriteSheetCols(),
          src.getSpriteSheetFPS(),
          src.getEnableThinWalled(),
          src.getThinWallThickness(),
          src.getEnableDiffuseLayer(),
          src.getEnableTransmissionMask(),
          src.getFilterMode(),
          src.getWrapModeU(),
          src.getWrapModeV(),
          src.getTextureScrollRate(),
          src.getTextureScrollAngle(),
          src.getTextureScale(),
          src.getTextureOffset(),
          src.getTextureRotation()
        } });
      }
      case MaterialDataType::RayPortal:
      {
        const auto& src = materialWithoutPreload.getRayPortalMaterialData();
        return finalize(MaterialData { RayPortalMaterialData {
          preloadTexture(preload.emissiveTexture),
          {}, // unused
          src.getRayPortalIndex(),
          src.getSpriteSheetRows(),
          src.getSpriteSheetCols(),
          src.getSpriteSheetFPS(),
          src.getRotationSpeed(),
          src.getEnableEmission(),
          src.getEmissiveIntensity(),
          src.getFilterMode(),
          src.getWrapModeU(),
          src.getWrapModeV()
        } });
      }
      default: assert(0); return materialWithoutPreload;
      }
    }

    MaterialData toRtMaterialWithoutTexturePreload(const remixapi_MaterialInfo& info) {
      // The texture transform fields arrived in 0.1000.2 on the fork's API line (0.6.6 upstream). Every fork
      // version compares above 0.6.6, so a 0.1000.1 module's material must not be read past its own fields.
      const bool hasTextureTransform = s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 1000, 2);
      if (auto extOpaque = pnext::find<remixapi_MaterialInfoOpaqueEXT>(&info)) {
        auto extSubsurface = pnext::find<remixapi_MaterialInfoOpaqueSubsurfaceEXT>(&info);
        // The DLSS control mask fields arrived in 0.1000.1 on the fork's API line (0.6.5 upstream).
        const bool hasDlssControlMask = s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 1000, 1);
        return MaterialData { OpaqueMaterialData {
          {},
          {},
          {},
          {},
          {},
          {},
          {},
          {},
          {},
          {},
          {},
          {},
          extOpaque->anisotropy,
          info.emissiveIntensity,
          0.f, // Adaptive emission is authored through USD; the public API remains unchanged.
          tovec3(extOpaque->albedoConstant),
          extOpaque->opacityConstant,
          extOpaque->roughnessConstant,
          extOpaque->metallicConstant,
          tovec3(info.emissiveColorConstant),
          info.emissiveIntensity > 0.f,
          false, // EmissiveAlphaMask - not used for API materials
          false, // EmissiveAlphaInvert - not used for API materials
          Vector3(1.0f, 1.0f, 1.0f), // EmissiveColorTint - white default for API materials
          false, // fork (2026-07-26): OpaqueMaterial::SkyLitParticle - not exposed via remixapi
          info.spriteSheetRow,
          info.spriteSheetCol,
          info.spriteSheetFps,
          tobool(extOpaque->thinFilmThickness_hasvalue),
          tobool(extOpaque->alphaIsThinFilmThickness),
          extOpaque->thinFilmThickness_hasvalue ? extOpaque->thinFilmThickness_value : 200.f, // default OpaqueMaterial::ThinFilmThicknessConstant
          tobool(extOpaque->useDrawCallAlphaState), // OpaqueMaterial::UseLegacyAlphaState
          tobool(extOpaque->blendType_hasvalue),
          extOpaque->blendType_hasvalue ? static_cast<BlendType>(extOpaque->blendType_value) : BlendType::kAlpha,  // default OpaqueMaterial::BlendType
          tobool(extOpaque->invertedBlend),
          static_cast<AlphaTestType>(extOpaque->alphaTestType),
          extOpaque->alphaReferenceValue,
          extOpaque->displaceIn,
          (s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 4, 2)) ? extOpaque->displaceOut : 0.f,
          extSubsurface ? tovec3(extSubsurface->subsurfaceTransmittanceColor) : Vector3{ 0.5f, 0.5f, 0.5f },
          extSubsurface ? extSubsurface->subsurfaceMeasurementDistance : 0.f,
          extSubsurface ? tovec3(extSubsurface->subsurfaceSingleScatteringAlbedo) : Vector3{ 0.5f, 0.5f, 0.5f },
          extSubsurface ? extSubsurface->subsurfaceVolumetricAnisotropy : 0.f,
          extSubsurface ? static_cast<bool>(extSubsurface->subsurfaceDiffusionProfile) : false,
          extSubsurface ? tovec3(extSubsurface->subsurfaceRadius) : Vector3{ 0.5f, 0.5f, 0.5f },
          extSubsurface ? extSubsurface->subsurfaceRadiusScale : 0.f,
          extSubsurface ? extSubsurface->subsurfaceMaxSampleRadius : 0.f,
          info.filterMode,
          info.wrapModeU,
          info.wrapModeV,
          tobool(extOpaque->enableDlssControlMask),
          extOpaque->dlssControlMaskIntensity,
          extOpaque->dlssControlMaskToneStrength,
          extOpaque->dlssControlMaskStructuralStrength,
          extOpaque->textureScrollRate,
          extOpaque->textureScrollAngle,
          extOpaque->textureScale_hasvalue ? tovec2(extOpaque->textureScale_value) : Vector2(1.f),
          tovec2(extOpaque->textureOffset),
          extOpaque->textureRotation,
        } };
      }
      if (auto extTranslucent = pnext::find<remixapi_MaterialInfoTranslucentEXT>(&info)) {
        return MaterialData { TranslucentMaterialData {
          {},
          {},
          {},
          extTranslucent->refractiveIndex,
          tovec3(extTranslucent->transmittanceColor),
          extTranslucent->transmittanceMeasurementDistance,
          info.emissiveIntensity > 0.f,
          info.emissiveIntensity,
          tovec3(info.emissiveColorConstant),
          info.spriteSheetRow,
          info.spriteSheetCol,
          info.spriteSheetFps,
          tobool(extTranslucent->thinWallThickness_hasvalue),
          extTranslucent->thinWallThickness_hasvalue ? extTranslucent->thinWallThickness_value : 0.001f, // default TranslucentMaterial::ThinWallThickness
          tobool(extTranslucent->useDiffuseLayer),
          false, // enableTransmissionMask is currently authored through USD/MDL only
          info.filterMode,
          info.wrapModeU,
          info.wrapModeV,
          extTranslucent->textureScrollRate,
          extTranslucent->textureScrollAngle,
          extTranslucent->textureScale_hasvalue ? tovec2(extTranslucent->textureScale_value) : Vector2(1.f),
          tovec2(extTranslucent->textureOffset),
          extTranslucent->textureRotation,
        } };
      }
      if (auto extPortal = pnext::find<remixapi_MaterialInfoPortalEXT>(&info)) {
        return MaterialData { RayPortalMaterialData {
          {},
          {}, // unused
          extPortal->rayPortalIndex,
          info.spriteSheetRow,
          info.spriteSheetCol,
          info.spriteSheetFps,
          extPortal->rotationSpeed,
          info.emissiveIntensity > 0.f,
          info.emissiveIntensity,
          info.filterMode,
          info.wrapModeU,
          info.wrapModeV,
        } };
      }

      assert(0);
      return MaterialData { OpaqueMaterialData {} };
    }

    // --
    CameraType::Enum toRtCameraType(remixapi_CameraType from) {
      switch (from) {
      case REMIXAPI_CAMERA_TYPE_WORLD: return CameraType::Main;
      case REMIXAPI_CAMERA_TYPE_VIEW_MODEL: return CameraType::ViewModel;
      case REMIXAPI_CAMERA_TYPE_SKY: return CameraType::Sky;
      default: assert(0); return CameraType::Main;
      }
    }

    struct ExternalCameraInfo {
      CameraType::Enum type {};
      Matrix4 worldToView {};
      Matrix4 viewToProjection {};
    };

    ExternalCameraInfo toRtCamera(const remixapi_CameraInfo& info) {
      if (auto params = pnext::find<remixapi_CameraInfoParameterizedEXT>(&info)) {
        auto result = ExternalCameraInfo {
          toRtCameraType(info.type),
        };
        {
          const auto newViewToWorld = Matrix4d {
           Vector4d{ normalize(tovec3d(params->right)), 0.0 },
           Vector4d{ normalize(tovec3d(params->up)), 0.0 },
           Vector4d{ normalize(tovec3d(params->forward)), 0.0 },
           Vector4d{ tovec3d(params->position), 1.0 },
          };
          result.worldToView = inverse(newViewToWorld);
        }
        {
          constexpr bool isLhs = true;
          auto proj = float4x4 {};
          proj.SetupByHalfFovy(
            DegToRad(params->fovYInDegrees) / 2,
            params->aspect,
            params->nearPlane,
            params->farPlane,
            isLhs ? PROJ_LEFT_HANDED : 0);
          static_assert(sizeof(result.viewToProjection) == sizeof(proj));
          memcpy(&result.viewToProjection, &proj, sizeof(float4x4));
        }
        return result;
      }
      return ExternalCameraInfo {
        toRtCameraType(info.type),
        Matrix4 { info.view },
        Matrix4 { info.projection },
      };
    }

    // --

    std::optional<RtLightShaping> toRtLightShaping(const remixapi_LightInfoLightShaping* info) {
      if (info) {
        return RtLightShaping::tryCreate(
          true,
          tovec3(info->direction),
          std::cos(DegToRad(info->coneAngleDegrees)),
          info->coneSoftness,
          info->focusExponent
        );
      }

      // Note: Default constructed Light Shaping returned when no info is provided to have a valid but disabled
      // Light Shaping object (different from returning an empty optional here, which means creation of a Light
      // Shaping failed).
      return RtLightShaping{};
    }

    std::optional<RtLight> toRtLight(const remixapi_LightInfo& info) {
      if (auto src = pnext::find<remixapi_LightInfoUSDEXT>(&info)) {
        if (auto lightData = LightData::tryCreate(*src)) {
          return lightData->toRtLight();
        }
        return {};
      }
      if (auto src = pnext::find<remixapi_LightInfoSphereEXT>(&info)) {
        const auto shaping = toRtLightShaping(src->shaping_hasvalue ? &src->shaping_value : nullptr);

        if (!shaping.has_value()) {
          return {};
        }

        return RtSphereLight::tryCreate(
          tovec3(src->position),
          tovec3(info.radiance),
          src->radius,
          *shaping,
          src->volumetricRadianceScale
        );
      }
      if (auto src = pnext::find<remixapi_LightInfoRectEXT>(&info)) {
        const auto shaping = toRtLightShaping(src->shaping_hasvalue ? &src->shaping_value : nullptr);

        if (!shaping.has_value()) {
          return {};
        }

        return RtRectLight::tryCreate(
          tovec3(src->position),
          Vector2{src->xSize, src->ySize},
          tovec3(src->xAxis),
          tovec3(src->yAxis),
          tovec3(src->direction),
          tovec3(info.radiance),
          *shaping,
          src->volumetricRadianceScale
        );
      }
      if (auto src = pnext::find<remixapi_LightInfoDiskEXT>(&info)) {
        const auto shaping = toRtLightShaping(src->shaping_hasvalue ? &src->shaping_value : nullptr);

        if (!shaping.has_value()) {
          return {};
        }

        return RtDiskLight::tryCreate(
          tovec3(src->position),
          Vector2{src->xRadius, src->yRadius},
          tovec3(src->xAxis),
          tovec3(src->yAxis),
          tovec3(src->direction),
          tovec3(info.radiance),
          *shaping,
          src->volumetricRadianceScale
        );
      }
      if (auto src = pnext::find<remixapi_LightInfoCylinderEXT>(&info)) {
        return RtCylinderLight::tryCreate(
          tovec3(src->position),
          src->radius,
          tovec3(src->axis),
          src->axisLength,
          tovec3(info.radiance),
          src->volumetricRadianceScale
        );
      }
      if (auto src = pnext::find<remixapi_LightInfoDistantEXT>(&info)) {
        return RtDistantLight::tryCreate(
          tovec3(src->direction),
          DegToRad(src->angularDiameterDegrees * 0.5f),
          tovec3(info.radiance),
          src->volumetricRadianceScale
        );
      }

      // Note: Return an empty optional if the LightInfo struct does not contain a supported
      // LightInfo extension struct.
      return {};
    }

    // --

    CameraType::Enum categoryToCameraType(remixapi_InstanceCategoryFlags flags) {
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_VIEW_MODEL) {
        return CameraType::ViewModel;
      }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_SKY) {
        return CameraType::Sky;
      }
      return CameraType::Main;
    }

    CategoryFlags toRtCategories(remixapi_InstanceCategoryFlags flags) {
      CategoryFlags result { 0 };
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_WORLD_UI                 ){ result.set(InstanceCategories::WorldUI               ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_WORLD_MATTE              ){ result.set(InstanceCategories::WorldMatte            ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_SKY                      ){ result.set(InstanceCategories::Sky                   ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_IGNORE                   ){ result.set(InstanceCategories::Ignore                ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_IGNORE_LIGHTS            ){ result.set(InstanceCategories::IgnoreLights          ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_IGNORE_ANTI_CULLING      ){ result.set(InstanceCategories::IgnoreAntiCulling     ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_IGNORE_MOTION_BLUR       ){ result.set(InstanceCategories::IgnoreMotionBlur      ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_IGNORE_OPACITY_MICROMAP  ){ result.set(InstanceCategories::IgnoreOpacityMicromap ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_IGNORE_ALPHA_CHANNEL     ){ result.set(InstanceCategories::IgnoreAlphaChannel    ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_HIDDEN                   ){ result.set(InstanceCategories::Hidden                ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_PARTICLE                 ){ result.set(InstanceCategories::Particle              ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_BEAM                     ){ result.set(InstanceCategories::Beam                  ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_STATIC             ){ result.set(InstanceCategories::DecalStatic           ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_DYNAMIC            ){ result.set(InstanceCategories::DecalDynamic          ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_SINGLE_OFFSET      ){ result.set(InstanceCategories::DecalSingleOffset     ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_DECAL_NO_OFFSET          ){ result.set(InstanceCategories::DecalNoOffset         ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_ALPHA_BLEND_TO_CUTOUT    ){ result.set(InstanceCategories::AlphaBlendToCutout    ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_TERRAIN                  ){ result.set(InstanceCategories::Terrain               ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_ANIMATED_WATER           ){ result.set(InstanceCategories::AnimatedWater         ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_THIRD_PERSON_PLAYER_MODEL){ result.set(InstanceCategories::ThirdPersonPlayerModel); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_THIRD_PERSON_PLAYER_BODY ){ result.set(InstanceCategories::ThirdPersonPlayerBody ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_IGNORE_BAKED_LIGHTING    ){ result.set(InstanceCategories::IgnoreBakedLighting   ); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_PARTICLE_EMITTER)         { result.set(InstanceCategories::ParticleEmitter); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_SMOOTH_NORMALS)            { result.set(InstanceCategories::SmoothNormals); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_HAIR_CARDS)                { result.set(InstanceCategories::HairCards); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_LEGACY_EMISSIVE)           { result.set(InstanceCategories::LegacyEmissive); }
      if (flags & REMIXAPI_INSTANCE_CATEGORY_BIT_SLUDGE)                    { result.set(InstanceCategories::Sludge); }
      
      // MmdAlpha is selected by the texture-category hook (also for API submissions)
      // or a USD category, not a new public SDK bit. Preserve every published ABI bit.
      static_assert((int)InstanceCategories::Count == 28, "Instance categories changed, please update Remix SDK mapping");
      return result;
    }

    RtxParticleSystemDesc toRtParticleDesc(const remixapi_InstanceInfoParticleSystemLegacyEXT& info) {
      RtxParticleSystemDesc desc {};

      // Lifetimes
      desc.minTimeToLive = info.minTimeToLive;
      desc.maxTimeToLive = info.maxTimeToLive;

      // Initial 
      desc.spawnRatePerSecond = info.spawnRatePerSecond;
      desc.initialVelocityFromMotion = info.initialVelocityFromMotion;
      desc.initialVelocityFromNormal = info.initialVelocityFromNormal;
      desc.initialVelocityConeAngleDegrees = info.initialVelocityConeAngleDegrees;
      desc.gravityForce = info.gravityForce;
      desc.motionTrailMultiplier = info.motionTrailMultiplier;

      // Turbulence
      desc.turbulenceFrequency = info.turbulenceFrequency;
      desc.turbulenceForce = info.turbulenceForce;

      // Convert spawn/target pairs to 2-element animated vectors
      // Color: spawn at index 0, target at index 1
      desc.minColor = { vec4(info.minSpawnColor.x, info.minSpawnColor.y, info.minSpawnColor.z, info.minSpawnColor.w), 
                        vec4(info.minTargetColor.x, info.minTargetColor.y, info.minTargetColor.z, info.minTargetColor.w) };
      desc.maxColor = { vec4(info.maxSpawnColor.x, info.maxSpawnColor.y, info.maxSpawnColor.z, info.maxSpawnColor.w), 
                        vec4(info.maxTargetColor.x, info.maxTargetColor.y, info.maxTargetColor.z, info.maxTargetColor.w) };

      // Size: spawn at index 0, target at index 1
      desc.minSize = { vec2(info.minSpawnSize, info.minSpawnSize), vec2(info.minTargetSize, info.minTargetSize) };
      desc.maxSize = { vec2(info.maxSpawnSize, info.maxSpawnSize), vec2(info.maxTargetSize, info.maxTargetSize) };

      // Rotation speed: spawn at index 0, target at index 1
      desc.minRotationSpeed = { info.minSpawnRotationSpeed, info.minTargetRotationSpeed };
      desc.maxRotationSpeed = { info.maxSpawnRotationSpeed, info.maxTargetRotationSpeed };

      // Velocity: spawn at index 0, target at index 1
      desc.maxVelocity = { vec3(info.maxSpeed, info.maxSpeed, info.maxSpeed), vec3(info.maxSpeed, info.maxSpeed, info.maxSpeed) };

      // Collision
      desc.collisionThickness = info.collisionThickness;
      desc.collisionRestitution = info.collisionRestitution;
      desc.collisionMode = ParticleCollisionMode::Bounce;

      // Counts/flags
      desc.maxNumParticles = info.maxNumParticles;
      desc.useTurbulence = static_cast<uint8_t>(info.useTurbulence);
      desc.alignParticlesToVelocity = static_cast<uint8_t>(info.alignParticlesToVelocity);
      desc.useSpawnTexcoords = static_cast<uint8_t>(info.useSpawnTexcoords);
      desc.enableCollisionDetection = static_cast<uint8_t>(info.enableCollisionDetection);
      desc.enableMotionTrail = static_cast<uint8_t>(info.enableMotionTrail);
      desc.hideEmitter = static_cast<uint8_t>(info.hideEmitter);

      // Types/modes
      desc.billboardType = static_cast<ParticleBillboardType>(info.billboardType);
      desc.spriteSheetMode = ParticleSpriteSheetMode::UseMaterialSpriteSheet;
      desc.randomFlipAxis = ParticleRandomFlipAxis::None;

      return desc;
    }

    RtxParticleSystemDesc toRtParticleDesc(const remixapi_InstanceInfoParticleSystemEXT& info) {
      RtxParticleSystemDesc desc;
      desc.maxNumParticles = info.maxNumParticles;

      // Animated float conversions
      desc.minColor = toAnimatedFloat4D(info.minColor);
      desc.maxColor = toAnimatedFloat4D(info.maxColor);
      desc.minRotationSpeed = toAnimatedFloat1D(info.minRotationSpeed);
      desc.maxRotationSpeed = toAnimatedFloat1D(info.maxRotationSpeed);
      desc.minSize = toAnimatedFloat2D(info.minSize);
      desc.maxSize = toAnimatedFloat2D(info.maxSize);
      desc.maxVelocity = toAnimatedFloat3D(info.maxVelocity);

      desc.minTimeToLive = info.minTimeToLive;
      desc.maxTimeToLive = info.maxTimeToLive;
      desc.initialVelocityFromNormal = info.initialVelocityFromNormal;
      desc.initialVelocityConeAngleDegrees = info.initialVelocityConeAngleDegrees;
      desc.initialVelocityFromMotion = info.initialVelocityFromMotion;
      desc.turbulenceFrequency = info.turbulenceFrequency;
      desc.turbulenceForce = info.turbulenceForce;
      desc.motionTrailMultiplier = info.motionTrailMultiplier;
      desc.spawnRatePerSecond = info.spawnRatePerSecond;
      desc.collisionThickness = info.collisionThickness;
      desc.collisionRestitution = info.collisionRestitution;
      desc.gravityForce = info.gravityForce;
      desc.billboardType = static_cast<ParticleBillboardType>(info.billboardType);
      desc.hideEmitter = static_cast<uint8_t>(info.hideEmitter);
      desc.enableMotionTrail = static_cast<uint8_t>(info.enableMotionTrail);
      desc.useTurbulence = static_cast<uint8_t>(info.useTurbulence);
      desc.alignParticlesToVelocity = static_cast<uint8_t>(info.alignParticlesToVelocity);
      desc.useSpawnTexcoords = static_cast<uint8_t>(info.useSpawnTexcoords);
      desc.enableCollisionDetection = static_cast<uint8_t>(info.enableCollisionDetection);
      desc.dragCoefficient = info.dragCoefficient;
      desc.initialRotationDeviationDegrees = info.initialRotationDeviationDegrees;
      desc.spawnBurstDuration = info.spawnBurstDuration;
      desc.attractorRadius = info.attractorRadius;
      desc.attractorPosition = tovec3(info.attractorPosition);
      desc.attractorForce = info.attractorForce;
      desc.spriteSheetMode = static_cast<ParticleSpriteSheetMode>(info.spriteSheetMode);
      desc.collisionMode = static_cast<ParticleCollisionMode>(info.collisionMode);
      desc.randomFlipAxis = static_cast<ParticleRandomFlipAxis>(info.randomFlipAxis);
      desc.restrictVelocityX = static_cast<uint8_t>(info.restrictVelocityX);
      desc.restrictVelocityY = static_cast<uint8_t>(info.restrictVelocityY);
      desc.restrictVelocityZ = static_cast<uint8_t>(info.restrictVelocityZ);

      return desc;
    }

    std::unique_ptr<dxvk::ExternalDrawState> toRtDrawState(const remixapi_InstanceInfo& info) {
      return RemixAPIPrivateAccessor::toRtDrawState(info);
    }
  }
}

std::unique_ptr<dxvk::ExternalDrawState> dxvk::RemixAPIPrivateAccessor::toRtDrawState(const remixapi_InstanceInfo& info)
{
  auto state = std::make_unique<dxvk::ExternalDrawState>();
  const CameraType::Enum cameraType = convert::categoryToCameraType(info.categoryFlags);

  auto& prototype = state->drawCall;
  {
    prototype.cameraType = cameraType;
    prototype.transformData.objectToWorld = convert::tomat4(info.transform);
    prototype.transformData.texgenMode = TexGenMode::None;
    prototype.categories = convert::toRtCategories(info.categoryFlags);
  }

  if (auto objectPicking = pnext::find<remixapi_InstanceInfoObjectPickingEXT>(&info)) {
    prototype.drawCallID = objectPicking->objectPickingValue;
  }
  if (auto particlePicking = pnext::find<remixapi_InstanceInfoParticleObjectPickingEXT>(&info)) {
    prototype.particleObjectPickingValue = particlePicking->objectPickingValue;
  }

  if (auto extBones = pnext::find<remixapi_InstanceInfoBoneTransformsEXT>(&info)) {
    const uint32_t boneCount =
      extBones->boneTransforms_count < REMIXAPI_INSTANCE_INFO_MAX_BONES_COUNT ?
      extBones->boneTransforms_count : REMIXAPI_INSTANCE_INFO_MAX_BONES_COUNT;
    prototype.skinningData.minBoneIndex = 0;
    prototype.skinningData.numBones = boneCount;
    prototype.skinningData.numBonesPerVertex = prototype.getGeometryData().numBonesPerVertex;
    prototype.skinningData.pBoneMatrices.resize(boneCount);
    for (uint32_t boneIdx = 0; boneIdx < boneCount; boneIdx++) {
      prototype.skinningData.pBoneMatrices[boneIdx] = convert::tomat4(extBones->boneTransforms_values[boneIdx]);
    }
    prototype.skinningData.computeHash();
  }

  if (auto extBlend = pnext::find<remixapi_InstanceInfoBlendEXT>(&info)) {
    prototype.materialData.alphaTestEnabled = extBlend->alphaTestEnabled;
    prototype.materialData.alphaTestReferenceValue = extBlend->alphaTestReferenceValue;
    prototype.materialData.alphaTestCompareOp = (VkCompareOp) extBlend->alphaTestCompareOp;
    prototype.materialData.blendMode.enableBlending = extBlend->alphaBlendEnabled;
    prototype.materialData.textureColorOperation = (DxvkRtTextureOperation) extBlend->textureColorOperation;
    prototype.materialData.textureColorArg1Source = (RtTextureArgSource) extBlend->textureColorArg1Source;
    prototype.materialData.textureColorArg2Source = (RtTextureArgSource) extBlend->textureColorArg2Source;
    prototype.materialData.textureAlphaOperation = (DxvkRtTextureOperation) extBlend->textureAlphaOperation;
    prototype.materialData.textureAlphaArg1Source = (RtTextureArgSource) extBlend->textureAlphaArg1Source;
    prototype.materialData.textureAlphaArg2Source = (RtTextureArgSource) extBlend->textureAlphaArg2Source;
    prototype.materialData.tFactor = extBlend->tFactor;
    prototype.materialData.isTextureFactorBlend = extBlend->isTextureFactorBlend;
    prototype.materialData.isVertexColorBakedLighting = (s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 5, 2)) ? extBlend->isVertexColorBakedLighting : RtxOptions::vertexColorIsBakedLighting();
    prototype.materialData.blendMode.colorSrcFactor = (VkBlendFactor) extBlend->srcColorBlendFactor;
    prototype.materialData.blendMode.colorDstFactor = (VkBlendFactor) extBlend->dstColorBlendFactor;
    prototype.materialData.blendMode.colorBlendOp = (VkBlendOp) extBlend->colorBlendOp;
    prototype.materialData.blendMode.alphaSrcFactor = (VkBlendFactor) extBlend->srcAlphaBlendFactor;
    prototype.materialData.blendMode.alphaDstFactor = (VkBlendFactor) extBlend->dstAlphaBlendFactor;
    prototype.materialData.blendMode.alphaBlendOp = (VkBlendOp) extBlend->alphaBlendOp;
    prototype.materialData.blendMode.writeMask = (VkColorComponentFlags) extBlend->writeMask;
  }

  if (auto extParticles = pnext::find<remixapi_InstanceInfoParticleSystemEXT>(&info)) {
    state->optionalParticleDesc.emplace(convert::toRtParticleDesc(*extParticles));
  }
  if (auto extParticles = pnext::find<remixapi_InstanceInfoParticleSystemLegacyEXT>(&info)) {
    state->optionalParticleDesc.emplace(convert::toRtParticleDesc(*extParticles));
  }
  if (auto distribution = pnext::find<remixapi_InstanceInfoParticleSpawnDistributionEXT>(&info)) {
    if (state->optionalParticleDesc) {
      state->optionalParticleDesc->spawnDistribution = distribution->spawnDistribution == REMIXAPI_PARTICLE_SPAWN_DISTRIBUTION_BY_SURFACE_AREA;
    }
  }

  if (auto screenSize = pnext::find<remixapi_InstanceInfoParticleScreenSizeEXT>(&info)) {
    if (state->optionalParticleDesc) {
      state->optionalParticleDesc->minScreenSize = screenSize->minScreenSize;
      state->optionalParticleDesc->maxScreenSize = screenSize->maxScreenSize;
      state->optionalParticleDesc->screenSizeCoverage = screenSize->screenSizeCoverage;
    }
  }

  if (auto mask = pnext::find<remixapi_InstanceInfoParticleSpawnMaskEXT>(&info)) {
    if (state->optionalParticleDesc) {
      state->optionalParticleDesc->spawnMaskSource = uint32_t(mask->maskSource);
      state->optionalParticleDesc->spawnMaskResponse = uint32_t(mask->maskResponse);
      state->optionalParticleDesc->spawnMaskThreshold = mask->maskThreshold;
    }
  }

  if (auto extInstancing = pnext::find<remixapi_InstanceInfoGpuInstancingEXT>(&info)) {
    if (extInstancing->instanceTransforms_count > 0 && extInstancing->instanceTransforms_values) {
      auto& gpuInstancingTransforms = state->gpuInstancingTransforms;
      gpuInstancingTransforms.reserve(extInstancing->instanceTransforms_count);
      for (uint32_t i = 0; i < extInstancing->instanceTransforms_count; ++i) {
        gpuInstancingTransforms.push_back(convert::tomat4(extInstancing->instanceTransforms_values[i]));
      }
    }
  }

  state->mesh = info.mesh;
  state->cameraType = cameraType;
  state->categories = convert::toRtCategories(info.categoryFlags);
  state->doubleSided = convert::tobool(info.doubleSided);

  return state;
}

namespace {
  dxvk::GpuResidentScene* tryGpuResidentScene(dxvk::D3D9DeviceEx* remixDevice) {
    return remixDevice->GetDXVKDevice()->getCommon()->getSceneManager().tryGpuResidentScene();
  }

  // Clients older than 0.5.2 pass a shorter struct without isVertexColorBakedLighting,
  // so only the fields before it are copied, and the value comes from rtx.vertexColorIsBakedLighting, as in toRtDrawState.
  std::optional<remixapi_InstanceInfoBlendEXT> copyInstanceBlend(const remixapi_InstanceInfo& info) {
    const auto* source = pnext::find<remixapi_InstanceInfoBlendEXT>(&info);
    if (source == nullptr) {
      return std::nullopt;
    }
    remixapi_InstanceInfoBlendEXT blend {};
    if (s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 5, 2)) {
      blend = *source;
    } else {
      std::memcpy(&blend, source, offsetof(remixapi_InstanceInfoBlendEXT, isVertexColorBakedLighting));
      blend.isVertexColorBakedLighting = dxvk::RtxOptions::vertexColorIsBakedLighting();
    }
    blend.pNext = nullptr;
    return blend;
  }

  remixapi_ErrorCode createGpuResidentMaterial(
    dxvk::D3D9DeviceEx* remixDevice,
    dxvk::GpuResidentScene& scene,
    const remixapi_MaterialInfo& info,
    remixapi_MaterialHandle* out_handle) {
    const dxvk::MaterialId id = dxvk::gpuResidentSceneAllocMaterialId(scene);
    if (!id) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = &scene,
                         id,
                         cMaterialData = convert::toRtMaterialWithoutTexturePreload(info),
                         cPreloadSrc = convert::makePreloadSource(info)](dxvk::DxvkContext* ctx) {
      dxvk::gpuResidentSceneSetMaterial(
        *pScene,
        ctx->getCommonObjects()->getSceneManager(),
        id,
        convert::toRtMaterialFinalized(*ctx, cMaterialData, cPreloadSrc));
    });
    *out_handle = dxvk::packGenerationArrayId<remixapi_MaterialHandle>(id);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode destroyGpuResidentMaterial(
    dxvk::D3D9DeviceEx* remixDevice,
    dxvk::GpuResidentScene& scene,
    remixapi_MaterialHandle handle) {
    const dxvk::MaterialId id = dxvk::unpackGenerationArrayId<dxvk::MaterialId>(handle);
    if (!dxvk::gpuResidentSceneFreeMaterialId(scene, id)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = &scene, id](dxvk::DxvkContext* ctx) {
      bool cameraMediumDestroyed = false;
      dxvk::gpuResidentSceneReleaseMaterial(*pScene, id, cameraMediumDestroyed);
      if (cameraMediumDestroyed) {
        ctx->getCommonObjects()->getSceneManager().getCamera().invalidateViewHistory(ctx->getDevice()->getCurrentFrameId());
      }
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateMaterial(
    const remixapi_MaterialInfo* info,
    remixapi_MaterialHandle* out_handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!out_handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_MATERIAL_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice)) {
      return createGpuResidentMaterial(remixDevice, *scene, *info, out_handle);
    }
    static_assert(sizeof(remixapi_MaterialHandle) == sizeof(info->hash));
    auto handle = reinterpret_cast<remixapi_MaterialHandle>(info->hash);
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    // async load
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([cHandle = handle,
                         cMaterialData = convert::toRtMaterialWithoutTexturePreload(*info),
                         cPreloadSrc = convert::makePreloadSource(*info)](dxvk::DxvkContext* ctx) {
      auto& assets = ctx->getCommonObjects()->getSceneManager().getAssetReplacer();
      assets->makeMaterialWithTexturePreload(
        *ctx,
        cHandle,
        convert::toRtMaterialFinalized(*ctx, cMaterialData, cPreloadSrc));
    });

    *out_handle = handle;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_DestroyMaterial(
    remixapi_MaterialHandle handle) {
    if (auto remixDevice = tryAsDxvk()) {
      if (dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice)) {
        return destroyGpuResidentMaterial(remixDevice, *scene, handle);
      }
      std::lock_guard lock { s_mutex };
      remixDevice->EmitCs([cHandle = handle](dxvk::DxvkContext* ctx) {
        auto& assets = ctx->getCommonObjects()->getSceneManager().getAssetReplacer();
        assets->destroyExternalMaterial(cHandle);
      });
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }
    return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
  }

  // Checks a caller's mesh description before any of it is copied or dereferenced.
  // Both mesh builders wrap the vertex buffer in a DxvkBufferSlice unconditionally (a
  // surface without vertices dereferences a null buffer), and skinning is packed by
  // indexing blendIndices/blendWeights at vertex * bonesPerVertex, so the counts must
  // cover every vertex. Remix skins at most 4 bones per vertex (see rtx_types.cpp).
  bool isValidMeshInfo(const remixapi_MeshInfo& info) {
    if (info.surfaces_count > 0 && !info.surfaces_values) {
      return false;
    }
    for (uint32_t i = 0; i < info.surfaces_count; i++) {
      const auto& s = info.surfaces_values[i];
      if (s.vertices_count == 0 || !s.vertices_values || (s.indices_count > 0 && !s.indices_values)) {
        return false;
      }
      if (s.skinning_hasvalue) {
        const auto& skin = s.skinning_value;
        const uint64_t tuples = uint64_t(skin.bonesPerVertex) * s.vertices_count;
        if (skin.bonesPerVertex == 0 || skin.bonesPerVertex > 4 ||
            skin.blendWeights_count < tuples || !skin.blendWeights_values ||
            skin.blendIndices_count < tuples || !skin.blendIndices_values) {
          return false;
        }
      }
    }
    return true;
  }

  // remixapi_MeshInfoSurfaceTriangles gained 'flags' and 'reserved' in 0.1000.4 (upstream 0.7.0). A client built against
  // an older header passes an array of the old, shorter surfaces: read them at their own size, with no flags.
  constexpr size_t kSurfaceTrianglesSizeBefore1000_4 = offsetof(remixapi_MeshInfoSurfaceTriangles, flags);
  static_assert(kSurfaceTrianglesSizeBefore1000_4 == 88, "the 0.1000.3 surface layout");

  remixapi_MeshInfo withClientSurfaces(const remixapi_MeshInfo& info, std::vector<remixapi_MeshInfoSurfaceTriangles>& storage) {
    if (s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 1000, 4) || info.surfaces_values == nullptr || info.surfaces_count == 0) {
      return info;
    }
    storage.assign(info.surfaces_count, remixapi_MeshInfoSurfaceTriangles {});
    const auto* bytes = reinterpret_cast<const uint8_t*>(info.surfaces_values);
    for (uint32_t i = 0; i < info.surfaces_count; i++) {
      memcpy(&storage[i], bytes + size_t(i) * kSurfaceTrianglesSizeBefore1000_4, kSurfaceTrianglesSizeBefore1000_4);
    }
    remixapi_MeshInfo copy = info;
    copy.surfaces_values = storage.data();
    return copy;
  }

  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_UNDEFINED) == VK_FORMAT_UNDEFINED);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_R8_UNORM) == VK_FORMAT_R8_UNORM);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_RG8_UNORM) == VK_FORMAT_R8G8_UNORM);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_RGBA8_UNORM) == VK_FORMAT_R8G8B8A8_UNORM);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_RGBA8_SRGB) == VK_FORMAT_R8G8B8A8_SRGB);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_BGRA8_UNORM) == VK_FORMAT_B8G8R8A8_UNORM);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_BGRA8_SRGB) == VK_FORMAT_B8G8R8A8_SRGB);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_RGBA16_SFLOAT) == VK_FORMAT_R16G16B16A16_SFLOAT);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_R32_SFLOAT) == VK_FORMAT_R32_SFLOAT);
  static_assert(static_cast<VkFormat>(REMIXAPI_IMAGE_FORMAT_RGBA32_SFLOAT) == VK_FORMAT_R32G32B32A32_SFLOAT);

  static VkSamplerReductionMode getMipReductionMode(remixapi_TexturePurpose purpose) {
    // Parallax occlusion mapping uses height maxima to take safe steps over several texels.
    return purpose == REMIXAPI_TEXTURE_PURPOSE_HEIGHTMAP
      ? VK_SAMPLER_REDUCTION_MODE_MAX
      : VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateTextureFromMemory(
    const remixapi_TextureFromMemoryInfo* info,
    remixapi_TextureHandle* out_handle) {
    if (!out_handle || !info || !info->pixelData) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    const size_t pixelDataSize = remixapi_texture::pixelDataSize(*info);
    if (pixelDataSize == 0) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    // DirectX and OpenGL normal maps are converted to octahedral RG8.
    const bool convertNormals = info->purpose == REMIXAPI_TEXTURE_PURPOSE_NORMAL_DX || info->purpose == REMIXAPI_TEXTURE_PURPOSE_NORMAL_OGL;
    const VkFormat vkFormat = convertNormals ? VK_FORMAT_R8G8_UNORM : static_cast<VkFormat>(info->format);
    const uint32_t bpp = remixapi_texture::bytesPerPixel(info->format);
    const bool generateMipmaps = (info->flags & REMIXAPI_TEXTURE_FROM_MEMORY_BIT_NO_MIPMAPS) == 0;

    dxvk::DxvkImageCreateInfo imageInfo = {};
    {
      imageInfo.type = VK_IMAGE_TYPE_2D;
      imageInfo.format = vkFormat;
      imageInfo.flags = 0;
      imageInfo.sampleCount = VK_SAMPLE_COUNT_1_BIT;
      imageInfo.extent = { info->width, info->height, 1 };
      imageInfo.numLayers = 1;
      imageInfo.mipLevels = generateMipmaps ? dxvk::util::computeMipLevelCount(imageInfo.extent) : 1;
      imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
      // The sky dome samples even single-level textures in a fragment shader.
      imageInfo.stages = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                       | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
      imageInfo.access = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
      imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
      imageInfo.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

      // generateMipmaps renders into each mip while sampling the previous level.
      if (generateMipmaps) {
        imageInfo.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        imageInfo.stages |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        imageInfo.access |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      }
    }

    static_assert(sizeof(remixapi_TextureHandle) == sizeof(info->hash));
    auto handle = reinterpret_cast<remixapi_TextureHandle>(static_cast<uintptr_t>(info->hash));

    // The copy runs outside s_mutex, so a large texture does not block other API calls.
    std::vector<uint8_t> pixelDataCopy(pixelDataSize);
    remixapi_texture::copyPackedPixels(*info, 0, pixelDataSize, pixelDataCopy.data());

    std::lock_guard lock { s_mutex };
    // The device is read under s_mutex, so a concurrent shutdown cannot release it before EmitCs.
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    // A failed image creation on the render thread ends the process, so the caller gets the failure here.
    VkImageFormatProperties imageProperties = {};
    const VkResult status = remixDevice->GetDXVKDevice()->adapter()->imageFormatProperties(
      imageInfo.format, imageInfo.type, imageInfo.tiling, imageInfo.usage, imageInfo.flags, imageProperties);
    if (status != VK_SUCCESS ||
        imageInfo.extent.width > imageProperties.maxExtent.width ||
        imageInfo.extent.height > imageProperties.maxExtent.height ||
        imageInfo.mipLevels > imageProperties.maxMipLevels) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    VkFormatFeatureFlags requiredFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT
                                          | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if (generateMipmaps) {
      requiredFeatures |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
      if (info->purpose == REMIXAPI_TEXTURE_PURPOSE_HEIGHTMAP) {
        if (!remixDevice->GetDXVKDevice()->features().vulkan12Features.samplerFilterMinmax) {
          return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
        }
        requiredFeatures |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT;
      }
    }
    const VkFormatProperties formatProperties = remixDevice->GetDXVKDevice()->adapter()->formatProperties(vkFormat);
    if ((formatProperties.optimalTilingFeatures & requiredFeatures) != requiredFeatures) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    remixDevice->EmitCs([cHandle = handle,
                         cPixelData = std::move(pixelDataCopy),
                         cWidth = info->width,
                         cHeight = info->height,
                         cBpp = bpp,
                         cImageInfo = imageInfo,
                         cConvertNormals = convertNormals,
                         cPurpose = info->purpose](dxvk::DxvkContext* ctx) {
      auto device = ctx->getDevice();

      std::vector<uint8_t> octData;
      if (cConvertNormals) {
        octData.resize(cWidth * cHeight * 2);
        for (uint32_t p = 0; p < cWidth * cHeight; p++) {
          float nx = (cPixelData[p * cBpp + 0] / 255.0f) * 2.0f - 1.0f;
          float ny = (cPixelData[p * cBpp + 1] / 255.0f) * 2.0f - 1.0f;
          float nz = (cPixelData[p * cBpp + 2] / 255.0f) * 2.0f - 1.0f;
          if (cPurpose == REMIXAPI_TEXTURE_PURPOSE_NORMAL_DX) { ny = -ny; }

          dxvk::Vector2 oct = dxvk::hemisphereDirectionToUnsignedOctahedral(dxvk::Vector3(nx, ny, nz));
          octData[p * 2 + 0] = dxvk::packUnorm<8, uint8_t>(oct.x);
          octData[p * 2 + 1] = dxvk::packUnorm<8, uint8_t>(oct.y);
        }
      }
      const uint8_t* pPixels = cConvertNormals ? octData.data() : cPixelData.data();
      const uint32_t bytesPerPixel = cConvertNormals ? 2 : cBpp;

      const char* debugName = cConvertNormals
        ? "Remix API octahedral normal"
        : "Remix API memory texture";
      auto image = device->createImage(cImageInfo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, dxvk::DxvkMemoryStats::Category::RTXMaterialTexture, debugName);

      // Material hashes include TextureRef::getImageHash(), so each image needs its own nonzero hash.
      // A replaced texture keeps its handle, so a unique key tells its images apart, like file textures.
      const XXH64_hash_t uniqueKey = dxvk::RtxTextureManager::getUniqueKey();
      image->setHash(XXH64(&uniqueKey, sizeof(uniqueKey), reinterpret_cast<uint64_t>(cHandle)));

      VkImageSubresourceLayers subresources = {};
      {
        subresources.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        subresources.mipLevel = 0;
        subresources.baseArrayLayer = 0;
        subresources.layerCount = 1;
      }

      ctx->updateImage(image, subresources, { 0, 0, 0 }, { cWidth, cHeight, 1},
                       pPixels,
                       cWidth * bytesPerPixel,
                       cWidth * cHeight * bytesPerPixel);

      dxvk::DxvkImageViewCreateInfo viewInfo = {};
      {
        viewInfo.type = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = cImageInfo.format;
        viewInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        viewInfo.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.minLevel = 0;
        viewInfo.numLevels = cImageInfo.mipLevels;
        viewInfo.minLayer = 0;
        viewInfo.numLayers = 1;
      }

      auto imageView = device->createImageView(image, viewInfo);

      // A future EXT struct on remixapi_TextureFromMemoryInfo could let callers supply precomputed mip levels.
      if (cImageInfo.mipLevels > 1) {
        ctx->generateMipmaps(imageView, VK_FILTER_LINEAR, getMipReductionMode(cPurpose));
      }

      auto& assets = ctx->getCommonObjects()->getSceneManager().getAssetReplacer();
      assets->registerExternalTexture(cHandle, dxvk::TextureRef(imageView), cPurpose);
    });

    *out_handle = handle;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_UpdateTextureFromMemory(const remixapi_TexturePatchInfo* pInfo) {
    if (!remixapi_texture::validateBatch(pInfo)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    struct PatchCopy {
      std::vector<uint8_t> pixels;
      uint32_t x, y, width, height;
      VkFormat format;
    };
    struct EntryCopy {
      std::vector<PatchCopy> patches;
      remixapi_TextureHandle handle;
    };

    // The caller may reuse both the descriptors and the pixels as soon as the call returns.
    std::vector<EntryCopy> entries;
    try {
      entries.resize(pInfo->entryCount);
      for (uint32_t i = 0; i < pInfo->entryCount; ++i) {
        const auto& src = pInfo->entries[i];
        auto& entry = entries[i];
        entry.handle = src.handle;
        entry.patches.reserve(src.patchCount);
        for (uint32_t j = 0; j < src.patchCount; ++j) {
          const auto& patch = src.patches[j];
          std::vector<uint8_t> pixels(remixapi_texture::pixelDataSize(patch));
          remixapi_texture::copyPackedPixels(patch, 0, pixels.size(), pixels.data());
          entry.patches.push_back({ std::move(pixels), patch.dstX, patch.dstY, patch.width, patch.height, static_cast<VkFormat>(patch.format) });
        }
      }
    } catch (const std::exception&) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    std::lock_guard lock { s_mutex };
    auto* pDevice = tryAsDxvk();
    if (!pDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    pDevice->EmitCs([cEntries = std::move(entries)](dxvk::DxvkContext* ctx) {
      auto& scene = ctx->getCommonObjects()->getSceneManager();
      auto& assets = scene.getAssetReplacer();
      for (size_t entryIndex = 0; entryIndex < cEntries.size(); ++entryIndex) {
        const auto& entry = cEntries[entryIndex];
        const auto warn = [&](const auto&... message) {
          dxvk::Logger::warn(dxvk::str::format("UpdateTextureFromMemory texture 0x", std::hex,
            reinterpret_cast<uintptr_t>(entry.handle), std::dec, " entry[", entryIndex, "] ", message...));
        };
        const auto purpose = assets->accessExternalTexturePurpose(entry.handle);
        if (!purpose) {
          warn("skipped because the handle is missing or refers to a file texture.");
          continue;
        }
        if (*purpose == REMIXAPI_TEXTURE_PURPOSE_NORMAL_DX || *purpose == REMIXAPI_TEXTURE_PURPOSE_NORMAL_OGL) {
          warn("skipped because the texture was converted from ", *purpose == REMIXAPI_TEXTURE_PURPOSE_NORMAL_DX ? "NORMAL_DX" : "NORMAL_OGL", ".");
          continue;
        }

        const auto texture = assets->accessExternalTexture(entry.handle);
        auto* pView = texture.getImageView();
        if (!pView) {
          warn("skipped because the texture has no image view.");
          continue;
        }
        const auto& image = pView->image();
        const auto& info = image->info();
        uint32_t left = info.extent.width, top = info.extent.height;
        uint32_t right = 0, bottom = 0;

        for (size_t patchIndex = 0; patchIndex < entry.patches.size(); ++patchIndex) {
          const auto& patch = entry.patches[patchIndex];
          // validateBatch has ruled out coordinate overflow.
          const uint32_t endX = patch.x + patch.width;
          const uint32_t endY = patch.y + patch.height;
          if (patch.format != info.format) {
            warn("patch[", patchIndex, "] skipped. Requested format ", patch.format, ", expected ", info.format, ".");
            continue;
          }
          if (endX > info.extent.width || endY > info.extent.height) {
            warn("patch[", patchIndex, "] skipped. Rectangle ", patch.width, "x", patch.height, " at (", patch.x, ", ", patch.y,
                 ") exceeds the ", info.extent.width, "x", info.extent.height, " image.");
            continue;
          }

          // The first write must wait for bindless shader reads of this texture.
          const VkPipelineStageFlags srcStages = right ? VK_PIPELINE_STAGE_TRANSFER_BIT : info.stages;
          ctx->updateImage(image, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                           { static_cast<int32_t>(patch.x), static_cast<int32_t>(patch.y), 0 },
                           { patch.width, patch.height, 1 }, patch.pixels.data(),
                           patch.pixels.size() / patch.height, patch.pixels.size(), srcStages);

          left = std::min(left, patch.x);
          top = std::min(top, patch.y);
          right = std::max(right, endX);
          bottom = std::max(bottom, endY);
        }

        if (!right) {
          continue;
        }
        if (image->getOpacityMicromapSource().markPatched()) {
          scene.invalidateOpacityMicromapBindings();
        }
        if (info.mipLevels > 1) {
          const VkRect2D dirty = { { static_cast<int32_t>(left), static_cast<int32_t>(top) }, { right - left, bottom - top } };
          ctx->generateMipmaps(pView, VK_FILTER_LINEAR, getMipReductionMode(*purpose), dirty);
        }
      }
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateTextureFromFile(
    remixapi_Path filePath,
    remixapi_TextureHandle* out_handle) {
    if (!out_handle || !filePath) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    std::string path;
    dxvk::Rc<dxvk::AssetData> assetData;
    // Exceptions must not cross the C API.
    // The path conversion throws for characters outside the code page.
    // The loader throws when the process runs out of file handles.
    try {
      path = convert::topath(filePath).string();
      assetData = dxvk::AssetDataManager::get().findAsset(path);
    } catch (const dxvk::DxvkError& e) {
      dxvk::Logger::warn("CreateTextureFromFile: " + e.message());
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    } catch (const std::exception& e) {
      dxvk::Logger::warn(std::string("CreateTextureFromFile: ") + e.what());
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    if (assetData == nullptr) {
      dxvk::Logger::warn("CreateTextureFromFile: Failed to find asset: " + path);
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    XXH64_hash_t assetHash = assetData->hash();
    static_assert(sizeof(remixapi_TextureHandle) == sizeof(assetHash));
    auto handle = reinterpret_cast<remixapi_TextureHandle>(static_cast<uintptr_t>(assetHash));
    if (!handle) {
      handle = reinterpret_cast<remixapi_TextureHandle>(static_cast<uintptr_t>(1ULL));
    }

    std::lock_guard lock { s_mutex };
    // The device is read under s_mutex, so a concurrent shutdown cannot release it before EmitCs.
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    // The render thread would reject the format later, so the caller gets the failure here.
    if (!dxvk::RtxTextureManager::isFormatSupported(*remixDevice->GetDXVKDevice()->adapter(), assetData->info().format)) {
      dxvk::Logger::warn("CreateTextureFromFile: Unsupported texture format: " + path);
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    remixDevice->EmitCs([cHandle = handle,
                         cAssetData = assetData](dxvk::DxvkContext* ctx) {
      auto& assets = ctx->getCommonObjects()->getSceneManager().getAssetReplacer();

      auto device = ctx->getDevice();
      auto& textureManager = device->getCommon()->getTextureManager();
      // The texture streams like a material texture.
      // A dome light still requests all mips, because it tracks the texture without sampler feedback.
      dxvk::Rc<dxvk::ManagedTexture> managedTexture = textureManager.preloadTextureAsset(cAssetData, dxvk::ColorSpace::AUTO, false);
      if (managedTexture == nullptr) {
        dxvk::Logger::warn("CreateTextureFromFile: Failed to create texture");
        // Counts the reference, so DestroyTexture stays balanced. The handle keeps its previous texture.
        assets->registerExternalTexture(cHandle, {});
        return;
      }

      dxvk::TextureRef texture(managedTexture);
      if (!texture.isValid()) {
        dxvk::Logger::warn("CreateTextureFromFile: Invalid texture data");
        assets->registerExternalTexture(cHandle, {});
        return;
      }

      assets->registerExternalTexture(cHandle, std::move(texture));
    });

    *out_handle = handle;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  // Returns true when the surface's counts and data pointers can form a triangle list.
  bool validateSurface(const remixapi_MeshInfoSurfaceTriangles& src) {
    constexpr uint64_t kMaxCount = std::numeric_limits<uint32_t>::max();
    if (src.vertices_count == 0 || src.vertices_values == nullptr || src.vertices_count >= kMaxCount) {
      return false;
    }
    if (src.indices_count >= kMaxCount) {
      return false;
    }
    if (src.indices_count > 0 && src.indices_values == nullptr) {
      return false;
    }
    if (src.indices_count == 0 && src.vertices_count % 3 != 0) {
      return false;
    }
    if (src.skinning_hasvalue) {
      const remixapi_MeshInfoSkinning& skinning = src.skinning_value;
      if (skinning.bonesPerVertex > REMIXAPI_INSTANCE_INFO_MAX_BONES_COUNT) {
        return false;
      }
      if (skinning.blendWeights_count > 0 && skinning.blendWeights_values == nullptr) {
        return false;
      }

      // Skinning reads one tuple of bonesPerVertex weights and indices for every vertex.
      if (skinning.bonesPerVertex > 0) {
        const uint64_t tupleCount = src.vertices_count * uint64_t(skinning.bonesPerVertex);
        if (skinning.blendWeights_count < tupleCount || skinning.blendWeights_values == nullptr) {
          return false;
        }
        if (skinning.blendIndices_count < tupleCount || skinning.blendIndices_values == nullptr) {
          return false;
        }
      }
    }
    return true;
  }

  // Allocates GPU buffers for a single surface and builds its RasterGeometry.
  dxvk::RasterGeometry allocateSurfaceGeometry(
    dxvk::D3D9DeviceEx* device,
    const remixapi_MeshInfoSurfaceTriangles& src) {
    ScopedCpuProfileZone();

    auto allocBuffer = [device](size_t bytes) -> dxvk::Rc<dxvk::DxvkBuffer> {
      if (bytes == 0) {
        return {};
      }
      auto bufferInfo = dxvk::DxvkBufferCreateInfo {};
      bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
      bufferInfo.stages = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
      bufferInfo.access = VK_ACCESS_TRANSFER_WRITE_BIT;
      bufferInfo.size = dxvk::align(bytes, dxvk::CACHE_LINE_SIZE);
      return device->GetDXVKDevice()->createBuffer(
        bufferInfo,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
        dxvk::DxvkMemoryStats::Category::RTXBuffer,
        "Remix API mesh buffer");
    };

    const size_t vertexDataSize = sizeInBytes(src.vertices_values, src.vertices_count);
    const size_t indexDataSize = sizeInBytes(src.indices_values, src.indices_count);

    dxvk::Rc<dxvk::DxvkBuffer> vertexBuffer = allocBuffer(vertexDataSize);
    dxvk::Rc<dxvk::DxvkBuffer> indexBuffer = allocBuffer(indexDataSize);
    dxvk::Rc<dxvk::DxvkBuffer> skinningBuffer = nullptr;

    auto vertexSlice = dxvk::DxvkBufferSlice { vertexBuffer };
    memcpy(vertexSlice.mapPtr(0), src.vertices_values, vertexDataSize);

    auto indexSlice = dxvk::DxvkBufferSlice {};
    if (indexDataSize > 0) {
      indexSlice = dxvk::DxvkBufferSlice { indexBuffer };
      memcpy(indexSlice.mapPtr(0), src.indices_values, indexDataSize);
    }

    auto blendWeightsSlice = dxvk::DxvkBufferSlice {};
    auto blendIndicesSlice = dxvk::DxvkBufferSlice {};
    if (src.skinning_hasvalue) {
      const size_t wordsPerTuple = dxvk::divCeil(src.skinning_value.bonesPerVertex, 4u);
      const size_t weightBytes = sizeInBytes(src.skinning_value.blendWeights_values, src.skinning_value.blendWeights_count);
      const size_t indexBytes = src.vertices_count * wordsPerTuple * sizeof(uint32_t);

      skinningBuffer = allocBuffer(weightBytes + indexBytes);

      // Pack four 8-bit bone indices per uint32
      std::vector<uint32_t> compressed(src.vertices_count * wordsPerTuple);
      for (size_t vert = 0; vert < src.vertices_count; vert++) {
        const uint32_t* indices = &src.skinning_value.blendIndices_values[vert * src.skinning_value.bonesPerVertex];
        for (int j = 0; j < src.skinning_value.bonesPerVertex; j += 4) {
          uint32_t packed = 0;
          for (int k = 0; k < 4 && j + k < src.skinning_value.bonesPerVertex; ++k) {
            packed |= indices[j + k] << (8 * k);
          }
          compressed[vert * wordsPerTuple + j / 4] = packed;
        }
      }

      blendWeightsSlice = dxvk::DxvkBufferSlice { skinningBuffer, 0, weightBytes };
      blendIndicesSlice = dxvk::DxvkBufferSlice { skinningBuffer, weightBytes, indexBytes };

      memcpy(blendWeightsSlice.mapPtr(0), src.skinning_value.blendWeights_values, weightBytes);
      memcpy(blendIndicesSlice.mapPtr(0), compressed.data(), indexBytes);
    }

    auto dst = dxvk::RasterGeometry {};
    dst.externalMaterial = src.material;
    dst.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    dst.cullMode = VK_CULL_MODE_NONE; // this will be overwritten by the instance info at draw time
    dst.frontFace = VK_FRONT_FACE_CLOCKWISE;
    dst.vertexCount = src.vertices_count;
    assert(src.vertices_count < std::numeric_limits<uint32_t>::max());
    dst.positionBuffer = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, position), sizeof(remixapi_HardcodedVertex), VK_FORMAT_R32G32B32_SFLOAT };
    dst.normalBuffer = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, normal), sizeof(remixapi_HardcodedVertex), VK_FORMAT_R32G32B32_SFLOAT };
    dst.texcoordBuffer = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, texcoord), sizeof(remixapi_HardcodedVertex), VK_FORMAT_R32G32_SFLOAT };
    dst.color0Buffer = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, color), sizeof(remixapi_HardcodedVertex), VK_FORMAT_B8G8R8A8_UNORM };
    if (src.flags & REMIXAPI_MESH_INFO_SURFACE_TRIANGLES_BIT_TEXCOORD_BOUNDS) {
      dst.texcoordBoundsBuffer = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, texcoordBounds), sizeof(remixapi_HardcodedVertex), VK_FORMAT_R16G16B16A16_SFLOAT };
    }
    if (src.skinning_hasvalue) {
      dst.numBonesPerVertex = src.skinning_value.bonesPerVertex;
      // Skinning advances by the stride per vertex, so it spans the whole tuple of each vertex.
      const uint32_t weightStride = src.skinning_value.bonesPerVertex * sizeof(float);
      const uint32_t indexStride = dxvk::divCeil(src.skinning_value.bonesPerVertex, 4u) * sizeof(uint32_t);
      dst.blendWeightBuffer = dxvk::RasterBuffer { blendWeightsSlice, 0, weightStride, VK_FORMAT_R32_SFLOAT };
      dst.blendIndicesBuffer = dxvk::RasterBuffer { blendIndicesSlice, 0, indexStride, VK_FORMAT_R8G8B8A8_USCALED };
    }

    dst.indexCount = src.indices_count;
    static_assert(sizeof(src.indices_values[0]) == 4);
    dst.indexBuffer = dxvk::RasterBuffer { indexSlice, 0, sizeof(uint32_t), VK_INDEX_TYPE_UINT32 };
    // look comments in UsdMod::Impl::processMesh, rtx_mod_usd.cpp
    dst.hashes[dxvk::HashComponents::Indices] = dst.hashes[dxvk::HashComponents::VertexPosition] = hack_getNextGeomHash();
    dst.hashes[dxvk::HashComponents::VertexTexcoord] = hack_getNextGeomHash();
    dst.hashes[dxvk::HashComponents::GeometryDescriptor] = hack_getNextGeomHash();
    dst.hashes[dxvk::HashComponents::VertexLayout] = hack_getNextGeomHash();
    dst.hashes.precombine();
    return dst;
  }

  // Unlike the hash-keyed path, the GPU-resident scene rejects meshes without surfaces.
  remixapi_ErrorCode createGpuResidentMesh(
    dxvk::D3D9DeviceEx* remixDevice,
    dxvk::GpuResidentScene& scene,
    const remixapi_MeshInfo& info,
    remixapi_MeshHandle* out_handle) {
    if (info.surfaces_count == 0 || info.surfaces_values == nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::vector<dxvk::RasterGeometry> surfaces;
    surfaces.reserve(info.surfaces_count);
    for (size_t i = 0; i < info.surfaces_count; i++) {
      surfaces.push_back(allocateSurfaceGeometry(remixDevice, info.surfaces_values[i]));
    }

    // The slot is reserved only after the buffer allocations, which can throw.
    const dxvk::BlasId id = dxvk::gpuResidentSceneAllocMeshId(scene);
    if (!id) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = &scene, id, cSurfaces = std::move(surfaces)](dxvk::DxvkContext* ctx) mutable {
      dxvk::gpuResidentSceneSetMesh(*pScene, ctx->getCommonObjects()->getSceneManager(), ctx, id, std::move(cSurfaces));
    });
    *out_handle = dxvk::packGenerationArrayId<remixapi_MeshHandle>(id);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode destroyGpuResidentMesh(
    dxvk::D3D9DeviceEx* remixDevice,
    dxvk::GpuResidentScene& scene,
    remixapi_MeshHandle handle) {
    const dxvk::BlasId id = dxvk::unpackGenerationArrayId<dxvk::BlasId>(handle);
    if (!dxvk::gpuResidentSceneFreeMeshId(scene, id)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = &scene, id](dxvk::DxvkContext*) {
      dxvk::gpuResidentSceneReleaseMesh(*pScene, id);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateMesh(
    const remixapi_MeshInfo* info,
    remixapi_MeshHandle* out_handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!out_handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_MESH_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::vector<remixapi_MeshInfoSurfaceTriangles> surfaceStorage;
    const remixapi_MeshInfo clientInfo = withClientSurfaces(*info, surfaceStorage);
    info = &clientInfo;
    if (!isValidMeshInfo(*info)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice)) {
      return createGpuResidentMesh(remixDevice, *scene, *info, out_handle);
    }
    static_assert(sizeof(remixapi_MeshHandle) == sizeof(info->hash));
    auto handle = reinterpret_cast<remixapi_MeshHandle>(info->hash);
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (info->surfaces_count > 0 && info->surfaces_values == nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    for (size_t i = 0; i < info->surfaces_count; i++) {
      if (!validateSurface(info->surfaces_values[i])) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
    }

    auto allocatedSurfaces = std::vector<dxvk::RasterGeometry> {};
    allocatedSurfaces.reserve(info->surfaces_count);
    for (size_t i = 0; i < info->surfaces_count; i++) {
      allocatedSurfaces.push_back(allocateSurfaceGeometry(remixDevice, info->surfaces_values[i]));
    }
    std::lock_guard lock { s_mutex };

    remixDevice->EmitCs([cHandle = handle, cSurfaces = std::move(allocatedSurfaces)](dxvk::DxvkContext* ctx) mutable {
      auto& assets = ctx->getCommonObjects()->getSceneManager().getAssetReplacer();
      assets->registerExternalMesh(cHandle, std::move(cSurfaces));
    });

    *out_handle = handle;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  // Shared builder used by both the synchronous remixapi_CreateMesh path and
  // the batched path (remixapi_CreateMeshBatched) when the render thread
  // materializes deferred pending mesh creates. Allocates host-visible DXVK
  // buffers, memcpys owned vertex/index/skinning data, and fills a vector of
  // dxvk::RasterGeometry ready for registerExternalMesh().
  std::vector<dxvk::RasterGeometry> buildExternalMeshSurfacesFromOwned(
      const std::vector<OwnedSurface>& surfaces) {
    auto allocatedSurfaces = std::vector<dxvk::RasterGeometry> {};
    allocatedSurfaces.reserve(surfaces.size());

    auto allocBuffer = [](dxvk::D3D9DeviceEx* device, size_t sizeInBytes) -> dxvk::Rc<dxvk::DxvkBuffer> {
      if (sizeInBytes == 0) {
        return {};
      }
      auto bufferInfo = dxvk::DxvkBufferCreateInfo {};
      bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
      bufferInfo.stages = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
      bufferInfo.access = VK_ACCESS_TRANSFER_WRITE_BIT;
      bufferInfo.size = dxvk::align(sizeInBytes, dxvk::CACHE_LINE_SIZE);
      return device->GetDXVKDevice()->createBuffer(
          bufferInfo,
          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
          dxvk::DxvkMemoryStats::Category::RTXBuffer,
          "Remix API mesh buffer");
    };

    for (const OwnedSurface& src : surfaces) {
      const size_t vertexDataSize = sizeInBytes(src.vertices.data(), src.vertices.size());
      const size_t indexDataSize = sizeInBytes(src.indices.data(), src.indices.size());

      dxvk::Rc<dxvk::DxvkBuffer> vertexBuffer = allocBuffer(s_dxvkDevice, vertexDataSize);
      dxvk::Rc<dxvk::DxvkBuffer> indexBuffer = allocBuffer(s_dxvkDevice, indexDataSize);
      dxvk::Rc<dxvk::DxvkBuffer> skinningBuffer = nullptr;

      auto vertexSlice = dxvk::DxvkBufferSlice { vertexBuffer };
      if (vertexDataSize > 0) {
        memcpy(vertexSlice.mapPtr(0), src.vertices.data(), vertexDataSize);
      }

      auto indexSlice = dxvk::DxvkBufferSlice {};
      if (indexDataSize > 0) {
        indexSlice = dxvk::DxvkBufferSlice { indexBuffer };
        memcpy(indexSlice.mapPtr(0), src.indices.data(), indexDataSize);
      }

      auto blendWeightsSlice = dxvk::DxvkBufferSlice {};
      auto blendIndicesSlice = dxvk::DxvkBufferSlice {};
      if (src.hasSkinning) {
        size_t wordsPerCompressedTuple = dxvk::divCeil(src.bonesPerVertex, 4u);
        size_t sizeInBytes_weights = sizeInBytes(src.blendWeights.data(), src.blendWeights.size());
        size_t sizeInBytes_indices = src.vertices.size() * wordsPerCompressedTuple * sizeof(uint32_t);

        skinningBuffer = allocBuffer(s_dxvkDevice, sizeInBytes_weights + sizeInBytes_indices);

        auto compressedBlendIndices = std::vector<uint32_t> {};
        compressedBlendIndices.resize(src.vertices.size() * wordsPerCompressedTuple);
        for (size_t vert = 0; vert < src.vertices.size(); vert++) {
          uint32_t* dstCompressed = &compressedBlendIndices[vert * wordsPerCompressedTuple];
          const uint32_t* blendIndicesStorage = &src.blendIndices[vert * src.bonesPerVertex];
          for (uint32_t j = 0; j < src.bonesPerVertex; j += 4) {
            uint32_t vertIndices = 0;
            for (uint32_t k = 0; k < 4 && j + k < src.bonesPerVertex; ++k) {
              vertIndices |= blendIndicesStorage[j + k] << 8 * k;
            }
            dstCompressed[j / 4] = vertIndices;
          }
        }
        assert(sizeInBytes_indices == compressedBlendIndices.size() * sizeof(compressedBlendIndices[0]));

        blendWeightsSlice = dxvk::DxvkBufferSlice { skinningBuffer, 0, sizeInBytes_weights };
        blendIndicesSlice = dxvk::DxvkBufferSlice { skinningBuffer, sizeInBytes_weights, sizeInBytes_indices };
        memcpy(blendWeightsSlice.mapPtr(0), src.blendWeights.data(), sizeInBytes_weights);
        memcpy(blendIndicesSlice.mapPtr(0), compressedBlendIndices.data(), sizeInBytes_indices);
      }

      auto dst = dxvk::RasterGeometry {};
      dst.externalMaterial = src.material;
      dst.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      dst.cullMode = VK_CULL_MODE_NONE; // this will be overwritten by the instance info at draw time
      dst.frontFace = VK_FRONT_FACE_CLOCKWISE;
      dst.vertexCount = static_cast<uint32_t>(src.vertices.size());
      assert(src.vertices.size() < std::numeric_limits<uint32_t>::max());
      dst.positionBuffer = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, position), sizeof(remixapi_HardcodedVertex), VK_FORMAT_R32G32B32_SFLOAT };
      dst.normalBuffer   = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, normal),   sizeof(remixapi_HardcodedVertex), VK_FORMAT_R32G32B32_SFLOAT };
      dst.texcoordBuffer = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, texcoord), sizeof(remixapi_HardcodedVertex), VK_FORMAT_R32G32_SFLOAT };
      dst.color0Buffer   = dxvk::RasterBuffer { vertexSlice, offsetof(remixapi_HardcodedVertex, color),    sizeof(remixapi_HardcodedVertex), VK_FORMAT_B8G8R8A8_UNORM };
      if (src.hasSkinning) {
        dst.numBonesPerVertex = src.bonesPerVertex;
        dst.blendWeightBuffer  = dxvk::RasterBuffer { blendWeightsSlice, 0, uint32_t(sizeof(float) * src.bonesPerVertex), VK_FORMAT_R32_SFLOAT };
        dst.blendIndicesBuffer = dxvk::RasterBuffer { blendIndicesSlice, 0, uint32_t(sizeof(uint32_t) * dxvk::divCeil(src.bonesPerVertex, 4u)), VK_FORMAT_R8G8B8A8_USCALED };
      }
      dst.indexCount = static_cast<uint32_t>(src.indices.size());
      dst.indexBuffer = dxvk::RasterBuffer { indexSlice, 0, sizeof(uint32_t), VK_INDEX_TYPE_UINT32 };
      // look comments in UsdMod::Impl::processMesh, rtx_mod_usd.cpp
      dst.hashes[dxvk::HashComponents::Indices] = dst.hashes[dxvk::HashComponents::VertexPosition] = hack_getNextGeomHash();
      dst.hashes[dxvk::HashComponents::VertexTexcoord] = hack_getNextGeomHash();
      dst.hashes[dxvk::HashComponents::GeometryDescriptor] = hack_getNextGeomHash();
      dst.hashes[dxvk::HashComponents::VertexLayout] = hack_getNextGeomHash();
      dst.hashes.precombine();

      allocatedSurfaces.push_back(std::move(dst));
    }
    return allocatedSurfaces;
  }

  // Drain s_pendingMeshCreates and register each pending mesh with the asset
  // replacer. Must be called on the render (CS) thread; accepts a DxvkContext.
  void applyPendingMeshCreatesOnCs(dxvk::DxvkContext* ctx, std::vector<PendingMeshCreate>& meshCreates) {
    if (meshCreates.empty()) {
      return;
    }
    auto& assets = ctx->getCommonObjects()->getSceneManager().getAssetReplacer();
    for (auto& mesh : meshCreates) {
      auto allocatedSurfaces = buildExternalMeshSurfacesFromOwned(mesh.surfaces);
      assets->registerExternalMesh(mesh.handle, std::move(allocatedSurfaces));
    }
  }

  // Flush pending mesh creates immediately on the calling thread via EmitCs.
  // Used from the DrawInstance path to make batched meshes available before
  // the first draw that references them.
  void flushPendingMeshes(dxvk::D3D9DeviceEx* remixDevice) {
    std::vector<PendingMeshCreate> meshCreates;
    {
      std::lock_guard lock { s_mutex };
      if (s_pendingMeshCreates.empty()) {
        return;
      }
      meshCreates.swap(s_pendingMeshCreates);
    }

    auto devLock = remixDevice->LockDevice();
    remixDevice->EmitCs([meshCreates = std::move(meshCreates)](dxvk::DxvkContext* ctx) mutable {
      applyPendingMeshCreatesOnCs(ctx, meshCreates);
    });
  }

  // Batched mesh creation. Unlike remixapi_CreateMesh, this does not allocate
  // DXVK buffers or emit a CS command right away; it instead deep-copies the
  // caller-owned vertex/index/skinning data into s_pendingMeshCreates and
  // lets a later flush (DrawInstance / Present / AutoInstancePersistentLights)
  // materialize the mesh on the render thread. This lets API consumers submit
  // meshes outside a frame boundary without taking the device lock per mesh.
  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateMeshBatched(
    const remixapi_MeshInfo* info,
    remixapi_MeshHandle* out_handle) {
    if (!out_handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_MESH_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::vector<remixapi_MeshInfoSurfaceTriangles> surfaceStorage;
    const remixapi_MeshInfo clientInfo = withClientSurfaces(*info, surfaceStorage);
    info = &clientInfo;
    if (!isValidMeshInfo(*info)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    static_assert(sizeof(remixapi_MeshHandle) == sizeof(info->hash));
    auto handle = reinterpret_cast<remixapi_MeshHandle>(info->hash);
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    PendingMeshCreate pending;
    pending.handle = handle;
    pending.hash = info->hash;
    pending.surfaces.reserve(info->surfaces_count);

    for (uint32_t i = 0; i < info->surfaces_count; i++) {
      const auto& src = info->surfaces_values[i];
      OwnedSurface dst;
      dst.material = src.material;

      dst.vertices.resize(src.vertices_count);
      if (src.vertices_count > 0) {
        memcpy(dst.vertices.data(), src.vertices_values, src.vertices_count * sizeof(remixapi_HardcodedVertex));
      }

      dst.indices.resize(src.indices_count);
      if (src.indices_count > 0) {
        memcpy(dst.indices.data(), src.indices_values, src.indices_count * sizeof(uint32_t));
      }

      dst.hasSkinning = src.skinning_hasvalue;
      if (src.skinning_hasvalue) {
        dst.bonesPerVertex = src.skinning_value.bonesPerVertex;
        dst.blendWeights.resize(src.skinning_value.blendWeights_count);
        if (src.skinning_value.blendWeights_count > 0) {
          memcpy(dst.blendWeights.data(), src.skinning_value.blendWeights_values, src.skinning_value.blendWeights_count * sizeof(float));
        }
        dst.blendIndices.resize(src.skinning_value.blendIndices_count);
        if (src.skinning_value.blendIndices_count > 0) {
          memcpy(dst.blendIndices.data(), src.skinning_value.blendIndices_values, src.skinning_value.blendIndices_count * sizeof(uint32_t));
        }
      } else {
        dst.bonesPerVertex = 0;
      }

      pending.surfaces.push_back(std::move(dst));
    }

    {
      std::lock_guard lock { s_mutex };
      s_pendingMeshCreates.push_back(std::move(pending));
    }

    *out_handle = handle;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_DestroyMesh(
    remixapi_MeshHandle handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice)) {
      return destroyGpuResidentMesh(remixDevice, *scene, handle);
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([cHandle = handle](dxvk::DxvkContext* ctx) {
      ctx->getCommonObjects()->getSceneManager()
        .destroyExternalMesh(dxvk::Rc<dxvk::DxvkContext>(ctx), cHandle);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SetupCamera(
    const remixapi_CameraInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!info || info->sType != REMIXAPI_STRUCT_TYPE_CAMERA_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::lock_guard lock { s_mutex };
    // ensure that near plane is not modified, to keep the projection matrix
    // exactly as the client provided, so depth buffers would have expected results,
    // for a client to be able to reproject to world space using the projection matrices
    if (dxvk::RtxOptions::enableNearPlaneOverride()) {
      assert(0);
      dxvk::RtxOptions::enableNearPlaneOverride.setImmediately(false);
    }
    auto devLock = remixDevice->LockDevice();
    remixDevice->EmitCs([cRtCamera = convert::toRtCamera(*info)](dxvk::DxvkContext* ctx) {
      static_cast<dxvk::RtxContext*>(ctx)->prepareScreenResolution();
      ctx->getCommonObjects()->getSceneManager().getCameraManager()
        .processExternalCamera(cRtCamera.type, cRtCamera.worldToView, cRtCamera.viewToProjection);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SetCameraMediumMaterial(
    const remixapi_CameraMediumInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!info || info->sType != REMIXAPI_STRUCT_TYPE_CAMERA_MEDIUM_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    const remixapi_MaterialHandle handle = info->medium;

    if (dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice)) {
      std::lock_guard lock { s_mutex };
      remixDevice->EmitCs([pScene = scene, id = dxvk::unpackGenerationArrayId<dxvk::MaterialId>(handle)](dxvk::DxvkContext* ctx) {
        if (dxvk::gpuResidentSceneSetCameraMediumMaterial(*pScene, id)) {
          ctx->getCommonObjects()->getSceneManager().getCamera().invalidateViewHistory(ctx->getDevice()->getCurrentFrameId());
        }
      });
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }

    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([handle](dxvk::DxvkContext* ctx) {
      auto& sceneManager = ctx->getCommonObjects()->getSceneManager();
      if (handle == nullptr) {
        sceneManager.clearExternalStartInMediumMaterial();
        return;
      }

      const dxvk::MaterialData* material = sceneManager.getAssetReplacer()->accessExternalMaterial(handle);
      if (material == nullptr) {
        dxvk::Logger::warn("SetCameraMediumMaterial: material handle not found");
        return;
      }
      if (material->getType() != dxvk::MaterialDataType::Translucent) {
        dxvk::Logger::warn("SetCameraMediumMaterial: material must be translucent");
        return;
      }

      sceneManager.setExternalStartInMediumMaterial(*material);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SetWaterSim(
    const remixapi_WaterSimInfo* info) {
    if (!info || info->sType != REMIXAPI_STRUCT_TYPE_WATER_SIM_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (tryGpuResidentScene(remixDevice)) {
      using namespace dxvk;
      ONCE(Logger::warn("[RTX] GPU-resident scene does not run the water simulation."));
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([cInfo = *info](dxvk::DxvkContext* ctx) {
      ctx->getCommonObjects()->metaWaterSim().setState(cInfo);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_AddWaterDisturbance(
    const remixapi_WaterDisturbanceInfo* info) {
    if (!info || info->sType != REMIXAPI_STRUCT_TYPE_WATER_DISTURBANCE_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    // A NaN or infinity in the height field would never decay.
    if (!std::isfinite(info->position.x) || !std::isfinite(info->position.y) || !std::isfinite(info->position.z) ||
        !std::isfinite(info->radius) || !std::isfinite(info->strength)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (tryGpuResidentScene(remixDevice)) {
      using namespace dxvk;
      ONCE(Logger::warn("[RTX] GPU-resident scene does not run the water simulation."));
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([cInfo = *info](dxvk::DxvkContext* ctx) {
      ctx->getCommonObjects()->metaWaterSim().addDisturbance(cInfo);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_DrawInstance(
    const remixapi_InstanceInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    ScopedCpuProfileZone();

    if (auto distribution = pnext::find<remixapi_InstanceInfoParticleSpawnDistributionEXT>(info)) {
      if (distribution->spawnDistribution != REMIXAPI_PARTICLE_SPAWN_DISTRIBUTION_BY_TRIANGLE
          && distribution->spawnDistribution != REMIXAPI_PARTICLE_SPAWN_DISTRIBUTION_BY_SURFACE_AREA) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
    }
    if (auto screenSize = pnext::find<remixapi_InstanceInfoParticleScreenSizeEXT>(info)) {
      if (!std::isfinite(screenSize->minScreenSize) || screenSize->minScreenSize < 0.f
          || !std::isfinite(screenSize->maxScreenSize) || screenSize->maxScreenSize < 0.f
          || (screenSize->maxScreenSize > 0.f && screenSize->maxScreenSize < screenSize->minScreenSize)
          || !std::isfinite(screenSize->screenSizeCoverage)
          || screenSize->screenSizeCoverage < 0.f || screenSize->screenSizeCoverage > 1.f) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
    }

    if (auto mask = pnext::find<remixapi_InstanceInfoParticleSpawnMaskEXT>(info)) {
      if (uint32_t(mask->maskSource) > REMIXAPI_PARTICLE_SPAWN_MASK_SOURCE_ALPHA_TIMES_LUMINANCE
          || uint32_t(mask->maskResponse) > REMIXAPI_PARTICLE_SPAWN_MASK_RESPONSE_CUTOUT
          || !std::isfinite(mask->maskThreshold) || mask->maskThreshold < 0.f || mask->maskThreshold > 1.f) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
    }

    // beginScene on first draw per frame (callback state lives in fork file)
    dxvk::fork_hooks::notifyBeginScene();

    // Ensure any meshes queued via remixapi_CreateMeshBatched are registered
    // with the asset replacer before this draw references them. Takes s_mutex
    // itself, so it must run before the lock_guard below.
    flushPendingMeshes(remixDevice);

    // Hoist conversion outside of mutex
    auto drawState = convert::toRtDrawState(*info);

    // On the GPU-resident scene, a drawn instance is a frame-local instance.
    if (dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice)) {
      std::optional<remixapi_InstanceInfoBlendEXT> blend = copyInstanceBlend(*info);
      std::lock_guard lock { s_mutex };
      remixDevice->EmitCs<false>([pScene = scene, cState = std::move(drawState), blend](dxvk::DxvkContext*) mutable {
        dxvk::gpuResidentSceneAddFrameLocalInstance(*pScene, std::move(*cState), blend ? &*blend : nullptr);
      });
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }

    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs<false>([cRtDrawState = std::move(drawState)](dxvk::DxvkContext* dxvkCtx) mutable {
      auto* ctx = static_cast<dxvk::RtxContext*>(dxvkCtx);
      ctx->commitExternalGeometryToRT(std::move(cRtDrawState));
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  // Called under s_mutex when a light is created. Present applies destroys before
  // creates and skips creates whose handle was destroyed in the same frame, so a
  // destroy followed by a re-create of the same hash would lose the new light.
  // The later call wins: the pending destroy is dropped. (Create, then destroy,
  // still ends destroyed.)
  void cancelPendingLightDestroy(remixapi_LightHandle handle) {
    s_pendingLightDestroys.erase(
      std::remove(s_pendingLightDestroys.begin(), s_pendingLightDestroys.end(), handle),
      s_pendingLightDestroys.end());
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_UpdateMaterial(
    remixapi_MaterialHandle handle,
    const remixapi_MaterialInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_MATERIAL_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice);
    if (!scene) {
      using namespace dxvk;
      ONCE(Logger::warn("[RTX] UpdateMaterial requires rtx.gpuResidentScene."));
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    const dxvk::MaterialId id = dxvk::unpackGenerationArrayId<dxvk::MaterialId>(handle);
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = scene,
                         id,
                         cMaterialData = convert::toRtMaterialWithoutTexturePreload(*info),
                         cPreloadSrc = convert::makePreloadSource(*info)](dxvk::DxvkContext* ctx) {
      bool cameraMediumUpdated = false;
      dxvk::gpuResidentSceneUpdateMaterial(
        *pScene,
        id,
        convert::toRtMaterialFinalized(*ctx, cMaterialData, cPreloadSrc),
        cameraMediumUpdated);
      if (cameraMediumUpdated) {
        ctx->getCommonObjects()->getSceneManager().getCamera().invalidateViewHistory(ctx->getDevice()->getCurrentFrameId());
      }
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SceneInstanceAdd(
    const remixapi_InstanceInfo* info,
    remixapi_SceneInstanceHandle* out_handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!info || !out_handle || info->sType != REMIXAPI_STRUCT_TYPE_INSTANCE_INFO || !info->mesh) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice);
    if (!scene) {
      using namespace dxvk;
      ONCE(Logger::warn("[RTX] SceneInstanceAdd requires rtx.gpuResidentScene."));
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    auto state = convert::toRtDrawState(*info);
    std::optional<remixapi_InstanceInfoBlendEXT> blend = copyInstanceBlend(*info);
    const dxvk::SurfaceId id = dxvk::gpuResidentSceneAllocInstanceId(*scene);
    if (!id) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = scene, id, cState = std::move(state), blend](dxvk::DxvkContext*) mutable {
      dxvk::gpuResidentSceneSetInstance(*pScene, id, std::move(*cState), blend ? &*blend : nullptr);
    });
    *out_handle = dxvk::packGenerationArrayId<remixapi_SceneInstanceHandle>(id);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SceneInstanceUpdate(
    remixapi_SceneInstanceHandle handle,
    const remixapi_InstanceInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_INSTANCE_INFO || !info->mesh) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice);
    if (!scene) {
      using namespace dxvk;
      ONCE(Logger::warn("[RTX] SceneInstanceUpdate requires rtx.gpuResidentScene."));
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    auto state = convert::toRtDrawState(*info);
    std::optional<remixapi_InstanceInfoBlendEXT> blend = copyInstanceBlend(*info);
    const dxvk::SurfaceId id = dxvk::unpackGenerationArrayId<dxvk::SurfaceId>(handle);
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = scene, id, cState = std::move(state), blend](dxvk::DxvkContext*) mutable {
      dxvk::gpuResidentSceneUpdateInstance(*pScene, id, std::move(*cState), blend ? &*blend : nullptr);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SceneInstanceRemove(
    remixapi_SceneInstanceHandle handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::GpuResidentScene* scene = tryGpuResidentScene(remixDevice);
    if (!scene) {
      using namespace dxvk;
      ONCE(Logger::warn("[RTX] SceneInstanceRemove requires rtx.gpuResidentScene."));
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    const dxvk::SurfaceId id = dxvk::unpackGenerationArrayId<dxvk::SurfaceId>(handle);
    if (!dxvk::gpuResidentSceneFreeInstanceId(*scene, id)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([pScene = scene, id](dxvk::DxvkContext*) {
      dxvk::gpuResidentSceneReleaseInstance(*pScene, id);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateLight(
    const remixapi_LightInfo* info,
    remixapi_LightHandle* out_handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!out_handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_LIGHT_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    static_assert(sizeof(remixapi_LightHandle) == sizeof(info->hash));
    auto handle = reinterpret_cast<remixapi_LightHandle>(info->hash);
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    const auto* dome = pnext::find<remixapi_LightInfoDomeEXT>(info);
    if (dome != nullptr && !convert::isValidDomeBlend(*dome)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    // async load
    std::lock_guard lock { s_mutex };
    cancelPendingLightDestroy(handle);
    if (dome != nullptr) {
      // Special case for dome lights
      auto devLock = remixDevice->LockDevice();
      remixDevice->EmitCs([cHandle = handle,
                          cRadiance = convert::tovec3(info->radiance),
                          cTransform = convert::tomat4(dome->transform),
                          cTexturePath = convert::topath(dome->colorTexture),
                          cOpacity = convert::todomeopacity(*dome),
                          cBlendType = convert::todomeblendtype(*dome)]
                          (dxvk::DxvkContext* ctx) {
        auto preloadTexture = [&ctx](const std::filesystem::path& path)->dxvk::TextureRef {
          if (path.empty()) {
            return {};
          }
          // "0x<hex>" names a texture handle or a CreateTexture upload, as in materials.
          dxvk::TextureRef hashRef;
          if (dxvk::fork_hooks::textureHashPathLookup(*ctx, path, hashRef)) {
            return hashRef;
          }
          auto assetData = dxvk::AssetDataManager::get().findAsset(path.string().c_str());
          if (assetData == nullptr) {
            return {};
          }
          auto uploadedTexture = ctx->getCommonObjects()->getTextureManager()
            .preloadTextureAsset(assetData, dxvk::ColorSpace::AUTO, true);
          return dxvk::TextureRef { uploadedTexture };
        };

        dxvk::DomeLight domeLight;
        domeLight.radiance = cRadiance;
        domeLight.worldToLight = inverse(cTransform);
        domeLight.texture = preloadTexture(cTexturePath);
        domeLight.opacity = cOpacity;
        domeLight.blendType = cBlendType;

        // Ensures a texture stays in VidMem. A dome light is tracked without sampler feedback, so it requests all mips.
        uint32_t unused;
        ctx->getCommonObjects()->getSceneManager().trackTexture(domeLight.texture, unused, true, false);

        auto& lightMgr = ctx->getCommonObjects()->getSceneManager().getLightManager();
        lightMgr.addExternalDomeLight(cHandle, domeLight);
      });
    } else {
      // Regular analytical light handling
      auto rtLight = convert::toRtLight(*info);

      // Note: If the toRtLight conversion process returns an empty optional, the specified LightInfo did
      // not contain the proper arguments to create a light with.
      if (!rtLight.has_value()) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }

      // Set the isDynamic flag from the LightInfo
      rtLight->isDynamic = info->isDynamic;

      // Set the ignoreViewModel flag from the LightInfo
      rtLight->ignoreViewModel = info->ignoreViewModel;

      auto devLock = remixDevice->LockDevice();
      remixDevice->EmitCs([cHandle = handle, cRtLight = *rtLight](dxvk::DxvkContext* ctx) {
        auto& lightMgr = ctx->getCommonObjects()->getSceneManager().getLightManager();
        lightMgr.addExternalLight(cHandle, cRtLight);
      });
    }

    *out_handle = handle;
    // Auto-register for persistent instancing on device
    {
      auto devLock = remixDevice->LockDevice();
      remixDevice->EmitCs([cHandle = handle](dxvk::DxvkContext* ctx) {
        auto& lightMgr = ctx->getCommonObjects()->getSceneManager().getLightManager();
        lightMgr.registerPersistentExternalLight(cHandle);
      });
    }
    s_externalLightApiUsed.store(true, std::memory_order_relaxed);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateLightBatched(
    const remixapi_LightInfo* info,
    remixapi_LightHandle* out_handle) {
    // Validate inputs
    if (!out_handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_LIGHT_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    static_assert(sizeof(remixapi_LightHandle) == sizeof(info->hash));
    auto handle = reinterpret_cast<remixapi_LightHandle>(info->hash);
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    // Queue the light creation for batched processing at Present time
    std::lock_guard lock { s_mutex };
    cancelPendingLightDestroy(handle);

    PendingLightCreate pending;
    pending.handle = handle;

    if (auto src = pnext::find<remixapi_LightInfoDomeEXT>(info)) {
      // Dome light
      if (!convert::isValidDomeBlend(*src)) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
      pending.isDome = true;
      pending.radiance = convert::tovec3(info->radiance);
      pending.transform = convert::tomat4(src->transform);
      pending.texturePath = convert::topath(src->colorTexture);
      pending.opacity = convert::todomeopacity(*src);
      pending.blendType = convert::todomeblendtype(*src);
    } else {
      // Analytical light
      pending.isDome = false;
      auto rtLight = convert::toRtLight(*info);

      if (!rtLight.has_value()) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }

      // Set the isDynamic flag from the LightInfo
      rtLight->isDynamic = info->isDynamic;

      // Set the ignoreViewModel flag from the LightInfo
      rtLight->ignoreViewModel = info->ignoreViewModel;

      pending.rtLight = std::move(rtLight);
    }

    s_pendingLightCreates.push_back(std::move(pending));
    *out_handle = handle;

    s_externalLightApiUsed.store(true, std::memory_order_relaxed);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_DestroyLight(
    remixapi_LightHandle handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    {
      std::lock_guard lock { s_mutex };
      s_pendingLightDestroys.push_back(handle);
    }
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }


  remixapi_ErrorCode REMIXAPI_CALL remixapi_DrawLightInstance(
    remixapi_LightHandle lightHandle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!lightHandle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    // beginScene on first API submission per frame (lights-only frames)
    dxvk::fork_hooks::notifyBeginScene();

    // async load
    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([lightHandle](dxvk::DxvkContext* dxvkCtx) {
      auto* ctx = static_cast<dxvk::RtxContext*>(dxvkCtx);
      ctx->commitExternalLightToRT(lightHandle);
    });

    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SceneLightAdd(
    const remixapi_LightInfo* info,
    remixapi_SceneLightHandle* out_handle) {
    // A dome light also draws into the sky each frame it is committed, so it stays with CreateLight and DrawLightInstance.
    if (!info || !out_handle || info->sType != REMIXAPI_STRUCT_TYPE_LIGHT_INFO ||
        pnext::find<remixapi_LightInfoDomeEXT>(info) != nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    const auto rtLight = convert::toRtLight(*info);
    if (!rtLight.has_value()) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    std::lock_guard lock { s_mutex };
    // The device is read under s_mutex, so a concurrent registration cannot pair a handle with the previous device.
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    const uint64_t id = s_nextRetainedLightId++;
    s_retainedLightIds.insert(id);
    remixDevice->EmitCs([id, cRtLight = *rtLight](dxvk::DxvkContext* ctx) {
      auto& lightMgr = ctx->getCommonObjects()->getSceneManager().getLightManager();
      s_retainedLights[id] = lightMgr.createExternallyTrackedLight(cRtLight);
    });
    *out_handle = reinterpret_cast<remixapi_SceneLightHandle>(static_cast<uintptr_t>(id));
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SceneLightUpdate(
    remixapi_SceneLightHandle handle,
    const remixapi_LightInfo* info) {
    if (!handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_LIGHT_INFO ||
        pnext::find<remixapi_LightInfoDomeEXT>(info) != nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    const auto rtLight = convert::toRtLight(*info);
    if (!rtLight.has_value()) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    const uint64_t id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(handle));
    std::lock_guard lock { s_mutex };
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (s_retainedLightIds.count(id) == 0) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    remixDevice->EmitCs([id, cRtLight = *rtLight](dxvk::DxvkContext* ctx) {
      const auto found = s_retainedLights.find(id);
      if (found == s_retainedLights.end()) {
        return;
      }
      ctx->getCommonObjects()->getSceneManager().getLightManager().updateExternallyTrackedLight(found->second, cRtLight);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SceneLightRemove(
    remixapi_SceneLightHandle handle) {
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    const uint64_t id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(handle));
    std::lock_guard lock { s_mutex };
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (s_retainedLightIds.erase(id) == 0) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    remixDevice->EmitCs([id](dxvk::DxvkContext*) {
      const auto found = s_retainedLights.find(id);
      if (found == s_retainedLights.end()) {
        return;
      }
      // The light manager drops it in its next garbage collection.
      found->second->markForGarbageCollection();
      s_retainedLights.erase(found);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SetConfigVariable(
    const char* key,
    const char* value) {
    if (!key || key[0] == '\0' || !value) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    // NV-DXVK start: an empty value changes nothing and succeeds, as it always did on the fork's line (GMod: the RTX
    // package's Lua sets its session lists to "" when they are empty, often). Upstream refuses an empty string option.
    if (value[0] == '\0') {
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }
    // NV-DXVK end

    switch (dxvk::RtxOptionManager::setValueFromString(std::string{ key }, std::string{ value })) {
    case dxvk::DynamicOptionResult::Success:
      return REMIXAPI_ERROR_CODE_SUCCESS;
    case dxvk::DynamicOptionResult::InvalidArgument:
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    default:
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_GetConfigVariableResolved(
    remixapi_ConfigVariableResolvedInfo* inout_info) {
    if (!inout_info || inout_info->sType != REMIXAPI_STRUCT_TYPE_CONFIG_VARIABLE_RESOLVED_INFO ||
        !inout_info->key || inout_info->key[0] == '\0') {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (!dxvk::RtxOptionImpl::isInitialized()) {
      return REMIXAPI_ERROR_CODE_NOT_INITIALIZED;
    }

    std::string value;
    switch (dxvk::RtxOptionManager::getResolvedValueAsString(inout_info->key, value)) {
    case dxvk::DynamicOptionResult::Success:
      break;
    case dxvk::DynamicOptionResult::InvalidArgument:
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    default:
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    return dxvk::copyTextToBuffer(value, inout_info->value, &inout_info->valueSize);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_AcquireConfigLayer(
    const char* path,
    float priority,
    float blendThreshold,
    remixapi_ConfigLayerHandle* out_handle) {
    if (!path || path[0] == '\0' || !out_handle ||
        !std::isfinite(priority) || !std::isfinite(blendThreshold)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    *out_handle = nullptr;
    const std::string configPath{ path };
    const float clampedThreshold = std::clamp(blendThreshold, 0.0f, 1.0f);
    const dxvk::RtxOptionLayerKey layerKey = {
      dxvk::clampDynamicLayerPriority(priority), configPath
    };

    if (priority < static_cast<float>(dxvk::kMinDynamicRtxOptionLayerPriority) ||
        priority > static_cast<float>(dxvk::kMaxDynamicRtxOptionLayerPriority)) {
      dxvk::Logger::warn(dxvk::str::format(
        "remixapi_AcquireConfigLayer: priority ", priority, " for '", configPath,
        "' is outside the valid dynamic layer range and will be clamped."));
    }

    dxvk::RtxOptionLayer* acquiredLayer = nullptr;
    uint64_t id = 0;

    // The acquire waits for the CS thread, which owns the layer registry, because it returns a handle and the file status.
    // EmitCs and SynchronizeCsThread both use the device's current CS chunk, so they run together under s_mutex.
    // A cached layer is returned without reading its file again.
    {
      std::lock_guard lock{ s_mutex };
      // The device is read under s_mutex, so a concurrent shutdown cannot release it before EmitCs.
      dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
      if (!remixDevice) {
        return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
      }
      remixDevice->EmitCs([
        &acquiredLayer,
        configPath,
        layerKey,
        clampedThreshold](dxvk::DxvkContext*) {
        acquiredLayer = dxvk::RtxOptionManager::acquireLayer(
          configPath, layerKey, 0.0f, clampedThreshold,
          false, nullptr, false,
          dxvk::ConfigFileLoadFailureBehavior::Fail);
      });
      remixDevice->SynchronizeCsThread();

      // Repeated acquires of a layer share its id, and each one adds an API reference.
      if (acquiredLayer != nullptr) {
        const auto [found, inserted] = s_configLayerIds.try_emplace(acquiredLayer, s_nextConfigLayerId);
        if (inserted) {
          s_configLayers.emplace(s_nextConfigLayerId++, ApiConfigLayer { acquiredLayer, 0 });
        }
        id = found->second;
        s_configLayers.at(id).refCount++;
      }
    }

    if (acquiredLayer == nullptr) {
      dxvk::Logger::warn(dxvk::str::format(
        "remixapi_AcquireConfigLayer: '", configPath,
        "': file not found or unreadable."));
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    *out_handle = reinterpret_cast<remixapi_ConfigLayerHandle>(static_cast<uintptr_t>(id));
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SetConfigLayerBlending(
    remixapi_ConfigLayerHandle handle,
    float strength,
    float blendThreshold) {
    if (!handle || !std::isfinite(strength) || !std::isfinite(blendThreshold)) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    const uint64_t id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(handle));
    const float clampedStrength = std::clamp(strength, 0.0f, 1.0f);
    const float clampedThreshold = std::clamp(blendThreshold, 0.0f, 1.0f);

    std::lock_guard lock{ s_mutex };
    // The device is read under s_mutex, so a concurrent shutdown cannot release it before EmitCs.
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    const auto found = s_configLayers.find(id);
    if (found == s_configLayers.end()) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::RtxOptionLayer* layer = found->second.layer;
    remixDevice->EmitCs([layer, clampedStrength, clampedThreshold](dxvk::DxvkContext*) {
      layer->requestEnabled(true);
      layer->requestBlendStrength(clampedStrength);
      layer->requestBlendThreshold(clampedThreshold);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_ReleaseConfigLayer(
    remixapi_ConfigLayerHandle handle) {
    if (!handle) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    const uint64_t id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(handle));
    std::lock_guard lock{ s_mutex };
    // The device is read under s_mutex, so a concurrent shutdown cannot release it before EmitCs.
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    const auto found = s_configLayers.find(id);
    if (found == s_configLayers.end()) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    const dxvk::RtxOptionLayer* layer = found->second.layer;
    // The id is dropped before the layer can be freed, so a later layer at the same address gets a new id.
    if (--found->second.refCount == 0) {
      s_configLayerIds.erase(layer);
      s_configLayers.erase(found);
    }
    remixDevice->EmitCs([layer](dxvk::DxvkContext*) {
      dxvk::RtxOptionManager::releaseLayer(layer);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_RequestVramCompaction() {
    return dxvk::fork_hooks::requestVramCompaction(tryAsDxvk());
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_RequestTextureVramFree() {
    return dxvk::fork_hooks::requestTextureVramFree(tryAsDxvk());
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_GetVramStats(
      remixapi_VramStats* out_stats) {
    // usedAppTextureBytes/usedAppBufferBytes were appended to the struct without a
    // size field or version bump. Writing them for a module built before that would
    // overrun the caller's (usually stack) struct by 16 bytes. Every 0.1000.1 header
    // (the 1.6.1 merge) has them; a 0.1000.0 module may not, so it gets the old layout.
    if (s_apiVersion >= REMIXAPI_VERSION_MAKE(0, 1000, 1)) {
      return dxvk::fork_hooks::getVramStats(tryAsDxvk(), out_stats);
    }
    if (!out_stats) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    remixapi_VramStats stats {};
    const remixapi_ErrorCode result = dxvk::fork_hooks::getVramStats(tryAsDxvk(), &stats);
    if (result == REMIXAPI_ERROR_CODE_SUCCESS) {
      memcpy(out_stats, &stats, offsetof(remixapi_VramStats, usedAppTextureBytes));
    }
    return result;
  }

  // Fork-owned helper body lives in rtx_fork_api_entry.cpp as
  // fork_hooks::mutateTextureHashOption (add flag replaces the local
  // TextureHashMutation enum). Both call sites hold s_mutex across the call
  // per the lock-ordering rule documented alongside s_mutex.

  remixapi_ErrorCode REMIXAPI_CALL remixapi_AddTextureHash(
    const char* textureCategory,
    const char* textureHash) {
    std::lock_guard lock { s_mutex };
    return dxvk::fork_hooks::mutateTextureHashOption(textureCategory, textureHash, /*add*/ true);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_RemoveTextureHash(
    const char* textureCategory,
    const char* textureHash) {
    std::lock_guard lock { s_mutex };
    return dxvk::fork_hooks::mutateTextureHashOption(textureCategory, textureHash, /*add*/ false);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_GetTextureHash(
    IDirect3DTexture9* texture,
    uint64_t* out_hash) {
    return dxvk::fork_hooks::dxvkGetTextureHash(texture, out_hash);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_CreateTexture(
    const remixapi_TextureInfo* info,
    remixapi_TextureHandle* out_handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    std::lock_guard lock { s_mutex };
    // Allocation failures throw; an exception must not unwind into the C caller.
    try {
      return dxvk::fork_hooks::createTexture(remixDevice, info, out_handle);
    } catch (const dxvk::DxvkError& e) {
      dxvk::Logger::err(dxvk::str::format("[RemixAPI] CreateTexture failed: ", e.message()));
    } catch (const std::bad_alloc&) {
      dxvk::Logger::err("[RemixAPI] CreateTexture failed: out of memory");
    }
    return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_DestroyTexture(
    remixapi_TextureHandle handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    std::lock_guard lock { s_mutex };
    return dxvk::fork_hooks::destroyTexture(remixDevice, handle);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_pick_RequestObjectPicking(
    const remixapi_Rect2D* pixelRegion,
    PFN_remixapi_pick_RequestObjectPickingUserCallback callback,
    void* callbackUserData) {
    if (!pixelRegion || !callback) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    std::lock_guard lock { s_mutex };

    dxvk::ObjectPicking& picking = remixDevice->GetDXVKDevice()->getCommon()
      ->metaDebugView().ObjectPicking;

    picking.request(
      dxvk::Vector2i{ pixelRegion->left, pixelRegion->top },
      dxvk::Vector2i{ pixelRegion->right, pixelRegion->bottom },
      // invoke user's callback on result
      [callback, callbackUserData](std::vector<dxvk::ObjectPickingValue>&& objectPickingValues, std::optional<XXH64_hash_t>) {
        callback(objectPickingValues.data(), uint32_t(objectPickingValues.size()), callbackUserData);
      }
    );
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_pick_HighlightObjects(
    const uint32_t* objectPickingValues_values,
    uint32_t objectPickingValues_count,
    uint8_t colorR,
    uint8_t colorG,
    uint8_t colorB) {
    if (!objectPickingValues_values) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    std::lock_guard lock { s_mutex };

    if (objectPickingValues_count > 0) {
      dxvk::g_customHighlightColor = { colorR, colorG, colorB };

      const auto frameId = remixDevice->GetDXVKDevice()->getCurrentFrameId();
      const auto values = std::vector< dxvk::ObjectPickingValue > {
        objectPickingValues_values,
        objectPickingValues_values + objectPickingValues_count,
      };
      remixDevice->GetDXVKDevice()->getCommon()->metaDebugView().Highlighting
        .requestHighlighting(
          &values,
          dxvk::HighlightColor::FromVariable,
          frameId);   // thread-safe
    }
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  bool g_combineGuiInFinalColor = true;

  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_CreateD3D9(
    const remixapi_StartupInfo& info,
    IDirect3D9Ex** out_pD3D9) {
    IDirect3D9Ex* d3d9ex = nullptr;

    auto hr = dxvk::CreateD3D9(true, &d3d9ex, info.forceNoVkSwapchain, false, true);
    if (FAILED(hr) || !d3d9ex) {
      if (isHResultAliasedWithRemixErrorCode(hr)) {
        return static_cast<remixapi_ErrorCode>(hr);
      }
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    g_combineGuiInFinalColor = info.combineGuiInFinalColor;
    dxvk::g_allowSrgbConversionForOutput = !info.disableSrgbConversionForOutput;
    dxvk::g_allowMappingLegacyHashToObjectPickingValue = !info.editorModeEnabled;
    dxvk::g_remixApiEditorModeEnabled = info.editorModeEnabled;

    // slightly different initial settings for HdRemix
    if (info.editorModeEnabled) {
      dxvk::LightManager::fallbackLightMode.setDeferred(dxvk::LightManager::FallbackLightMode::Never);
      dxvk::DxvkPostFx::desaturateOthersOnHighlight.setDeferred(false);
      dxvk::RtxOptions::showUICursor.setDeferred(false);
    }

    *out_pD3D9 = d3d9ex;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  // HdRemix has editorModeEnabled=true
  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_CreateD3D9_legacy(
    remixapi_Bool editorModeEnabled,
    IDirect3D9Ex** out_pD3D9) {
    auto i = remixapi_StartupInfo {};
    {
      i.sType = REMIXAPI_STRUCT_TYPE_STARTUP_INFO;
      i.disableSrgbConversionForOutput = editorModeEnabled;
      i.forceNoVkSwapchain = editorModeEnabled;
      i.editorModeEnabled = editorModeEnabled;
      i.combineGuiInFinalColor = !editorModeEnabled;
      static_assert(sizeof(remixapi_StartupInfo) == 40, "If changing, also set defaults here");
    }
    return remixapi_dxvk_CreateD3D9(i, out_pD3D9);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_RegisterD3D9Device(
    IDirect3DDevice9Ex* d3d9Device) {
    if (!d3d9Device) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    auto dxvkDevice = dynamic_cast<dxvk::D3D9DeviceEx*>(d3d9Device);
    if (!dxvkDevice) {
      return REMIXAPI_ERROR_CODE_REGISTERING_NON_REMIX_D3D9_DEVICE;
    }
    IDirect3D9* dxvkD3d9 = nullptr;
    HRESULT hr = dxvkDevice->GetDirect3D(&dxvkD3d9);
    if (FAILED(hr) || !dxvkD3d9) {
      assert(0);
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    auto dxvkD3d9Ex = dynamic_cast<IDirect3D9Ex*>(dxvkD3d9);
    if (!dxvkD3d9Ex) {
      assert(0);
      return REMIXAPI_ERROR_CODE_NOT_INITIALIZED;
    }
    std::lock_guard lock { s_mutex };
    // if D3D9 already exists, check that user-provided D3D9 corresponds to our s_dxvkD3D9
    if (s_dxvkD3D9) {
      assert(s_dxvkD3D9 == dxvkD3d9Ex);
    }
    // Retained lights live in the previous device's light manager, so their handles must not reach this one.
    // A new device can reuse the address of a destroyed one, so the handles are dropped on every registration.
    s_retainedLightIds.clear();
    s_dxvkD3D9 = dxvkD3d9Ex;
    s_dxvkDevice = dxvkDevice;
    dxvk::g_dxvkDeviceNative = dxvkDevice->GetDXVKDevice().ptr();
    // The map is only touched on the command stream thread, so it is cleared there, after any work queued before.
    dxvkDevice->EmitCs([](dxvk::DxvkContext*) {
      s_retainedLights.clear();
    });
    applyStoredWeatherGameValues(dxvkDevice);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_GetExternalSwapchain(
    uint64_t* out_vkImage,
    uint64_t* out_vkSemaphoreRenderingDone,
    uint64_t* out_vkSemaphoreResumeSemaphore) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!out_vkImage || !out_vkSemaphoreRenderingDone || !out_vkSemaphoreResumeSemaphore) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (auto pres = remixDevice->GetExternalPresenter()) {
      *out_vkImage = reinterpret_cast<uint64_t>(pres->GetVkImage(0));
      *out_vkSemaphoreRenderingDone = reinterpret_cast<uint64_t>(pres->GetFrameCompleteVkSemaphore());
      *out_vkSemaphoreResumeSemaphore = reinterpret_cast<uint64_t>(pres->GetFrameResumeVkSemaphore());
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }
    return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_GetSharedD3D11TextureHandle(
    void** out_sharedHandle,
    uint32_t* out_width,
    uint32_t* out_height) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    return dxvk::fork_hooks::getSharedD3D11TextureHandle(remixDevice, out_sharedHandle, out_width, out_height);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_GetVkImage(
    IDirect3DSurface9* source,
    uint64_t* out_vkImage) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!source || !out_vkImage) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    dxvk::D3D9Surface* surface = static_cast<dxvk::D3D9Surface*>(source);
    dxvk::D3D9CommonTexture* texInfo = surface ? surface->GetCommonTexture() : nullptr;
    auto deviceLock = remixDevice->LockDevice();
    if (texInfo && texInfo->PrepareInteropImage()) {
      *out_vkImage = reinterpret_cast<uint64_t>(texInfo->GetImage()->handle());
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }
    return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
  }

  remixapi_ErrorCode copyRenderingOutput(
    IDirect3DSurface9* destination,
    remixapi_dxvk_CopyRenderingOutputType type,
    bool copyOnPresent) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!destination) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    dxvk::D3D9Surface* destSurface = static_cast<dxvk::D3D9Surface*>(destination);
    dxvk::D3D9CommonTexture* destTexInfo = destSurface ? destSurface->GetCommonTexture() : nullptr;
    if (!destTexInfo) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    if (type == REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_OBJECT_PICKING) {
      // suppress resource clean up
      if (!dxvk::g_forceKeepObjectPickingImage) {
        dxvk::g_forceKeepObjectPickingImage = true;
        return REMIXAPI_ERROR_CODE_SUCCESS;
      }
    }

#pragma warning(push)
#pragma warning(error : 4061) // all switch cases must be handled explicitly

    switch (type) {
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_FINAL_COLOR:
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_DEPTH:
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_NORMALS:
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_OBJECT_PICKING:
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_WORLD_POSITION_RAW:
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_TEXCOORDS_RAW:
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_NORMAL_F32:
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_COVERAGE:
      break;
    case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_GUI:
      if (!dxvk::ImGUI::enableExternalPresenter()) {
        return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
      }
      break;
    default:
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    std::lock_guard lock { s_mutex };

    auto deviceLock = remixDevice->LockDevice();
    if (!destTexInfo->PrepareGameTarget(dxvk::GameTargetUse::RenderingOutput)) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }
    dxvk::Rc<dxvk::DxvkImage> destImage = destTexInfo->GetImage();
    dxvk::Rc<dxvk::DxvkImageView> destImageView = destTexInfo->GetSampleView(false);
    if (destImage == nullptr || destImageView == nullptr) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    // Pass in the backbuffer incase we need it
    dxvk::Com<IDirect3DSurface9> pSurface;
    remixDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &pSurface);
    dxvk::D3D9Surface* backBufferSurface = static_cast<dxvk::D3D9Surface*>(pSurface.ptr());
    dxvk::Rc<dxvk::DxvkImage> backbuffer0 = backBufferSurface->GetCommonTexture()->GetImage();

    auto copyTask = [cDest = std::move(destImage),
                         cDestView = std::move(destImageView),
                         cBackbuffer = std::move(backbuffer0),
                         type = type] (dxvk::DxvkContext* ctx) {
      dxvk::Resources& resourceManager = ctx->getCommonObjects()->getResources();
      const dxvk::Resources::RaytracingOutput& rtOutput = resourceManager.getRaytracingOutput();

      dxvk::Rc<dxvk::DxvkImage> srcImage = nullptr;
      switch (type) {
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_FINAL_COLOR:
        srcImage = cBackbuffer;
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_DEPTH:
        srcImage = rtOutput.m_downscaled.primaryDepth.image;
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_NORMALS:
        // The compacted GBuffer stores normals in compacted order, so it also writes a dense copy for this.
        if (rtOutput.m_raytraceArgs.sparseRenderingArgs.mode != SparseRenderingMode::Off) {
          srcImage = rtOutput.m_downscaled.primaryWorldShadingNormalDense.image;
        } else {
          srcImage = rtOutput.m_downscaled.primaryWorldShadingNormal.image;
        }
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_OBJECT_PICKING:
        srcImage = rtOutput.m_downscaled.primaryObjectPicking.image;
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_GUI: {
        dxvk::DxvkRenderTargets renderTargets;
        renderTargets.color[0].view = cDestView;
        renderTargets.color[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ctx->bindRenderTargets(renderTargets);
        ctx->getCommonObjects()->getImgui().render(ctx, { cDestView->imageInfo().extent.width, cDestView->imageInfo().extent.height });

        break;
      }
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_WORLD_POSITION_RAW:
        srcImage = rtOutput.m_primaryWorldPositionRaw.image;
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_TEXCOORDS_RAW:
        srcImage = rtOutput.m_primaryTexcoordsRaw.image;
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_NORMAL_F32:
        srcImage = rtOutput.m_primaryNormalF32.image;
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_COVERAGE:
        srcImage = rtOutput.m_primaryCoverage.image;
        break;
      default:
        assert(!"unexpected remixapi_dxvk_CopyRenderingOutputType value");
        return;
      }

      if (srcImage.ptr()) {
        dxvk::RtxContext::blitImageHelper(ctx, srcImage, cDest, VkFilter::VK_FILTER_NEAREST);
      }
    };

    auto* presenter = remixDevice->GetExternalPresenter();
    if (copyOnPresent && presenter) {
      presenter->queuePresentTask(std::move(copyTask));
    } else {
      remixDevice->EmitCs(std::move(copyTask));
    }

#pragma warning(pop)

    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_CopyRenderingOutput(
    IDirect3DSurface9* destination,
    remixapi_dxvk_CopyRenderingOutputType type) {
    return copyRenderingOutput(destination, type, false);
  }


  remixapi_ErrorCode REMIXAPI_CALL remixapi_dxvk_SetDefaultOutput(
    remixapi_dxvk_CopyRenderingOutputType type, const remixapi_Float4D* color) {
    if (!color) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }

    std::lock_guard lock { s_mutex };
    remixDevice->EmitCs([type, cColor = *color](dxvk::DxvkContext* ctx) {
      dxvk::RtxGlobals& globals = ctx->getCommonObjects()->getSceneManager().getGlobals();
      switch (type) {
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_FINAL_COLOR:
        globals.clearColorFinalColor = vec3(cColor.x, cColor.y, cColor.z);
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_DEPTH:
        globals.clearColorDepth = cColor.x;
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_NORMALS:
        globals.clearColorNormal = vec3(cColor.x, cColor.y, cColor.z);
        break;
      case REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_OBJECT_PICKING:
        // converting binary value of color.x into uint to avoid losing precision.
        globals.clearColorPicking = reinterpret_cast<const uint&>(cColor.x);
        break;
      default:
        break;
      }
    });
    
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_Startup(const remixapi_StartupInfo* info) {
    if (!info || info->sType != REMIXAPI_STRUCT_TYPE_STARTUP_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    assert(!!(s_dxvkD3D9) == !!(s_dxvkDevice));
    if (s_dxvkD3D9 || s_dxvkDevice) {
      return REMIXAPI_ERROR_CODE_ALREADY_EXISTS;
    }

    IDirect3D9Ex* d3d9 = nullptr;
    {
      remixapi_ErrorCode status = remixapi_dxvk_CreateD3D9(*info, &d3d9);
      if (status != REMIXAPI_ERROR_CODE_SUCCESS) {
        return status;
      }
    }

    HWND hwnd = nullptr;
    uint32_t width = 0, height = 0;

    if (info->hwnd) {
      hwnd = info->hwnd;
      auto hwndRect = RECT {};
      GetClientRect(info->hwnd, &hwndRect);
      width = static_cast<uint32_t>(std::max(0l, hwndRect.right - hwndRect.left));
      height = static_cast<uint32_t>(std::max(0l, hwndRect.bottom - hwndRect.top));
    }

    IDirect3DDevice9Ex* d3d9Device = nullptr;
    {
      auto presInfo = D3DPRESENT_PARAMETERS {};
      {
        presInfo.BackBufferWidth = width;
        presInfo.BackBufferHeight = height;
        presInfo.BackBufferFormat = D3DFMT_UNKNOWN;
        presInfo.BackBufferCount = 0;
        presInfo.MultiSampleType = D3DMULTISAMPLE_NONE;
        presInfo.MultiSampleQuality = 0;
        presInfo.SwapEffect = D3DSWAPEFFECT_DISCARD;
        presInfo.hDeviceWindow = hwnd;
        presInfo.Windowed = true;
        presInfo.EnableAutoDepthStencil = false;
        presInfo.AutoDepthStencilFormat = D3DFMT_UNKNOWN;
        presInfo.Flags = 0;
        presInfo.FullScreen_RefreshRateInHz = 0;
        presInfo.PresentationInterval = 0;
      }

      HRESULT hr = d3d9->CreateDeviceEx(
        D3DADAPTER_DEFAULT,
        D3DDEVTYPE_HAL,
        hwnd,
        D3DCREATE_HARDWARE_VERTEXPROCESSING,
        &presInfo,
        nullptr,
        &d3d9Device);
      if (FAILED(hr) || !d3d9Device) {
        d3d9->Release();
        if (isHResultAliasedWithRemixErrorCode(hr)) {
          // return special aliased HRESULT
          return static_cast<remixapi_ErrorCode>(hr);
        }
        return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
      }
    }
    {
      remixapi_ErrorCode status = remixapi_dxvk_RegisterD3D9Device(d3d9Device);
      if (status != REMIXAPI_ERROR_CODE_SUCCESS) {
        d3d9->Release();
        return status;
      }
      assert(s_dxvkD3D9 && s_dxvkDevice);
    }
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_Shutdown(void) {
    // Clear fork-owned callback state (lives in rtx_fork_api_entry.cpp)
    dxvk::fork_hooks::shutdownCallbacks();
    // The device is destroyed outside the lock, because its destruction can run object picking callbacks,
    // which may call back into this API.
    dxvk::D3D9DeviceEx* remixDevice;
    {
      std::lock_guard lock { s_mutex };
      s_persistentInstances.clear();
      s_pendingPersistentInstanceUpserts.clear();
      s_pendingPersistentInstanceDestroys.clear();
      remixDevice = s_dxvkDevice;
      s_dxvkDevice = nullptr;
      s_retainedLightIds.clear();
    }
    if (remixDevice) {
      if (dxvk::D3D9SwapchainExternal* presenter = remixDevice->GetExternalPresenter()) {
        presenter->clearPresentTasks();
      }
      dxvk::g_dxvkDeviceNative = nullptr;
      while (true) {
        ULONG left = remixDevice->Release();
        if (left == 0) {
          break;
        }
      }

      // The command stream thread has stopped, and the light manager and its lights went with the device.
      s_retainedLights.clear();
    }
    if (s_dxvkD3D9) {
      while (true) {
        ULONG left = s_dxvkD3D9->Release();
        if (left == 0) {
          break;
        }
      }
      s_dxvkD3D9 = nullptr;
    }

    // Make sure Sentry doesn't keep the process alive when it should be shutting down.
    dxvk::sentry::shutdown();

    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_Present(const remixapi_PresentInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    // Apply pending creates, updates and auto-instance persistent lights once per frame
    std::vector<PendingLightCreate> creates;
    std::vector<PendingLightUpdate> updates;
    std::vector<PendingDomeUpdate> domeUpdates;
    std::vector<remixapi_LightHandle> destroys;
    std::vector<PendingMeshCreate> meshCreates;
    {
      std::lock_guard lock { s_mutex };
      creates.swap(s_pendingLightCreates);
      updates.swap(s_pendingLightUpdates);
      domeUpdates.swap(s_pendingDomeUpdates);
      destroys.swap(s_pendingLightDestroys);
      meshCreates.swap(s_pendingMeshCreates);
    }
    // Build tombstone set for this frame to avoid re-adding deleted lights
    std::unordered_set<remixapi_LightHandle> tombstones;
    tombstones.insert(destroys.begin(), destroys.end());

    auto devLock = remixDevice->LockDevice();
    remixDevice->EmitCs([creates = std::move(creates), updates = std::move(updates), domeUpdates = std::move(domeUpdates), destroys = std::move(destroys), tombstones = std::move(tombstones), meshCreates = std::move(meshCreates)](dxvk::DxvkContext* ctx) mutable {
      auto& lightMgr = ctx->getCommonObjects()->getSceneManager().getLightManager();
      // Apply destroys first
      for (auto h : destroys) {
        if (h) {
          lightMgr.unregisterPersistentExternalLight(h);
          lightMgr.removeExternalLight(h);
        }
      }
      // Apply creates (skip if in tombstone set - deleted in same frame)
      for (auto& create : creates) {
        if (tombstones.find(create.handle) != tombstones.end()) {
          continue; // Skip if deleted in same frame
        }

        if (create.isDome) {
          // Build dome light on the render thread
          auto preloadTexture = [ctx](const std::filesystem::path& path) {
            if (path.empty()) {
              return dxvk::TextureRef{};
            }
            auto assetData = dxvk::AssetDataManager::get().findAsset(path.string().c_str());
            if (assetData == nullptr) {
              return dxvk::TextureRef{};
            }
            auto uploadedTexture = ctx->getCommonObjects()->getTextureManager()
              .preloadTextureAsset(assetData, dxvk::ColorSpace::AUTO, true);
            return dxvk::TextureRef{ uploadedTexture };
          };

          dxvk::DomeLight domeLight;
          domeLight.radiance = create.radiance;
          domeLight.worldToLight = inverse(create.transform);
          domeLight.texture = preloadTexture(create.texturePath);
          domeLight.opacity = create.opacity;
          domeLight.blendType = create.blendType;

          uint32_t unused;
          ctx->getCommonObjects()->getSceneManager().trackTexture(domeLight.texture, unused, true, false);

          lightMgr.addExternalDomeLight(create.handle, domeLight);
        } else if (create.rtLight.has_value()) {
          // Analytical light
          lightMgr.addExternalLight(create.handle, *create.rtLight);
        }
        // Register all created lights as persistent
        lightMgr.registerPersistentExternalLight(create.handle);
        lightMgr.addExternalLightInstance(create.handle);
      }
      // Apply updates (skip if in tombstone set)
      for (auto& upd : updates) {
        if (upd.rtLight.has_value() && tombstones.find(upd.handle) == tombstones.end()) {
          lightMgr.registerPersistentExternalLight(upd.handle);
          lightMgr.addExternalLight(upd.handle, *upd.rtLight);
          lightMgr.addExternalLightInstance(upd.handle);
        }
      }
      for (auto& du : domeUpdates) {
        if (tombstones.find(du.handle) != tombstones.end()) {
          continue;
        }
        // Build dome light on the render thread to safely access managers
        auto preloadTexture = [ctx](const std::filesystem::path& path) {
          if (path.empty()) {
            return dxvk::TextureRef{};
          }
          auto assetData = dxvk::AssetDataManager::get().findAsset(path.string().c_str());
          if (assetData == nullptr) {
            return dxvk::TextureRef{};
          }
          auto uploadedTexture = ctx->getCommonObjects()->getTextureManager()
            .preloadTextureAsset(assetData, dxvk::ColorSpace::AUTO, true);
          return dxvk::TextureRef{ uploadedTexture };
        };

        dxvk::DomeLight domeLight;
        domeLight.radiance = du.radiance;
        domeLight.worldToLight = inverse(du.transform);
        domeLight.texture = preloadTexture(du.texturePath);
        domeLight.opacity = du.opacity;
        domeLight.blendType = du.blendType;

        uint32_t unused;
        ctx->getCommonObjects()->getSceneManager().trackTexture(domeLight.texture, unused, true, false);

        lightMgr.registerPersistentExternalLight(du.handle);
        lightMgr.addExternalDomeLight(du.handle, domeLight);
        lightMgr.addExternalLightInstance(du.handle);
      }

      // Apply any mesh creates not already flushed by remixapi_DrawInstance
      applyPendingMeshCreatesOnCs(ctx, meshCreates);

      lightMgr.queueAutoInstancePersistent();
    });

    // Forward any pending screen overlay to the render thread for this frame.
    dxvk::fork_hooks::presentScreenOverlayFlush(remixDevice);

    // endScene callback before native present (fork-owned state)
    dxvk::fork_hooks::presentEndSceneDispatch();

    HRESULT hr = remixDevice->Present(NULL, NULL, info ? info->hwndOverride : NULL, NULL);
    if (FAILED(hr)) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    // present callback + s_inFrame reset after successful native present
    dxvk::fork_hooks::presentCallbackDispatch();

    UINT windowWidth = 0, windowHeight = 0;
    {
      HWND hwnd = info && info->hwndOverride ? info->hwndOverride : remixDevice->GetWindow();
      if (hwnd) {
        RECT hwndRect = {};
        GetClientRect(hwnd, &hwndRect);
        windowWidth = static_cast<UINT>(std::max(0l, hwndRect.right - hwndRect.left));
        windowHeight = static_cast<UINT>(std::max(0l, hwndRect.bottom - hwndRect.top));
      }
    }

    if (windowWidth > 0 && windowHeight > 0) {
      dxvk::Com<IDirect3DSwapChain9> swapchain;
      hr = remixDevice->GetSwapChain(0, &swapchain);
      if (FAILED(hr) || swapchain.ptr() == nullptr) {
        return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
      }
      D3DPRESENT_PARAMETERS presentParams{};
      hr = swapchain->GetPresentParameters(&presentParams);
      if (FAILED(hr)) {
        return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
      }

      // reset swapchain if window has changed
      if (presentParams.BackBufferWidth != windowWidth && //
          presentParams.BackBufferHeight != windowHeight) {
        presentParams.BackBufferWidth = windowWidth;
        presentParams.BackBufferHeight = windowHeight;
        remixDevice->ResetEx(&presentParams, nullptr);
      }
    }

    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  bool isVersionCompatible(uint64_t userVersion) {
    constexpr uint64_t compiledVersion = REMIXAPI_VERSION_MAKE(REMIXAPI_VERSION_MAJOR, REMIXAPI_VERSION_MINOR, REMIXAPI_VERSION_PATCH);

    return remixapi_version::isClientVersionCompatible(userVersion, compiledVersion);
  }
}

extern "C"
{
  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_GetRayPortalCapabilities(
    uint32_t* out_maxActivePortalSurfaces,
    uint32_t* out_maxDedicatedPortalVolumes) {
    if (!out_maxActivePortalSurfaces || !out_maxDedicatedPortalVolumes) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    *out_maxActivePortalSurfaces = maxRayPortalCount;
    *out_maxDedicatedPortalVolumes = maxDedicatedRayPortalCount;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_CreatePersistentInstance(
    const remixapi_InstanceInfo* info,
    remixapi_PersistentInstanceHandle* out_handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!out_handle || !info || info->sType != REMIXAPI_STRUCT_TYPE_INSTANCE_INFO ||
        info->pNext != nullptr || info->mesh == nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    const remixapi_PersistentInstanceHandle handle =
      s_nextPersistentInstanceHandle.fetch_add(1, std::memory_order_relaxed);
    if (handle == 0) {
      return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
    }

    {
      std::lock_guard lock { s_mutex };
      s_persistentInstances.emplace(handle, *info);
      s_pendingPersistentInstanceUpserts[handle] = *info;
      s_pendingPersistentInstanceDestroys.erase(handle);
    }
    *out_handle = handle;
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_UpdatePersistentInstance(
    remixapi_PersistentInstanceHandle handle,
    const remixapi_InstanceInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (handle == 0 || !info || info->sType != REMIXAPI_STRUCT_TYPE_INSTANCE_INFO ||
        info->pNext != nullptr || info->mesh == nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    {
      std::lock_guard lock { s_mutex };
      auto persistent = s_persistentInstances.find(handle);
      if (persistent == s_persistentInstances.end()) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
      persistent->second = *info;
      s_pendingPersistentInstanceUpserts[handle] = *info;
      s_pendingPersistentInstanceDestroys.erase(handle);
    }
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_DestroyPersistentInstance(
    remixapi_PersistentInstanceHandle handle) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (handle == 0) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    {
      std::lock_guard lock { s_mutex };
      if (s_persistentInstances.erase(handle) == 0) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
      s_pendingPersistentInstanceUpserts.erase(handle);
      s_pendingPersistentInstanceDestroys.insert(handle);
    }
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_AutoInstancePersistentLights(void) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    // Drain pending work and apply on render thread at a safe point
    std::vector<PendingLightCreate> creates;
    std::vector<PendingLightUpdate> updates;
    std::vector<PendingDomeUpdate> domeUpdates;
    std::vector<remixapi_LightHandle> destroys;
    std::vector<PendingMeshCreate> meshCreates;
    std::unordered_map<remixapi_PersistentInstanceHandle, remixapi_InstanceInfo> persistentInstanceUpserts;
    std::unordered_set<remixapi_PersistentInstanceHandle> persistentInstanceDestroys;
    {
      std::lock_guard lock { s_mutex };
      s_handlesDeletedThisFrame.clear();
      creates.swap(s_pendingLightCreates);
      updates.swap(s_pendingLightUpdates);
      domeUpdates.swap(s_pendingDomeUpdates);
      destroys.swap(s_pendingLightDestroys);
      meshCreates.swap(s_pendingMeshCreates);
      persistentInstanceUpserts.swap(s_pendingPersistentInstanceUpserts);
      persistentInstanceDestroys.swap(s_pendingPersistentInstanceDestroys);
    }
    // Native-present fast path. If no C-API scene work is queued this frame and
    // no external light has ever been registered, there is nothing to apply or
    // re-instance. Emitting an empty CS chunk (plus an extra LockDevice) on every
    // native D3D9 Present is what disturbed the light pipeline for native-only
    // consumers — the "persistent lights break all lights / flicker" report.
    // Skip straight to the (self-gating) overlay flush. Genuine C-API light
    // consumers set s_externalLightApiUsed and keep the per-frame path.
    const bool hasPendingApiWork =
        !creates.empty() || !updates.empty() || !domeUpdates.empty() ||
        !destroys.empty() || !meshCreates.empty() ||
        !persistentInstanceUpserts.empty() || !persistentInstanceDestroys.empty();
    if (!hasPendingApiWork && !s_externalLightApiUsed.load(std::memory_order_relaxed)) {
      dxvk::fork_hooks::presentScreenOverlayFlush(remixDevice);
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }
    auto devLock = remixDevice->LockDevice();
    remixDevice->EmitCs([
      creates = std::move(creates),
      updates = std::move(updates),
      domeUpdates = std::move(domeUpdates),
      destroys = std::move(destroys),
      meshCreates = std::move(meshCreates),
      persistentInstanceUpserts = std::move(persistentInstanceUpserts),
      persistentInstanceDestroys = std::move(persistentInstanceDestroys)
    ](dxvk::DxvkContext* ctx) mutable {
      auto& sceneMgr = ctx->getCommonObjects()->getSceneManager();
      auto& lightMgr = sceneMgr.getLightManager();
      // Apply destroys first
      for (auto h : destroys) {
        if (h) {
          lightMgr.unregisterPersistentExternalLight(h);
          lightMgr.removeExternalLight(h);
        }
      }
      // Apply creates
      for (auto& create : creates) {
        if (create.isDome) {
          // Build dome light on the render thread
          auto preloadTexture = [ctx](const std::filesystem::path& path) {
            if (path.empty()) {
              return dxvk::TextureRef{};
            }
            auto assetData = dxvk::AssetDataManager::get().findAsset(path.string().c_str());
            if (assetData == nullptr) {
              return dxvk::TextureRef{};
            }
            auto uploadedTexture = ctx->getCommonObjects()->getTextureManager()
              .preloadTextureAsset(assetData, dxvk::ColorSpace::AUTO, true);
            return dxvk::TextureRef{ uploadedTexture };
          };

          dxvk::DomeLight domeLight;
          domeLight.radiance = create.radiance;
          domeLight.worldToLight = inverse(create.transform);
          domeLight.texture = preloadTexture(create.texturePath);
          domeLight.opacity = create.opacity;
          domeLight.blendType = create.blendType;

          uint32_t unused;
          ctx->getCommonObjects()->getSceneManager().trackTexture(domeLight.texture, unused, true, false);

          lightMgr.addExternalDomeLight(create.handle, domeLight);
        } else if (create.rtLight.has_value()) {
          // Analytical light
          lightMgr.addExternalLight(create.handle, *create.rtLight);
        }
        // Register all created lights as persistent
        lightMgr.registerPersistentExternalLight(create.handle);
        lightMgr.addExternalLightInstance(create.handle);
      }
      // Apply analytical updates
      for (auto& upd : updates) {
        if (upd.rtLight.has_value()) {
          lightMgr.registerPersistentExternalLight(upd.handle);
          lightMgr.addExternalLight(upd.handle, *upd.rtLight);
          lightMgr.addExternalLightInstance(upd.handle);
        }
      }
      // Apply dome updates
      for (auto& du : domeUpdates) {
        auto preloadTexture = [ctx](const std::filesystem::path& path) {
          if (path.empty()) {
            return dxvk::TextureRef{};
          }
          auto assetData = dxvk::AssetDataManager::get().findAsset(path.string().c_str());
          if (assetData == nullptr) {
            return dxvk::TextureRef{};
          }
          auto uploadedTexture = ctx->getCommonObjects()->getTextureManager()
            .preloadTextureAsset(assetData, dxvk::ColorSpace::AUTO, true);
          return dxvk::TextureRef{ uploadedTexture };
        };

        dxvk::DomeLight domeLight;
        domeLight.radiance = du.radiance;
        domeLight.worldToLight = inverse(du.transform);
        domeLight.texture = preloadTexture(du.texturePath);
        domeLight.opacity = du.opacity;
        domeLight.blendType = du.blendType;

        uint32_t unused;
        ctx->getCommonObjects()->getSceneManager().trackTexture(domeLight.texture, unused, true, false);

        lightMgr.registerPersistentExternalLight(du.handle);
        lightMgr.addExternalDomeLight(du.handle, domeLight);
        lightMgr.addExternalLightInstance(du.handle);
      }

      // Apply any mesh creates not already flushed by remixapi_DrawInstance
      applyPendingMeshCreatesOnCs(ctx, meshCreates);

      // Apply instance lifecycle changes only at this safe frame boundary.
      // Their cached definitions are replayed by RtxContext before the next
      // frame's scene resource and barrier preparation.
      for (remixapi_PersistentInstanceHandle handle : persistentInstanceDestroys) {
        sceneMgr.unregisterPersistentExternalDraw(handle);
      }
      for (const auto& persistent : persistentInstanceUpserts) {
        sceneMgr.registerPersistentExternalDraw(
          persistent.first, convert::toRtDrawState(persistent.second));
      }

      // Ensure persistent auto-instancing happens every frame
      lightMgr.queueAutoInstancePersistent();
    });

    // Forward any pending screen overlay to the render thread for this frame.
    dxvk::fork_hooks::presentScreenOverlayFlush(remixDevice);

    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_UpdateLightDefinition(
    remixapi_LightHandle handle,
    const remixapi_LightInfo* info) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    if (!handle || !info) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    // An update can create-or-replace an external light, so treat it as
    // external-light usage for the persistent re-instancing gate.
    s_externalLightApiUsed.store(true, std::memory_order_relaxed);
    // Handle dome light update if present in pNext chain
    if (auto extDome = pnext::find<remixapi_LightInfoDomeEXT>(info)) {
      if (!convert::isValidDomeBlend(*extDome)) {
        return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
      }
      auto cTransform = convert::tomat4(extDome->transform);
      auto cTexturePath = convert::topath(extDome->colorTexture);
      auto cRadiance = convert::tovec3(info->radiance);
      {
        std::lock_guard lock { s_mutex };
        s_pendingDomeUpdates.push_back(PendingDomeUpdate{ handle, cTransform, cTexturePath, cRadiance,
                                                          convert::todomeopacity(*extDome), convert::todomeblendtype(*extDome) });
      }
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }

    // For analytical lights require base LightInfo; convert immediately
    if (info->sType != REMIXAPI_STRUCT_TYPE_LIGHT_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    auto rt = convert::toRtLight(*info);
    if (!rt.has_value()) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    // Set the isDynamic flag from the LightInfo
    rt->isDynamic = info->isDynamic;

    // Set the ignoreViewModel flag from the LightInfo
    rt->ignoreViewModel = info->ignoreViewModel;

    {
      std::lock_guard lock { s_mutex };
      s_pendingLightUpdates.push_back(PendingLightUpdate{ handle, std::move(rt) });
    }
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_RegisterCallbacks(
    PFN_remixapi_BridgeCallback beginSceneCallback,
    PFN_remixapi_BridgeCallback endSceneCallback,
    PFN_remixapi_BridgeCallback presentCallback) {
    dxvk::fork_hooks::registerCallbacks(beginSceneCallback, endSceneCallback, presentCallback);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  remixapi_UIState REMIXAPI_CALL remixapi_GetUIState(void) {
    return dxvk::fork_hooks::getUiState(tryAsDxvk());
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SetUIState(remixapi_UIState state) {
    return dxvk::fork_hooks::setUiState(tryAsDxvk(), state);
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_DrawScreenOverlay(
    const void*     pPixelData,
    uint32_t        width,
    uint32_t        height,
    remixapi_Format format,
    float           opacity) {
    dxvk::D3D9DeviceEx* remixDevice = tryAsDxvk();
    if (!remixDevice) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    std::lock_guard lock { s_mutex };
    // Allocation failures throw; an exception must not unwind into the C caller.
    try {
      return dxvk::fork_hooks::drawScreenOverlay(remixDevice, pPixelData, width, height, format, opacity);
    } catch (const dxvk::DxvkError& e) {
      dxvk::Logger::err(dxvk::str::format("[RemixAPI] DrawScreenOverlay failed: ", e.message()));
    } catch (const std::bad_alloc&) {
      dxvk::Logger::err("[RemixAPI] DrawScreenOverlay failed: out of memory");
    }
    return REMIXAPI_ERROR_CODE_GENERAL_FAILURE;
  }

  remixapi_ErrorCode REMIXAPI_CALL remixapi_SetGameValue(
    const char* key,
    const char* value) {
    if (!key || key[0] == '\0' || !value) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    // Keep the generic Plus key/value contract intact, then adapt weather keys
    // into the native typed subsystem when a device is available. The native
    // WeatherBlender never depends on this untyped transport.
    if (!dxvk::fork_game_state::GameStateStore::get().set(
      std::string{ key }, std::string{ value })) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    applyWeatherGameValue(getWeatherBlender(tryAsDxvk()), key, value);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI uint32_t REMIXAPI_CALL rtxvr_GetApiVersion(void) { return RTXVR_API_VERSION; }
  REMIXAPI int REMIXAPI_CALL rtxvr_Start(const rtxvr_StartInfo* info) {
    std::lock_guard lock(s_mutex);
    return s_dxvkDevice ? s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().start(info) : RTXVR_E_NO_DEVICE;
  }
  REMIXAPI void REMIXAPI_CALL rtxvr_Stop(void) {
    std::lock_guard lock(s_mutex);
    if (s_dxvkDevice) { s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().stop(); }
  }
  REMIXAPI int REMIXAPI_CALL rtxvr_UpdateEyes(const rtxvr_Eye eyes[2]) {
    std::lock_guard lock(s_mutex);
    return s_dxvkDevice ? s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().updateEyes(eyes) : RTXVR_E_NO_DEVICE;
  }
  REMIXAPI int REMIXAPI_CALL rtxvr_SetQuality(const rtxvr_Quality* quality) {
    std::lock_guard lock(s_mutex);
    return s_dxvkDevice ? s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().setQuality(quality) : RTXVR_E_NO_DEVICE;
  }
  REMIXAPI int REMIXAPI_CALL rtxvr_PushFramePose(const rtxvr_FramePose* pose) {
    std::lock_guard lock(s_mutex);
    return s_dxvkDevice ? s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().pushPose(pose) : RTXVR_E_NO_DEVICE;
  }
  REMIXAPI int REMIXAPI_CALL rtxvr_SetOverlaySource(uint64_t handle, uint32_t width, uint32_t height) {
    std::lock_guard lock(s_mutex);
    return s_dxvkDevice ? s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().overlaySource(handle,width,height) : RTXVR_E_NO_DEVICE;
  }
  REMIXAPI int REMIXAPI_CALL rtxvr_Capture(const wchar_t* folder, uint32_t what) {
    std::lock_guard lock(s_mutex);
    return s_dxvkDevice ? s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().capture(folder,what) : RTXVR_E_NO_DEVICE;
  }
  REMIXAPI int REMIXAPI_CALL rtxvr_SetOverlayWindow(uint64_t handle,uint32_t flags) {
    std::lock_guard lock(s_mutex);
    return s_dxvkDevice ? s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().overlayWindow(handle,flags) : RTXVR_E_NO_DEVICE;
  }
  REMIXAPI int REMIXAPI_CALL rtxvr_GetStatus(rtxvr_Status* status) {
    std::lock_guard lock(s_mutex);
    if (!status || status->structSize != sizeof(*status)) { return RTXVR_E_ARGUMENT; }
    if (!s_dxvkDevice) { *status={}; status->structSize=sizeof(*status); return RTXVR_OK; }
    return s_dxvkDevice->GetDXVKDevice()->getCommon()->metaVr().status(status);
  }

  // NV-DXVK start: poster (GMod): a picture several times the window's size, traced in tiles (rtx_poster.h)
  REMIXAPI uint32_t REMIXAPI_CALL rtxposter_GetApiVersion(void) { return RTXPOSTER_API_VERSION; }
  // GMod never registers its D3D9 device with the Remix API (s_dxvkDevice stays empty), so the exports reach the
  // device's poster through the poster itself (rtx_poster_instance.h).
  REMIXAPI int REMIXAPI_CALL rtxposter_Start(const rtxposter_Request* request) { return dxvk::poster::apiStart(request); }
  REMIXAPI void REMIXAPI_CALL rtxposter_Cancel(void) { dxvk::poster::apiCancel(); }
  REMIXAPI int REMIXAPI_CALL rtxposter_GetStatus(rtxposter_Status* status) { return dxvk::poster::apiStatus(status); }
  // NV-DXVK end

  remixapi_ErrorCode REMIXAPI_CALL remixapi_GetGameValue(
    const char* key,
    char*       out_buffer,
    uint32_t    in_buffer_size,
    uint32_t*   out_actual_size) {
    if (key == nullptr || key[0] == '\0') {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (out_actual_size == nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (in_buffer_size > 0 && out_buffer == nullptr) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }

    std::string value;
    const bool hasTypedWeatherValue = getWeatherGameValue(tryAsDxvk(), key, value);
    if (!hasTypedWeatherValue
        && !dxvk::fork_game_state::GameStateStore::get().tryGet(std::string{ key }, value)) {
      *out_actual_size = 0;
      return REMIXAPI_ERROR_CODE_SUCCESS;
    }

    const uint32_t needed = static_cast<uint32_t>(value.size()) + 1u;
    *out_actual_size = needed;
    if (in_buffer_size >= needed) {
      std::memcpy(out_buffer, value.data(), value.size());
      out_buffer[value.size()] = '\0';
    }
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  // HdRemix queues its bound AOV copies before Present so the completion signal includes them.
  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixinternal_QueueAovCopy(
    IDirect3DSurface9* destination, remixapi_dxvk_CopyRenderingOutputType type) {
    return copyRenderingOutput(destination, type, true);
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixinternal_SetAovRequests(uint32_t raw, uint32_t coverage) {
    static_assert(kRawAovWorldPosition == (1u << REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_WORLD_POSITION_RAW));
    static_assert(kRawAovTexcoords == (1u << REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_TEXCOORDS_RAW));
    static_assert(kRawAovNormal == (1u << REMIXAPI_DXVK_COPY_RENDERING_OUTPUT_TYPE_NORMAL_F32));
    if ((raw & ~kRawAovAll) || coverage > 1) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    std::lock_guard lock { s_mutex };
    auto* device = tryAsDxvk();
    if (!device) {
      return REMIXAPI_ERROR_CODE_REMIX_DEVICE_WAS_NOT_REGISTERED;
    }
    device->EmitCs([raw, coverage](dxvk::DxvkContext* ctx) {
      ctx->getCommonObjects()->getResources().setAovRequests(raw, coverage);
    });
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

  REMIXAPI remixapi_ErrorCode REMIXAPI_CALL remixapi_InitializeLibrary(const remixapi_InitializeLibraryInfo* info,
                                                                       remixapi_Interface* out_result) {
    if (!info || info->sType != REMIXAPI_STRUCT_TYPE_INITIALIZE_LIBRARY_INFO) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (!out_result) {
      return REMIXAPI_ERROR_CODE_INVALID_ARGUMENTS;
    }
    if (!isVersionCompatible(info->version)) {
      return REMIXAPI_ERROR_CODE_INCOMPATIBLE_VERSION;
    }
    // The version is process-global, so the most recent initialize wins.
    s_apiVersion = info->version;

    auto interf = remixapi_Interface {};
    {
      // Upstream vtable slots
      interf.Startup = remixapi_Startup;
      interf.Shutdown = remixapi_Shutdown;
      interf.Present = remixapi_Present;
      interf.CreateMaterial = remixapi_CreateMaterial;
      interf.DestroyMaterial = remixapi_DestroyMaterial;
      interf.CreateMesh = remixapi_CreateMesh;
      interf.DestroyMesh = remixapi_DestroyMesh;
      interf.SetupCamera = remixapi_SetupCamera;
      interf.SetCameraMediumMaterial = remixapi_SetCameraMediumMaterial;
      interf.SetWaterSim = remixapi_SetWaterSim;
      interf.AddWaterDisturbance = remixapi_AddWaterDisturbance;
      interf.DrawInstance = remixapi_DrawInstance;
      interf.CreateLight = remixapi_CreateLight;
      interf.DestroyLight = remixapi_DestroyLight;
      interf.DrawLightInstance = remixapi_DrawLightInstance;
      interf.SetConfigVariable = remixapi_SetConfigVariable;
      interf.dxvk_CreateD3D9 = remixapi_dxvk_CreateD3D9_legacy;
      interf.dxvk_RegisterD3D9Device = remixapi_dxvk_RegisterD3D9Device;
      interf.dxvk_GetExternalSwapchain = remixapi_dxvk_GetExternalSwapchain;
      interf.dxvk_GetVkImage = remixapi_dxvk_GetVkImage;
      interf.dxvk_CopyRenderingOutput = remixapi_dxvk_CopyRenderingOutput;
      interf.dxvk_SetDefaultOutput = remixapi_dxvk_SetDefaultOutput;
      interf.pick_RequestObjectPicking = remixapi_pick_RequestObjectPicking;
      interf.pick_HighlightObjects = remixapi_pick_HighlightObjects;
      // Fork-added vtable slots (anonymous-namespace; must be assigned here where they're visible)
      interf.CreateMeshBatched = remixapi_CreateMeshBatched;
      interf.AddTextureHash = remixapi_AddTextureHash;
      interf.RemoveTextureHash = remixapi_RemoveTextureHash;
      interf.CreateTexture = remixapi_CreateTexture;
      interf.DestroyTexture = remixapi_DestroyTexture;
      interf.dxvk_GetTextureHash = remixapi_dxvk_GetTextureHash;
      interf.dxvk_GetSharedD3D11TextureHandle = remixapi_dxvk_GetSharedD3D11TextureHandle;
      interf.GetUIState = remixapi_GetUIState;
      interf.SetUIState = remixapi_SetUIState;
      interf.DrawScreenOverlay = remixapi_DrawScreenOverlay;
      interf.CreateLightBatched = remixapi_CreateLightBatched;
      interf.SetGameValue = remixapi_SetGameValue;
      interf.RequestVramCompaction = remixapi_RequestVramCompaction;
      interf.GetVramStats = remixapi_GetVramStats;
      interf.RequestTextureVramFree = remixapi_RequestTextureVramFree;
      interf.GetGameValue = remixapi_GetGameValue;
      // Upstream's GPU-resident scene functions (0.1000.3), after SetWaterSim and AddWaterDisturbance.
      interf.SceneInstanceAdd = remixapi_SceneInstanceAdd;
      interf.SceneInstanceUpdate = remixapi_SceneInstanceUpdate;
      interf.SceneInstanceRemove = remixapi_SceneInstanceRemove;
      interf.UpdateMaterial = remixapi_UpdateMaterial;
      // Fork-added vtable slots (extern-C exported; delegated to fork hook)
      dxvk::fork_hooks::remixApiVtableInit(interf);
      // Upstream's 0.6.14 to 0.7.4 functions (0.1000.4), after UpdateMaterial. Its DestroyTexture is the fork's slot.
      interf.SceneLightAdd = remixapi_SceneLightAdd;
      interf.SceneLightUpdate = remixapi_SceneLightUpdate;
      interf.SceneLightRemove = remixapi_SceneLightRemove;
      interf.CreateTextureFromFile = remixapi_CreateTextureFromFile;
      interf.AcquireConfigLayer = remixapi_AcquireConfigLayer;
      interf.SetConfigLayerBlending = remixapi_SetConfigLayerBlending;
      interf.ReleaseConfigLayer = remixapi_ReleaseConfigLayer;
      interf.CreateTextureFromMemory = remixapi_CreateTextureFromMemory;
      interf.UpdateTextureFromMemory = remixapi_UpdateTextureFromMemory;
      interf.GetConfigVariableResolved = remixapi_GetConfigVariableResolved;
    }
    static_assert(sizeof(interf) == 57 * sizeof(void*), "Add/remove function registration");

    remixapi_version::writeClientInterface(interf, info->version, out_result);
    return REMIXAPI_ERROR_CODE_SUCCESS;
  }

}
