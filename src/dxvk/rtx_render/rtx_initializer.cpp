/*
* Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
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
#pragma once

#include "rtx_initializer.h"
#include "rtx_fork_game_state.h"
#include "rtx_fork_fsr_framegen.h"
#include "rtx_fork_fsr.h"
#include "rtx_xess.h"
#include "rtx_scene_manager.h"
#include "rtx_asset_replacer.h"
#include "rtx_options.h"
#include "rtx_opacity_micromap_manager.h"
#include "../../util/thread.h"
#include "dxvk_context.h"
#include "dxvk_device.h"
#include "rtx_shader_manager.h"
#include "rtx_texture_manager.h"
#include "rtx_io.h"
#include "dxvk_raytracing.h"
#include "rtx_debug_view.h"
#include "rtx_sparse_rendering.h"
#include "rtx_restir_gi_rayquery.h"
#include "rtx_taa.h"
#include "rtx_nis.h"
#include "rtx_tone_mapping.h"
#include "rtx_neural_radiance_cache.h"
#include "rtx_ray_reconstruction.h"
#include "rtx_geometry_initializer.h"

namespace dxvk {
  namespace {
    // Garry's Mod loads Chromium (libcef.dll and its chrome_elf.dll) a few seconds after the
    // device is created. While chrome_elf initialises it hooks NtMapViewOfSection, and a file
    // mapping made on another thread inside that window calls a null function pointer: a crash
    // dump showed this thread dying in MapViewOfFile while reading a mod's DDS texture. Mods
    // load in the background anyway, so in GMod let Chromium finish loading first (bounded,
    // so a launch without Chromium only waits once, and given up when the device goes away).
    template<typename Cancelled>
    void waitForEmbeddedChromium(const Cancelled& cancelled) {
      // NV-DXVK start: Garry's Mod's game under either executable name (gmod.exe, gmod_win64.exe)
      if (!env::isGarrysMod()) {
        return;
      }
      // NV-DXVK end
      using clock = std::chrono::steady_clock;
      const auto deadline = clock::now() + std::chrono::seconds(20);
      while (!GetModuleHandleW(L"libcef.dll") && clock::now() < deadline && !cancelled()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
      }
      // The module is listed as soon as it is mapped; its imports (chrome_elf) initialise after.
      const auto settled = clock::now() + std::chrono::seconds(2);
      while (clock::now() < settled && !cancelled()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
      }
    }
  }

  RtxInitializer::RtxInitializer(DxvkDevice* device)
  : CommonDeviceObject(device) {
    // The upscaling closure of updateGraphicsPresets, update*Upscaler/Preset and
    // applyFrameGenerationType. Lighting, sky and category writes cannot change the snapshot.
    const RtxOptionImpl* dependencies[] = {
      &RtxOptions::upscalerTypeObject(), &RtxOptions::frameGenerationTypeObject(),
      &RtxOptions::graphicsPresetObject(), &RtxOptions::dlssPresetObject(),
      &RtxOptions::nisPresetObject(), &RtxOptions::taauPresetObject(),
      &RtxOptions::qualityDLSSObject(), &RtxOptions::resolutionScaleObject(),
      &RtxOptions::reflexModeObject(), &RtxOptions::enableRayReconstructionObject(),
      &RtxOptions::Automation::disableUpdateUpscaleFromDlssPresetObject(),
      &DxvkDLSS::presetObject(), &DxvkXeSS::XessOptions::presetObject(), &DxvkFSR::FSROptions::presetObject(),
      &DxvkDLFG::enableObject(), &DxvkDLFG::litePresetObject(), &DxvkDLFG::maxInterpolatedFramesObject(),
      &DxvkDLFG::enablePresentMeteringObject(), &DxvkFSRFrameGen::enableObject(),
    };
    fork_game_state::GameStateStore::get().beginUpscalingState(this,
      std::vector<const void*>(std::begin(dependencies), std::end(dependencies)));
    Logger::info("[RTX Upscaling State] startup pending: 1 0 0 0 0 0 0");
  }

  void RtxInitializer::onDestroy() {
    m_upscalingPresetsInitialized = false;
    fork_game_state::GameStateStore::get().endUpscalingState(this);
    // Raised before the joins below so the asset loaders abandon their prim walks rather
    // than running the stage to completion - otherwise quitting while enhancements load
    // blocks for the whole remaining load and looks like a hang.
    if (auto& replacer = m_device->getCommon()->getSceneManager().getAssetReplacer()) {
      replacer->cancelLoading();
    }

    waitForShaderPrewarm();

    if (m_asyncAssetLoadThread.joinable()) {
      if (!m_assetsLoaded) {
        Logger::warn("Async asset loading thread is running while device is being destroyed! Attempting to join...");
      }
      m_asyncAssetLoadThread.join();
    }
  }

  void RtxInitializer::initialize() {
    ShaderManager::getInstance()->setDevice(m_device);
    DxvkObjects* pCommon = m_device->getCommon();

#ifdef WITH_RTXIO
    if (RtxIo::enabled()) {
      RtxIo::get().initialize(m_device);
    }
    // start async before starting asset loading
    pCommon->getTextureManager().startAsync();
#endif

    m_device->getCommon()->getGeometryInitializer().start();

    const VkPhysicalDeviceProperties& gpuProperties = m_device->adapter()->devicePropertiesExt().core.properties;
    GpuOverrides::setCurrentGpu(gpuProperties.vendorID, gpuProperties.deviceID);
    GpuOverrides::logInvalidEntries();

    // Initialize RTX settings presets
    // Todo: Improve this preset override functionality [REMIX-1482]
    // Currently this logic is very confusing and is intended to skip preset initialization from overriding options, but only results in weird behavior
    // when a termination frame is not set (due to running a test locally in a more open-ended way), or due to how the ultra preset is being used but
    // it is being treated more as a custom preset in practice (except it's not fully custom either due to other preset initialization happening in dxvk_imgui.cpp,
    // though to be fair this logic is not acutally invoked I think unless the Remix menu is opened, but it still shouldn't be split out like this especially if a user
    // is debugging tests and opens the menu only for all the graphics settings to change).
    // Additionally, skipping this logic skips the DLSS preset initialization which is also probably wrong (though the tests will have to explicitly ask for DLSS
    // to be disabled if this is changed).
    if (env::getEnvVar("DXVK_TERMINATE_APP_FRAME") == "" ||
        env::getEnvVar("DXVK_GRAPHICS_PRESET_TYPE") != "0") {
      const DxvkDeviceInfo& deviceInfo = m_device->adapter()->devicePropertiesExt();

      RtxOptions::updateUpscalerFromDlssPreset();
      RtxOptions::updateGraphicsPresets(m_device);
      RtxOptions::updateRaytraceModePresets(deviceInfo.core.properties.vendorID, deviceInfo.khrDeviceDriverProperties.driverID);
    } else {
      // Default, init to custom unless otherwise specified
      if (RtxOptions::graphicsPreset() == GraphicsPreset::Auto) {
        RtxOptions::graphicsPreset.setDeferred(GraphicsPreset::Custom);
      }

      // Need to initialize DLSS-RR settings in test cases.
      // Warning: this will override multiple global options, including any values set by the test workflow.
      if (env::getEnvVar("DXVK_RAY_RECONSTRUCTION") != "0") {
        RtxOptions::updateLightingSetting();
      }
    }

    // Configure shader manager to understand bindless layouts
    ShaderManager::getInstance()->addGlobalExtraLayout(pCommon->getSceneManager().getBindlessResourceManager().getGlobalBindlessTableLayout(BindlessResourceManager::Buffers));
    ShaderManager::getInstance()->addGlobalExtraLayout(pCommon->getSceneManager().getBindlessResourceManager().getGlobalBindlessTableLayout(BindlessResourceManager::Textures));
    ShaderManager::getInstance()->addGlobalExtraLayout(pCommon->getSceneManager().getBindlessResourceManager().getGlobalBindlessTableLayout(BindlessResourceManager::Samplers));

    // Opacity micromap support selects the ray tracing pipeline variants, so it has to be known before prewarming picks them.
    RtxOptions::setIsOpacityMicromapSupported(OpacityMicromapManager::checkIsOpacityMicromapSupported(*m_device));

    // Need to promote all of the hardware support Options before prewarming shaders.
    RtxOptionManager::applyPendingValues(m_device, /* forceOnChange */ true);
    // Nothing has been rendered yet, so a clear that the option callbacks requested needs no context.
    pCommon->getSceneManager().clearIfRequested(nullptr);

    // Kick off shader prewarming
    startPrewarmShaders();

    // Load assets (if any) as early as possible
    if (RtxOptions::asyncAssetLoading()) {
      // Async asset loading (USD)
      m_asyncAssetLoadThread = dxvk::thread([this] {
        env::setThreadName("rtx-initialize-assets");
        waitForEmbeddedChromium([this] {
          const auto& replacer = m_device->getCommon()->getSceneManager().getAssetReplacer();
          return replacer && replacer->isLoadingCancelled();
        });
        loadAssets();
      });
    } else {
      loadAssets();
    }
    pCommon->metaDLSS(); // Lazy allocator triggers init in ctor
    pCommon->metaDLFG();

    if (!asyncShaderFinalizing()) {
      // Wait for all prewarming to complete before calling "RTX initialized"
      waitForShaderPrewarm();
    }
    m_upscalingPresetsInitialized = true;
    publishUpscalingState();
    std::string upscalingState;
    fork_game_state::GameStateStore::get().tryGet(fork_game_state::kUpscalingStateKey, upscalingState);
    Logger::info(str::format("[RTX Upscaling State] startup resolved: ", upscalingState));
  }

  void RtxInitializer::publishUpscalingState() {
    if (!m_upscalingPresetsInitialized) {
      return;
    }
    auto* common = m_device->getCommon();
    const bool dlss = m_device->extensions().nvxBinaryImport
      && m_device->extensions().nvxImageViewHandle && m_device->extensions().khrPushDescriptor
      && common->metaDLSS().supportsDLSS();
    const bool dlfg = common->metaDLFG().supportsDLFG() && !common->metaDLFG().hasDLFGFailed();
    const bool fsrfg = common->metaFSRFrameGen().supportsFSRFrameGen();

    // Match markDirty's lock order and copy both effective enums from the same resolution.
    std::lock_guard<std::mutex> lock(RtxOptionImpl::getUpdateMutex());
    fork_game_state::GameStateStore::get().publishUpscalingState(this, {
      true, static_cast<uint32_t>(RtxOptions::upscalerType.getValueNoLock()),
      static_cast<uint32_t>(RtxOptions::frameGenerationType.getValueNoLock()), dlss, dlfg, fsrfg });
  }

  void RtxInitializer::release() {
    if (asyncShaderFinalizing()) {
      // Wait for all prewarming to complete 
      waitForShaderPrewarm();
    }

    ShaderManager::destroyInstance();
#ifdef WITH_RTXIO
    RtxIo::get().release();
#endif
  }

  void RtxInitializer::loadAssets() {
    m_assetsLoaded = false;

    Rc<DxvkContext> ctx = m_device->createContext();

    ctx->beginRecording(m_device->createCommandList());

    DxvkObjects* pCommon = m_device->getCommon();
    pCommon->getSceneManager().initialize(ctx);

    ctx->flushCommandList();

    m_assetsLoaded = true;
  }

  void RtxInitializer::startPrewarmShaders() {
    // If we want to run without shader prewarming, then pipelines will be built inline with other GPU work on first use (typically means
    // long stutters whenever a yet to be compiled pipeline comes into use).
    if (!asyncShaderPrewarming()
        // WAR: Shader prewarming caused a deadlock on AMD in the past so it is forcibly disabled, should re-evaluate this at some point.
        || m_device->properties().core.properties.vendorID == static_cast<uint32_t>(DxvkGpuVendor::Amd)) {
      return;
    }

    DxvkObjects* pCommon = m_device->getCommon();

    // Prewarm all the shaders we'll need for RT by registering them (per-pass) with the driver
    pCommon->metaPathtracerGbuffer().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaPathtracerIntegrateDirect().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaPathtracerIntegrateIndirect().prewarmShaders(pCommon->pipelineManager());

    pCommon->metaDebugView().prewarmShaders(pCommon->pipelineManager());

    pCommon->metaSparseRendering().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaReSTIRGIRayQuery().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaTAA().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaNIS().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaToneMapping().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaNeuralRadianceCache().prewarmShaders(pCommon->pipelineManager());
    pCommon->metaRayReconstruction().prewarmShaders(pCommon->pipelineManager());

    // Prewarm the rest of the pipelines that can be done automatically
    AutoShaderPipelinePrewarmer::prewarmComputePipelines(pCommon->pipelineManager());
  }

  void RtxInitializer::waitForShaderPrewarm() {
    if (m_warmupComplete) {
      return;
    }

    // Wait for all shader prewarming to complete
    while (m_device->getCommon()->pipelineManager().isCompilingShaders()) {
      Sleep(1);
    }

    DxvkRaytracingPipeline::releaseFinalizer();

    m_warmupComplete = true;
  }
}
