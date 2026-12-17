/*
* Copyright (c) 2026, Kim2091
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
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>

#include "numos/renderer.h"

#include "rtx_numos.h"
#include "rtx_atmosphere.h"
#include "rtx_fork_numos_night.h"
#include "rtx_fork_numos_horizon.h"
#include "rtx/pass/numos/numos_horizon_bindings.h"
#include <rtx_shaders/numos_horizon_air.h>
#include <rtx_shaders/numos_lower_tiles.h>
#include "rtx/pass/numos/numos_lower_tiles.h"
#include "rtx_numos_ui_state.h"
#include "dxvk_device.h"
#include "dxvk_scoped_annotation.h"
#include "rtx_dlss.h"
#include "rtx_shader_manager.h"
#include <rtx_shaders/composite_sky_provider.h>
#include "rtx_context.h"
#include "rtx_debug_view.h"
#include "rtx_global_volumetrics.h"
#include "rtx_light_manager.h"
#include "rtx_numos_gpu.h"
#include "rtx_fork_numos_rays.h"
#include "rtx_numos_settings.h"
#include "rtx_numos_weather.h"
#include "rtx_options.h"
#include "rtx_scene_manager.h"
#include "rtx/pass/common_binding_indices.h"
#include "rtx/pass/composite/composite_args.h"
#include "rtx/pass/composite/composite_binding_indices.h"
#include "rtx/pass/raytrace_args.h"
#include "rtx/utility/debug_view_indices.h"
#include "../../util/log/log.h"
#include "../../util/util_env.h"
#include "../../util/util_global_time.h"
#include "../../util/util_once.h"

namespace dxvk {

  namespace {
    constexpr size_t kNightArgsOffset = align(sizeof(numos::AtmosphereArgs), 256);
    static_assert(sizeof(NumosNightArgs) == 112);

    numos::Vector3 toNumos(const Vector3& v) {
      return numos::Vector3(v.x, v.y, v.z);
    }

    Vector3 toRemix(const numos::Vector3& v) {
      return Vector3(v.x, v.y, v.z);
    }

    class CompositeSkyProviderShader : public ManagedShader {
      SHADER_SOURCE(CompositeSkyProviderShader, VK_SHADER_STAGE_COMPUTE_BIT, composite_sky_provider)

      BEGIN_PARAMETER()
        RW_TEXTURE2D_READONLY(COMPOSITE_SHARED_FLAGS_INPUT)
        TEXTURE2D(COMPOSITE_SHARED_RADIANCE_RG_INPUT)
        TEXTURE2D(COMPOSITE_SHARED_RADIANCE_B_INPUT)
        RW_TEXTURE2D_READONLY(COMPOSITE_PRIMARY_ATTENUATION_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_SPECULAR_ALBEDO_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_LINEAR_VIEW_Z_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_VIRTUAL_WORLD_SHADING_NORMAL_INPUT)
        RW_TEXTURE2D_READONLY(COMPOSITE_SECONDARY_ATTENUATION_INPUT)
        TEXTURE2D(COMPOSITE_SECONDARY_ALBEDO_INPUT)
        TEXTURE2D(COMPOSITE_SECONDARY_SPECULAR_ALBEDO_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_DIRECT_DIFFUSE_RADIANCE_HIT_DISTANCE_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_DIRECT_SPECULAR_RADIANCE_HIT_DISTANCE_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_INDIRECT_DIFFUSE_RADIANCE_HIT_DISTANCE_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_INDIRECT_SPECULAR_RADIANCE_HIT_DISTANCE_INPUT)
        TEXTURE2D(COMPOSITE_SECONDARY_COMBINED_DIFFUSE_RADIANCE_HIT_DISTANCE_INPUT)
        TEXTURE2D(COMPOSITE_SECONDARY_COMBINED_SPECULAR_RADIANCE_HIT_DISTANCE_INPUT)
        CONSTANT_BUFFER(COMPOSITE_CONSTANTS_INPUT)
        TEXTURE2D(COMPOSITE_BSDF_FACTOR_INPUT)
        TEXTURE2D(COMPOSITE_BSDF_FACTOR2_INPUT)
        TEXTURE2D(COMPOSITE_PIXEL_SAMPLING_RATE_INPUT)
        SAMPLER3D(COMPOSITE_VOLUME_FILTERED_RADIANCE_AGE_INPUT)
        SAMPLER3D(COMPOSITE_VOLUME_FILTERED_RADIANCE_Y_INPUT)
        SAMPLER3D(COMPOSITE_VOLUME_FILTERED_RADIANCE_CO_CG_INPUT)
        TEXTURE2D(COMPOSITE_ALPHA_GBUFFER_INPUT)
        TEXTURE2D(COMPOSITE_ACTIVE_PIXEL_MASK_INPUT)
        TEXTURE2D(COMPOSITE_ACTIVE_LOCAL_PIXEL_COORDS_INPUT)
        TEXTURE2D(COMPOSITE_TILE_ACTIVE_COUNTS_INPUT)
        TEXTURE2D(COMPOSITE_PRIMARY_SURFACE_FLAGS_INPUT)
        // Upstream's composite inputs (90ede8a5c, a6ef4a65e), which composite.comp.slang reads in both variants
        TEXTURE2D(COMPOSITE_PRIMARY_SKY_ATTENUATION_INPUT)
        TEXTURE2D(COMPOSITE_VIEW_DISTANCE_FOREGROUND_INPUT)
        TEXTURE2DARRAY(COMPOSITE_BLUE_NOISE_TEXTURE)
        SAMPLER3D(COMPOSITE_VALUE_NOISE_SAMPLER)
        SAMPLER2D(COMPOSITE_SKY_LIGHT_TEXTURE)
        SAMPLERCUBE(COMPOSITE_SKY_PROBE_TEXTURE)
        TEXTURE2D(COMPOSITE_SKY_FOREGROUND_INPUT)
        TEXTURE2D(COMPOSITE_SKY_LOWER_AIR)
        TEXTURE2D(COMPOSITE_SKY_ANTIPODE_CLOUD)
        TEXTURE2D(COMPOSITE_SKY_ANTIPODE_DEPTH)
        TEXTURE2D(COMPOSITE_SKY_SECONDARY_HIT_DISTANCE_INPUT)
        CONSTANT_BUFFER(COMPOSITE_SKY_ARGS_INPUT)
        CONSTANT_BUFFER(COMPOSITE_SKY_NIGHT_CONTROLS)
        TEXTURE2D(COMPOSITE_SKY_NIGHT_STARS)
        TEXTURE2D(COMPOSITE_SKY_NIGHT_GALAXY)
        TEXTURE2D(COMPOSITE_SKY_NIGHT_NEBULA)
        TEXTURE2D(COMPOSITE_SKY_NIGHT_CONSTELLATIONS)
        SAMPLER(COMPOSITE_SKY_NIGHT_SAMPLER)
        CONSTANT_BUFFER(COMPOSITE_SKY_RAY_CONTROLS)
        TEXTURE2D(COMPOSITE_SKY_RAY_HISTORY)
        TEXTURE2D(COMPOSITE_SKY_CLOUD_RENDER_INPUT)
        TEXTURE2D(COMPOSITE_SKY_CLOUD_DEPTH_INPUT)
        TEXTURE3D(COMPOSITE_SKY_HAZE_NEAR_SCATTER_INPUT)
        TEXTURE3D(COMPOSITE_SKY_HAZE_FAR_SCATTER_INPUT)
        TEXTURE3D(COMPOSITE_SKY_HAZE_FAR_TRANSMITTANCE_INPUT)
        TEXTURE3D(COMPOSITE_SKY_HAZE_FROXEL_AUX_INPUT)
        STRUCTURED_BUFFER(COMPOSITE_SKY_HAZE_LIGHTS_INPUT)
        STRUCTURED_BUFFER(COMPOSITE_SKY_HAZE_LIGHT_CLUSTERS_INPUT)
        SAMPLER(COMPOSITE_SKY_HAZE_SAMPLER_INPUT)
        TEXTURE2D(COMPOSITE_SKY_TRANSMITTANCE_LUT_INPUT)
        TEXTURE2D(COMPOSITE_SKY_MULTISCATTERING_LUT_INPUT)
        TEXTURE2D(COMPOSITE_SKY_VIEW_LUT_INPUT)
        SAMPLER(COMPOSITE_SKY_VIEW_SAMPLER_INPUT)
        TEXTURE2D(COMPOSITE_SKY_CLOUD_TRANSMITTANCE_LUT_INPUT)
        TEXTURE3D(COMPOSITE_SKY_CLOUD_SHADOW_MAP_INPUT)
        SAMPLER(COMPOSITE_SKY_CLOUD_NOISE_SAMPLER_INPUT)
        TEXTURE2D(COMPOSITE_SKY_CLOUD_SECONDARY_LUT_INPUT)
        STRUCTURED_BUFFER(COMPOSITE_SKY_STAR_CELLS_INPUT)
        STRUCTURED_BUFFER(COMPOSITE_SKY_STARS_INPUT)
        STRUCTURED_BUFFER(COMPOSITE_SKY_MILKY_WAY_INPUT)
        TEXTURE2D(COMPOSITE_SKY_STARLIGHT_LOW_INPUT)
        TEXTURE2D(COMPOSITE_SKY_MOON_INPUT)

        RW_TEXTURE2D(COMPOSITE_PRIMARY_ALBEDO_INPUT_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_ACCUMULATED_FINAL_OUTPUT_INPUT_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_SKY_BIAS_MASK_INPUT_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_SKY_DEPTH_INPUT_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_SKY_MOTION_VECTOR_INPUT_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_SKY_DEPTH_DLSSRR_INPUT_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_SKY_MOTION_VECTOR_DLSSRR_INPUT_OUTPUT)

        RW_TEXTURE2D(COMPOSITE_FINAL_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_LAST_FINAL_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_ALPHA_BLEND_RADIANCE_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_DEBUG_VIEW_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_RAY_RECONSTRUCTION_HIT_DISTANCE_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_DLSS_NR_CONTROL_MASK_OUTPUT)
        RW_TEXTURE2D(COMPOSITE_PRIMARY_COVERAGE_OUTPUT)
        // Upstream's sparse rendering output (0ae9e35af), which composite.comp.slang writes in both variants
        RW_TEXTURE2D(COMPOSITE_NOISELESS_LUMINANCE_OUTPUT)
      END_PARAMETER()
    };

    // These index the external views of NumosGpu.
    constexpr uint32_t kLinearViewZView = 0;
    constexpr uint32_t kBlueNoiseView = 1;

    constexpr float kMinDistantHalfAngle = 0.0005f;

    // Remix's Camera is NUMOS's copy with upstream's previousCameraPositionDelta and pad0 appended (4046a839b, 16 bytes);
    // NUMOS reads the shared part only, so that part is what is copied.
    static_assert(offsetof(Camera, flags) == offsetof(numos::Camera, flags), "Remix's Camera and NUMOS's copy of it differ");
    static_assert(sizeof(Camera) == sizeof(numos::Camera) + 16, "Remix's Camera grew past NUMOS's copy by more than upstream's 16 bytes");
    static_assert(sizeof(numos::Camera::viewToWorld) == 16 * sizeof(float), "NUMOS mat4 is not 16 floats");

    std::vector<uint8_t> readFile(const std::string& path) {
      std::ifstream file(path, std::ios::binary);
      if (!file) {
        return {};
      }
      return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }

    // Matches the variant that NUMOS's dispatchCloudRender picks.
    numos::PassId getCloudRenderPass(const numos::Settings& settings) {
      if (settings.cloudProfilingMode == 9) {
        return numos::PassId::cloud_render_reference;
      }
      return settings.cloudPerformancePreset == 1 ? numos::PassId::cloud_render_fast : numos::PassId::cloud_render;
    }

    class LowerCloudTilesShader : public ManagedShader {
      SHADER_SOURCE(LowerCloudTilesShader, VK_SHADER_STAGE_COMPUTE_BIT, numos_lower_tiles)
      BEGIN_PARAMETER()
        CONSTANT_BUFFER(NUMOS_LOWER_FRAME)
        TEXTURE2D(NUMOS_LOWER_DEPTH)
        RW_TEXTURE2D(NUMOS_LOWER_TILE_OUTPUT)
        CONSTANT_BUFFER(NUMOS_LOWER_SKY)
      END_PARAMETER()
    };
    PREWARM_SHADER_PIPELINE(LowerCloudTilesShader);

    class HorizonAirShader : public ManagedShader {
      SHADER_SOURCE(HorizonAirShader, VK_SHADER_STAGE_COMPUTE_BIT, numos_horizon_air)
      BEGIN_PARAMETER()
        CONSTANT_BUFFER(SKY_VIEW_LUT_ATMOSPHERE_ARGS)
        TEXTURE2D(SKY_VIEW_LUT_TRANSMITTANCE_INPUT)
        TEXTURE2D(SKY_VIEW_LUT_MULTISCATTERING_INPUT)
        SAMPLER(SKY_VIEW_LUT_SAMPLER)
        RW_TEXTURE2D(SKY_VIEW_LUT_OUTPUT)
        TEXTURE2D(SKY_VIEW_LUT_STARLIGHT_LOW)
      END_PARAMETER()
    };

    class OutputBinder {
    public:
      OutputBinder(RtxContext& ctx, const NumosGpu* pGpu)
        : m_ctx(ctx)
        , m_pGpu(pGpu)
        , m_fallbackSampler(ctx.getResourceManager().getSampler(
            VK_FILTER_LINEAR, VK_SAMPLER_MIPMAP_MODE_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE)) { }

      void bindView(uint32_t slot, numos::GpuHandle handle) const {
        m_ctx.bindResourceView(slot, m_pGpu ? m_pGpu->getView(handle) : nullptr, nullptr);
      }

      void bindSampler(uint32_t slot, numos::GpuHandle handle) const {
        const Rc<DxvkSampler> sampler = m_pGpu ? m_pGpu->getSampler(handle) : nullptr;
        m_ctx.bindResourceSampler(slot, sampler != nullptr ? sampler : m_fallbackSampler);
      }

      void bindBuffer(uint32_t slot, numos::GpuHandle handle) const {
        const Rc<DxvkBuffer> buffer = m_pGpu ? m_pGpu->getBuffer(handle) : nullptr;
        m_ctx.bindResourceBuffer(slot, buffer != nullptr ? DxvkBufferSlice(buffer) : DxvkBufferSlice());
      }

    private:
      RtxContext& m_ctx;
      const NumosGpu* m_pGpu;
      Rc<DxvkSampler> m_fallbackSampler;
    };
  }

  struct RtxNumos::Impl {
    NumosGpu gpu;
    numos::Renderer renderer;
    std::unique_ptr<numos::Renderer> antipode;
    Resources::Resource lowerAir;
    float lastAuthoredTime = -1.f;
    uint32_t antipodeCutFrame = 0;

    Resources::Resource lowerTiles;

    void classifyLowerClouds(RtxContext& ctx, const Resources::RaytracingOutput& scene, const Rc<DxvkBuffer>& skyBuffer) {
      ScopedGpuProfileZone(&ctx, "Lower cloud visibility");
      const auto& depth = scene.m_downscaled.primaryLinearViewZ.view;
      const VkExtent3D extent = util::computeBlockCount(depth->imageInfo().extent,
        VkExtent3D { NUMOS_LOWER_TILE_PIXELS, NUMOS_LOWER_TILE_PIXELS, 1 });
      if (!lowerTiles.isValid() || lowerTiles.image->info().extent != extent) {
        Rc<DxvkContext> context = &ctx;
        lowerTiles = Resources::createImageResource(context, "NUMOS lower cloud tiles", extent, VK_FORMAT_R32_UINT);
      }
      ctx.clearColorImage(lowerTiles.image, VkClearColorValue {}, lowerTiles.view->imageSubresources());
      ctx.bindResourceBuffer(NUMOS_LOWER_FRAME, DxvkBufferSlice(ctx.getResourceManager().getConstantsBuffer()));
      ctx.bindResourceBuffer(NUMOS_LOWER_SKY, DxvkBufferSlice(skyBuffer, 0, sizeof(numos::AtmosphereArgs)));
      ctx.bindResourceView(NUMOS_LOWER_DEPTH, depth, nullptr);
      ctx.bindResourceView(NUMOS_LOWER_TILE_OUTPUT, lowerTiles.view, nullptr);
      ctx.bindShader(VK_SHADER_STAGE_COMPUTE_BIT, LowerCloudTilesShader::getShader());
      ctx.dispatch(extent.width, extent.height, 1);
      gpu.barrier();
      gpu.setLowerCloudTiles(lowerTiles.view);
    }

    void releaseHorizon() {
      if (!antipode) return;
      antipode->releaseGpuResources(gpu);
      antipode.reset();
      lowerAir.reset();
      lowerTiles.reset();
    }

    void bakeLowerAir(RtxContext& ctx, const numos::FrameOutputs& out, bool restoreStars) {
      if (!lowerAir.isValid()) {
        const VkExtent3D extent { out.args.skyViewLutWidth, out.args.skyViewLutHeight / 2, 1 };
        Rc<DxvkContext> dxvkCtx = &ctx;
        lowerAir = Resources::createImageResource(dxvkCtx, "NUMOS no-horizon air", extent, VK_FORMAT_R16G16B16A16_SFLOAT);
      }
      auto args = out.args;
      if (restoreStars)
        args.nightGlowInScatter = args.nightGlowInScatter + args.nightSkyIlluminance * numosMissingStarInScatter(args.nightSkyFlags, args.nightSkyGain);
      const auto slice = gpu.uploadConstants(&args, sizeof(args));
      const OutputBinder binder(ctx, &gpu);
      ctx.bindResourceBuffer(SKY_VIEW_LUT_ATMOSPHERE_ARGS, DxvkBufferSlice(gpu.getBuffer(slice.buffer), slice.offset, slice.size));
      binder.bindView(SKY_VIEW_LUT_TRANSMITTANCE_INPUT, out.transmittanceLut);
      binder.bindView(SKY_VIEW_LUT_MULTISCATTERING_INPUT, out.multiscatteringLut);
      binder.bindSampler(SKY_VIEW_LUT_SAMPLER, out.skyViewSampler);
      ctx.bindResourceView(SKY_VIEW_LUT_OUTPUT, lowerAir.view, nullptr);
      binder.bindView(SKY_VIEW_LUT_STARLIGHT_LOW, out.nightSkyStarlightLow);
      ctx.bindShader(VK_SHADER_STAGE_COMPUTE_BIT, HorizonAirShader::getShader());
      ctx.dispatch((args.skyViewLutWidth + 15) / 16, (args.skyViewLutHeight / 2 + 15) / 16, 1);
    }

    NumosWeather weather;
    NumosSkyRays rays;
    int rayQuality = 0;
    bool resetRays = false;
    std::vector<numos::LocalLight> localLights;
    numos::EmittedLight emittedLights[numos::kMaxMoons + 2];
    RtLight* lights[numos::kMaxMoons + 2] = {};
    float emittedRadianceScale = 1.0f;
    float previousDaylight = 1.0f;

    explicit Impl(DxvkDevice* pDevice)
      : gpu(pDevice, env::getDllDirectory() + "/numos/spirv") { }
  };

  RtxNumos::RtxNumos(DxvkDevice* device)
    : CommonDeviceObject(device) { }

  RtxNumos::~RtxNumos() {
    if (m_impl != nullptr) {
      for (RtLight* light : m_impl->lights) {
        if (light != nullptr) { light->markForGarbageCollection(); }
      }
      m_impl->gpu.endFrame();
      m_impl->releaseHorizon();
      m_impl->renderer.releaseGpuResources(m_impl->gpu);
    }
  }

  // Nothing is allocated until the sky mode first selects NUMOS.
  RtxNumos::Impl& RtxNumos::getImpl() {
    if (m_impl == nullptr) {
      NumosSettings::installLog();
      m_impl = std::make_unique<Impl>(device());
    }
    if (m_argsBuffer == nullptr) {
      DxvkBufferCreateInfo info;
      // The padding keeps writes partial, so DXVK updates the buffer in the command stream instead of renaming it.
      info.size = kNightArgsOffset + 256;
      info.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
      info.stages = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                    VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
      info.access = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_UNIFORM_READ_BIT;
      m_argsBuffer = device()->createBuffer(info, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                            DxvkMemoryStats::Category::RTXBuffer, "NUMOS AtmosphereArgs");
    }
    return *m_impl;
  }

  void RtxNumos::releaseResources(RtxContext& ctx) {
    if (m_argsBuffer == nullptr) {
      return;
    }
    Impl& impl = *m_impl;
    impl.gpu.unbindResources(ctx);
    ctx.unbindSkyResource(impl.lowerAir.image.ptr());
    ctx.unbindSkyResource(impl.lowerTiles.image.ptr());
    impl.releaseHorizon();
    // Restore the running clock and cloud drift across NUMOS's GPU reset.
    const auto simulation = impl.renderer.simulationState();
    impl.renderer.releaseGpuResources(impl.gpu);
    if (m_nightSkyLoaded) {
      impl.renderer.setSimulationState(simulation);
    }
    impl.gpu.releaseResources();
    impl.rays.releaseResources(ctx);
    ctx.unbindSkyResource(m_argsBuffer.ptr());
    m_argsBuffer = nullptr;
    m_rendering = false;
    m_hazeActive = false;
    m_postDepthDone = false;
    std::lock_guard lock(m_uiMutex);
    m_uiStatus.reset();
  }

  void RtxNumos::readUiStatus(NumosUiStatus& status) {
    std::lock_guard lock(m_uiMutex);
    if (m_uiStatus) { status = *m_uiStatus; }
    m_uiRequested.store(true, std::memory_order_relaxed);
  }

  bool RtxNumos::enabled() const {
    return device()->getCommon()->skyMode() == SkyMode::Enhanced;
  }

  bool RtxNumos::writesUpscalerBiasMask() const {
    // Ray Reconstruction takes no mask.
    return m_rendering && !RtxOptions::isRayReconstructionEnabled() &&
           (RtxOptions::isDLSSEnabled() || RtxOptions::isXeSSEnabled());
  }

  void RtxNumos::prewarmShaders() {
    if (!enabled() || m_shadersPrewarmed) {
      return;
    }

    m_shadersPrewarmed = true;

    Impl& impl = getImpl();
    impl.gpu.prewarmShaders(getCloudRenderPass(NumosSettings::resolved()), RtxAtmosphere::noHorizon());
    m_shaderLoadFailed = !impl.gpu.areShadersValid();
    if (!m_shaderLoadFailed) {
      compositeShader();
    }
  }

  void RtxNumos::loadNightSky() {
    if (m_nightSkyLoaded) {
      return;
    }
    m_nightSkyLoaded = true;

    const std::string directory = env::getDllDirectory() + "/numos/nightsky/";
    const std::vector<uint8_t> stars = readFile(directory + "stars.bin");
    const std::vector<uint8_t> milkyWay = readFile(directory + "milkyway.bin");
    const std::vector<uint8_t> starlightLow = readFile(directory + "starlight_low.bin");
    const std::vector<uint8_t> moon = readFile(directory + "moon.bin");
    if (stars.empty() || milkyWay.empty() || starlightLow.empty() || moon.empty()) {
      Logger::warn(str::format("[NUMOS] Night sky data is missing from ", directory,
                               ". The sky has no stars or a plain moon until the whole numos folder is installed."));
    }

    // NUMOS copies the data and streams it to the GPU over the next frames.
    numos::NightSkyAssets assets;
    assets.stars = stars.data();
    assets.starsSize = stars.size();
    assets.milkyWay = milkyWay.data();
    assets.milkyWaySize = milkyWay.size();
    assets.starlightLow = starlightLow.data();
    assets.starlightLowSize = starlightLow.size();
    assets.moon = moon.data();
    assets.moonSize = moon.size();
    m_impl->renderer.setNightSkyAssets(assets);
  }

  void RtxNumos::gatherLocalLights(RtxContext& ctx) {
    Impl& impl = *m_impl;
    impl.localLights.clear();
    if (!m_hazeActive) {
      return;
    }

    for (const RtLight* pLight : ctx.getSceneManager().getLightManager().getLinearizedLights()) {
      // NUMOS's own lightning light already glows in the haze.
      if (std::find(std::begin(impl.lights), std::end(impl.lights), pLight) != std::end(impl.lights)) {
        continue;
      }

      numos::LocalLight local;
      const RtLightShaping* pShaping = nullptr;
      switch (pLight->getType()) {
      case RtLightType::Sphere: {
        const RtSphereLight& sphere = pLight->getSphereLight();
        local.type = numos::LocalLight::Type::Sphere;
        local.position = toNumos(sphere.getPosition());
        local.radiance = toNumos(sphere.getRadiance() * sphere.getVolumetricRadianceScale());
        local.radius = sphere.getRadius();
        pShaping = &sphere.getShaping();
        break;
      }
      case RtLightType::Rect: {
        const RtRectLight& rect = pLight->getRectLight();
        local.type = numos::LocalLight::Type::Rect;
        local.position = toNumos(rect.getPosition());
        local.radiance = toNumos(rect.getRadiance() * rect.getVolumetricRadianceScale());
        const Vector2 dimensions = rect.getDimensions();
        local.dimensions = numos::Vector2(dimensions.x, dimensions.y);
        pShaping = &rect.getShaping();
        break;
      }
      case RtLightType::Disk: {
        const RtDiskLight& disk = pLight->getDiskLight();
        local.type = numos::LocalLight::Type::Disk;
        local.position = toNumos(disk.getPosition());
        local.radiance = toNumos(disk.getRadiance() * disk.getVolumetricRadianceScale());
        const Vector2 halfDimensions = disk.getHalfDimensions();
        local.dimensions = numos::Vector2(halfDimensions.x, halfDimensions.y);
        pShaping = &disk.getShaping();
        break;
      }
      case RtLightType::Cylinder: {
        const RtCylinderLight& cylinder = pLight->getCylinderLight();
        local.type = numos::LocalLight::Type::Cylinder;
        local.position = toNumos(cylinder.getPosition());
        local.radiance = toNumos(cylinder.getRadiance() * cylinder.getVolumetricRadianceScale());
        local.radius = cylinder.getRadius();
        local.axisLength = cylinder.getAxisLength();
        break;
      }
      default:
        // NUMOS lights the air with its own sun and sky, so distant lights are left out.
        continue;
      }

      if (pShaping != nullptr && pShaping->getEnabled()) {
        local.shaped = true;
        local.shapingDirection = toNumos(pShaping->getDirection());
        local.cosConeAngle = pShaping->getCosConeAngle();
        local.coneSoftness = pShaping->getConeSoftness();
        local.focusExponent = pShaping->getFocusExponent();
      }
      impl.localLights.push_back(local);
    }
  }

  void RtxNumos::updateLights(RtxContext& ctx) {
    if (m_impl == nullptr) {
      return;
    }

    Impl& impl = *m_impl;
    SceneManager& sceneManager = ctx.getSceneManager();
    LightManager& lightManager = sceneManager.getLightManager();
    const bool hasSky = m_rendering && replacesGameSky();
    const float inverseScale = 1.0f / impl.emittedRadianceScale;
    bool lightsChanged = false;

    for (uint32_t i = 0; i < std::size(impl.lights); ++i) {
      const numos::EmittedLight& emitted = impl.emittedLights[i];
      RtLight*& pSlot = impl.lights[i];

      std::optional<RtLight> light;
      if (hasSky && emitted.active) {
        const Vector3 radiance(std::max(emitted.radiance.x * inverseScale, 0.0f),
                               std::max(emitted.radiance.y * inverseScale, 0.0f),
                               std::max(emitted.radiance.z * inverseScale, 0.0f));
        if (emitted.type == numos::EmittedLight::Type::Distant) {
          const float halfAngle = std::max(emitted.halfAngle, kMinDistantHalfAngle);
          if (auto distant = RtDistantLight::tryCreate(toRemix(emitted.direction), halfAngle, radiance)) {
            light.emplace(*distant);
          }
        } else if (auto sphere = RtSphereLight::tryCreate(toRemix(emitted.position), radiance, emitted.radius, RtLightShaping())) {
          light.emplace(*sphere);
        }
      }

      if (!light) {
        if (pSlot != nullptr) {
          pSlot->markForGarbageCollection();
          pSlot = nullptr;
          lightsChanged = true;
        }
        continue;
      }

      light->isDynamic = true;
      light->atmosphereCloudShadowed = emitted.cloudShadowed;
      if (pSlot == nullptr) {
        pSlot = lightManager.createExternallyTrackedLight(*light);
      } else {
        lightManager.updateExternallyTrackedLight(pSlot, *light);
      }
      lightsChanged = true;
    }

    // The GPU resident scene skips the scene's garbage collection.
    if (lightsChanged && SceneManager::gpuResidentScene()) {
      lightManager.garbageCollection(sceneManager.getCamera());
    }
  }

  void RtxNumos::beginFrame(RtxContext& ctx, RaytraceArgs& constants) {
    constants.skyProviderActive = false;
    constants.skyRadianceUnscale = 1.0f;

    // VR can change between resource allocation and constant setup. Never dispatch into a missing foreground target.
    const bool selected = constants.skyMode == static_cast<uint32_t>(SkyMode::Enhanced) &&
      ctx.getResourceManager().getRaytracingOutput().m_skyForeground.isValid();
    if (!selected && m_impl && !RtxAtmosphere::releaseInactiveSky()) {
      m_impl->releaseHorizon();
    }
    if (!selected && !m_rendering) {
      return;
    }

    const bool firstFrame = !m_rendering;
    m_rendering = false;
    m_hazeActive = false;
    m_postDepthDone = false;
    if (!selected) {
      ctx.bindResourceView(COMPOSITE_SKY_LOWER_AIR, nullptr, nullptr);
      ctx.bindResourceView(COMPOSITE_SKY_ANTIPODE_CLOUD, nullptr, nullptr);
      ctx.bindResourceView(COMPOSITE_SKY_ANTIPODE_DEPTH, nullptr, nullptr);
      // These composite slots have no consumer in the other sky modes. Drop their
      // references so switching away cannot retain a second set of night textures.
      ctx.bindResourceView(COMPOSITE_SKY_NIGHT_STARS, nullptr, nullptr);
      ctx.bindResourceView(COMPOSITE_SKY_NIGHT_GALAXY, nullptr, nullptr);
      ctx.bindResourceView(COMPOSITE_SKY_NIGHT_NEBULA, nullptr, nullptr);
      ctx.bindResourceView(COMPOSITE_SKY_NIGHT_CONSTELLATIONS, nullptr, nullptr);
      if (constants.skyMode == static_cast<uint32_t>(SkyMode::SkyboxRasterization)) {
        ctx.getCommonObjects()->metaAtmosphere().releaseNightImage();
      }
      m_impl->gpu.endFrame();
      return;
    }

    prewarmShaders();
    Impl& impl = getImpl();
    const bool publishUi = m_uiRequested.exchange(false, std::memory_order_relaxed);
    m_shaderLoadFailed = !impl.gpu.areShadersValid();
    if (m_shaderLoadFailed) {
      if (publishUi) {
        std::lock_guard lock(m_uiMutex);
        if (!m_uiStatus) m_uiStatus = std::make_unique<NumosUiStatus>();
        m_uiStatus->shaderFailure = true;
        m_uiStatus->ready = false;
      }
      ONCE(Logger::err("[NUMOS] The shaders did not load, so the sky falls back to the game's sky."));
      return;
    }

    Rc<DxvkContext> dxvkCtx = &ctx;
    ScopedGpuProfileZone(&ctx, "NUMOS Sky");

    loadNightSky();

    // The weather reaches NUMOS inside the settings, so FrameInputs::weather stays null.
    const numos::Settings base = NumosSettings::resolved();
    const float dt = GlobalTime::get().deltaTime();
    numos::Settings settings = impl.weather.update(base, dt);
    const bool imageNight = nightSkyImage();
    // The source choice owns the effective catalogue flag, including on the first
    // frame with an older config. NUMOS also uses it for the blurred sky-LUT image.
    settings.nightSkyStars = !imageNight;
    const float weatherVisibility = settings.fogVisibilityMeters;
    const bool weatherHaze = settings.aerialPerspective;

    SceneManager& sceneManager = ctx.getSceneManager();
    m_hostSkyOverride = constants.skyHostOverride != 0;

    const auto& remixFog = ctx.getCommonObjects()->metaGlobalVolumetrics();
    if (remixFog.numosPolicy().exclusiveRemix()) {
      settings.aerialPerspective = false;
      // The cloud composite applies the height fog by itself, so the fog has to be cleared separately.
      settings.fogVisibilityMeters = 0.0f;
    }
    // The haze assumes air between the camera and the surfaces, so a camera inside a medium gets none.
    m_hazeActive = settings.aerialPerspective && !m_hostSkyOverride &&
                   constants.startInMediumMaterialIndex == SURFACE_INDEX_INVALID;
    const float authoredSunIntensity = settings.sunIntensity;
    const auto eclipse = applyNumosSolarEclipse(settings, impl.renderer, dt, RtxAtmosphere::eclipseEnable(),
                                                RtxAtmosphere::eclipseTotalityLight());
    impl.renderer.setSettings(settings);

    impl.gpu.beginFrame(dxvkCtx, !settings.nightSkyStars);

    const uint32_t deviceFrame = ctx.getDevice()->getCurrentFrameId();
    const CameraManager& cameraManager = sceneManager.getCameraManager();
    const RtCamera& camera = sceneManager.getCamera();
    Resources& resources = ctx.getResourceManager();

    numos::FrameInputs inputs;
    inputs.frameIndex = m_frameIndex;
    inputs.deltaSeconds = dt;
    const bool eclipseCut = std::min(eclipse.daylight, impl.previousDaylight) * 2.f < std::max(eclipse.daylight, impl.previousDaylight);
    impl.previousDaylight = eclipse.daylight;
    inputs.cameraCut = firstFrame || eclipseCut || remixFog.numosPolicyChanged() || cameraManager.getLastCameraCutFrameId() + 1u >= deviceFrame;
    if (inputs.cameraCut) {
      m_lastCameraCutFrame = m_frameIndex;
    }
    inputs.lastCameraCutFrame = m_lastCameraCutFrame;
    inputs.worldChanged = firstFrame || worldChangeCount() != m_lastWorldChangeCount;
    m_lastWorldChangeCount = worldChangeCount();
    impl.rayQuality = settings.qualityLevel;
    impl.resetRays = inputs.cameraCut || inputs.worldChanged;

    Camera shaderCamera = camera.getShaderConstants(/*freecam=*/true);
    {
      // NUMOS's temporal filters need the previous projection with this frame's jitter, as numos::makeCamera builds it.
      // Remix's constants hold the previous frame's jitter there, which would shift the history every frame.
      const Matrix4d jitter = camera.getViewToProjectionJittered() - camera.getViewToProjection();
      const Matrix4d prevViewToProjectionJittered = camera.getPreviousViewToProjection() + jitter;
      const Matrix4d& prevWorldToView = camera.getPreviousWorldToView(/*freecam=*/true);
      shaderCamera.prevWorldToProjectionJittered = prevViewToProjectionJittered * prevWorldToView;
      shaderCamera.prevProjectionToViewJittered = inverse(prevViewToProjectionJittered);
      shaderCamera.projectionToPrevProjectionJittered = prevViewToProjectionJittered * prevWorldToView
        * camera.getViewToWorld(/*freecam=*/true) * camera.getProjectionToViewJittered();
    }
    std::memcpy(&inputs.camera, &shaderCamera, sizeof(numos::Camera));
    std::memcpy(inputs.viewToWorld, &inputs.camera.viewToWorld, sizeof(inputs.viewToWorld));
    std::memcpy(inputs.projectionToView, &inputs.camera.projectionToView, sizeof(inputs.projectionToView));
    inputs.cameraPosition = toNumos(camera.getPosition(/*freecam=*/true));
    inputs.cameraPositionGame = toNumos(camera.getPosition(/*freecam=*/false));
    inputs.cameraForward = toNumos(normalize(camera.getDirection(/*freecam=*/true)));

    inputs.zUp = RtxOptions::zUp();
    inputs.hostUnitsPerMeter = RtxOptions::getMeterToWorldUnitScale();
    inputs.hasWorldOrigin = false;

    const VkExtent3D& renderExtent = resources.getDownscaleDimensions();
    inputs.renderWidth = renderExtent.width;
    inputs.renderHeight = renderExtent.height;
    const VkExtent3D& outputExtent = resources.getTargetDimensions();
    inputs.outputWidth = outputExtent.width;
    inputs.outputHeight = outputExtent.height;

    inputs.opaqueTlas = impl.gpu.setExternalAccel(resources.getTLAS(Tlas::Opaque).accelStructure);
    inputs.blueNoise = impl.gpu.setExternalView(kBlueNoiseView, resources.getBlueNoiseTexture(dxvkCtx));

    gatherLocalLights(ctx);
    inputs.localLights = impl.localLights.data();
    inputs.localLightCount = static_cast<uint32_t>(impl.localLights.size());
    inputs.hostSkyOverride = m_hostSkyOverride;
    inputs.volumetricsHandoffWorldUnits = constants.volumeArgs.enable == NUMOS_VOLUME_BOUNDED
      ? constants.volumeArgs.froxelMaxDistance : 0.f;
    inputs.hostLocalLightInjection = false;
    inputs.debugViewActive = ctx.getCommonObjects()->metaDebugView().getDebugViewIndex() != DEBUG_VIEW_DISABLED;

    const bool noHorizon = RtxAtmosphere::noHorizon() && !m_hostSkyOverride;
    auto before = impl.renderer.simulationState();
    if (impl.lastAuthoredTime != settings.timeOfDayHours) before.timeOfDayHours = settings.timeOfDayHours;
    impl.lastAuthoredTime = settings.timeOfDayHours;
    impl.renderer.beginFrame(impl.gpu, inputs);
    ++m_frameIndex;

    const numos::FrameOutputs& out = impl.renderer.outputs();
    if (noHorizon) {
      const bool first = !impl.antipode;
      if (first) impl.antipode = std::make_unique<numos::Renderer>();
      if (first || impl.gpu.bakedSkyView()) impl.bakeLowerAir(ctx, out, imageNight);
      numos::FrameInputs opposite = inputs;
      setNumosAntipodeCamera(opposite, shaderCamera);
      opposite.cameraCut = first || inputs.cameraCut;
      if (opposite.cameraCut) impl.antipodeCutFrame = inputs.frameIndex;
      opposite.lastCameraCutFrame = impl.antipodeCutFrame;
      impl.antipode->setSettings(numosAntipodeSettings(settings, out.groundLevelWorldUnits));
      impl.antipode->setSimulationState(before);
      impl.antipode->beginFrame(impl.gpu, opposite);
    } else {
      impl.releaseHorizon();
    }
    if (publishUi) {
      std::lock_guard lock(m_uiMutex);
      if (!m_uiStatus) m_uiStatus = std::make_unique<NumosUiStatus>();
      auto& ui = *m_uiStatus;
      ui.base = base;
      ui.shown = settings;
      ui.shown.sunIntensity = authoredSunIntensity; // eclipse attenuation is not a weather override
      ui.shown.fogVisibilityMeters = weatherVisibility;
      ui.shown.aerialPerspective = weatherHaze;
      ui.preset = impl.weather.target();
      ui.unitsPerMeter = settings.unitsPerMeter > 0.f ? settings.unitsPerMeter : inputs.hostUnitsPerMeter;
      ui.viewerHeight = inputs.zUp ? inputs.cameraPositionGame.z : inputs.cameraPositionGame.y;
      ui.groundLevel = out.groundLevelWorldUnits;
      ui.measuredGround = out.groundLevelMeasured;
      ui.cloudMarchStride = out.cloudMarchStride;
      ui.nightGain = out.nightGain;
      ui.starGain = out.starGain;
      ui.moonlightGain = out.moonlightGain;
      ui.moonDiscGain = out.moonDiscGain;
      ui.shaderFailure = false;
      ui.ready = true;
    }
    auto night = prepareNumosNight(ctx, imageNight, out, eclipse);
    const Vector3 groundColor = RtxNumos::groundColor();
    night.groundAlbedo = numosGroundAlbedo(vec3(groundColor.x, groundColor.y, groundColor.z));
    if (noHorizon) night.flags |= kNumosNoHorizon;
    else if (m_hazeActive && out.args.apFroxelSizeX > 0u) night.flags |= kNumosFiniteGround;
    ctx.writeToBuffer(m_argsBuffer, kNightArgsOffset, sizeof(night), &night);
    ctx.writeToBuffer(m_argsBuffer, 0, sizeof(numos::AtmosphereArgs), &out.args);

    impl.emittedRadianceScale = out.radianceScale > 0.0f ? out.radianceScale : 1.0f;
    std::copy(std::begin(out.lights), std::end(out.lights), std::begin(impl.emittedLights));

    constants.skyRadianceUnscale = 1.0f / impl.emittedRadianceScale;
    constants.skyProviderActive = true;
    m_rendering = true;
  }

  void RtxNumos::dispatchPostDepth(RtxContext& ctx, const Resources::RaytracingOutput& rtOutput) {
    if (!m_rendering) {
      return;
    }

    ScopedGpuProfileZone(&ctx, "NUMOS Clouds");

    Impl& impl = *m_impl;
    const numos::GpuHandle linearViewZ = impl.gpu.setExternalView(kLinearViewZView, rtOutput.m_downscaled.primaryLinearViewZ.view);
    impl.renderer.dispatchPostDepth(impl.gpu, linearViewZ, rtOutput.m_raytraceArgs.primaryDirectMissLinearViewZ);
    // Zero is a miss even for a pixel covered by real geometry in the main view.
    if (impl.antipode) {
      const auto cloud = impl.gpu.getView(impl.antipode->outputs().cloudRender);
      if (cloud != nullptr && cloud->imageInfo().extent == rtOutput.m_downscaled.primaryLinearViewZ.image->info().extent &&
          !rtOutput.m_raytraceArgs.debugView) {
        impl.classifyLowerClouds(ctx, rtOutput, m_argsBuffer);
      }
      impl.antipode->dispatchPostDepth(impl.gpu, linearViewZ, 0.f);
      impl.gpu.setLowerCloudTiles(nullptr);
    }
    m_postDepthDone = true;

    // NUMOS updates its args after the cloud pass, and the composite reads those.
    ctx.writeToBuffer(m_argsBuffer, 0, sizeof(numos::AtmosphereArgs), &impl.renderer.outputs().args);
    const bool airCamera = rtOutput.m_raytraceArgs.startInMediumMaterialIndex == SURFACE_INDEX_INVALID;
    impl.rays.dispatch(ctx, rtOutput, impl.renderer.outputs(), impl.gpu, m_argsBuffer, impl.rayQuality,
                       airCamera && !m_hostSkyOverride, m_hazeActive, impl.resetRays);
    impl.gpu.endFrame();
  }

  void RtxNumos::bindCommonResources(RtxContext& ctx) {
    if (!m_rendering && !m_commonResourcesBound) {
      return;
    }
    m_commonResourcesBound = m_rendering;

    static const numos::FrameOutputs kNoOutputs {};
    const numos::FrameOutputs& out = m_rendering ? m_impl->renderer.outputs() : kNoOutputs;
    const OutputBinder binder(ctx, m_rendering ? &m_impl->gpu : nullptr);

    ctx.bindResourceBuffer(BINDING_SKY_ARGS,
                           m_rendering ? DxvkBufferSlice(m_argsBuffer, 0, sizeof(numos::AtmosphereArgs)) : DxvkBufferSlice());
    ctx.bindResourceBuffer(BINDING_SKY_NIGHT_CONTROLS, m_rendering
      ? DxvkBufferSlice(m_argsBuffer, kNightArgsOffset, sizeof(NumosNightArgs)) : DxvkBufferSlice());
    if (m_rendering) {
      ctx.getCommonObjects()->metaAtmosphere().bindNightImage(ctx, BINDING_ATMOSPHERE_STAR_MAP,
        BINDING_ATMOSPHERE_STAR_MAP_GALAXY, BINDING_ATMOSPHERE_STAR_MAP_NEBULA,
        BINDING_ATMOSPHERE_STAR_MAP_CONSTELLATIONS, BINDING_ATMOSPHERE_SKY_VIEW_SAMPLER);
    }
    binder.bindView(BINDING_SKY_TRANSMITTANCE_LUT, out.transmittanceLut);
    binder.bindView(BINDING_SKY_MULTISCATTERING_LUT, out.multiscatteringLut);
    binder.bindView(BINDING_SKY_VIEW_LUT, out.skyViewLut);
    ctx.bindResourceView(BINDING_SKY_LOWER_AIR, m_rendering ? m_impl->lowerAir.view : nullptr, nullptr);
    // The far field is already baked before PSR. Bind the same pair the composite reads.
    binder.bindView(BINDING_SKY_FAR_SCATTER, out.apFarScatter);
    binder.bindView(BINDING_SKY_FAR_TRANSMITTANCE, out.apFarTransmittance);
    binder.bindSampler(BINDING_SKY_VIEW_SAMPLER, out.skyViewSampler);
    binder.bindView(BINDING_SKY_CLOUD_TRANSMITTANCE_LUT, out.cloudSkyTransmittanceLut);
    binder.bindView(BINDING_SKY_CLOUD_SHADOW_MAP, out.cloudShadowMap);
    binder.bindSampler(BINDING_SKY_CLOUD_NOISE_SAMPLER, out.cloudNoiseSampler);
    binder.bindView(BINDING_SKY_CLOUD_SECONDARY_LUT, out.cloudSecondaryLut);
    binder.bindBuffer(BINDING_SKY_STAR_CELLS, out.nightSkyStarCells);
    binder.bindBuffer(BINDING_SKY_STARS, out.nightSkyStars);
    binder.bindBuffer(BINDING_SKY_MILKY_WAY, out.nightSkyMilkyWay);
    binder.bindView(BINDING_SKY_STARLIGHT_LOW, out.nightSkyStarlightLow);
    binder.bindView(BINDING_SKY_MOON, out.nightSkyMoon);
  }

  Rc<DxvkShader> RtxNumos::compositeShader() {
    return CompositeSkyProviderShader::getShader();
  }

  void RtxNumos::bindCompositeResources(RtxContext& ctx, const Resources::RaytracingOutput& rtOutput, CompositeArgs& args) {
    if (!m_rendering) {
      return;
    }

    const numos::FrameOutputs& out = m_impl->renderer.outputs();
    const NumosGpu& gpu = m_impl->gpu;

    args.skyProviderActive = true;
    m_impl->rays.bindComposite(ctx);
    ctx.bindResourceBuffer(COMPOSITE_SKY_NIGHT_CONTROLS, DxvkBufferSlice(m_argsBuffer, kNightArgsOffset, sizeof(NumosNightArgs)));
    ctx.getCommonObjects()->metaAtmosphere().bindNightImage(ctx, COMPOSITE_SKY_NIGHT_STARS, COMPOSITE_SKY_NIGHT_GALAXY,
      COMPOSITE_SKY_NIGHT_NEBULA, COMPOSITE_SKY_NIGHT_CONSTELLATIONS, COMPOSITE_SKY_NIGHT_SAMPLER);
    args.skyRadianceScale = out.radianceScale > 0.0f ? out.radianceScale : 1.0f;
    args.skyHostOverride = m_hostSkyOverride;
    args.skyHazeActive = m_hazeActive;
    args.skyCloudsValid = m_postDepthDone && out.args.cloudRenderRTEnable &&
                          gpu.getView(out.cloudRender) != nullptr && gpu.getView(out.cloudDepth) != nullptr;
    if (args.skyCloudsValid && m_impl->antipode) {
      const auto& opposite = m_impl->antipode->outputs();
      args.skyAntipodeCloudScale = args.skyRadianceScale / std::max(opposite.radianceScale, 1e-12f);
      if (gpu.getView(opposite.cloudRender) != nullptr && gpu.getView(opposite.cloudDepth) != nullptr)
        args.skyCloudsValid |= 2u;
    }
    args.cloudMotionVectors = cloudMotionVectors();
    args.cloudMotionVectorCoverage = cloudMotionVectorCoverage();
    args.skyWriteBiasMask = writesUpscalerBiasMask();

    args.skyMissDepth = ctx.getSceneManager().getGlobals().clearColorDepth;
    // The unordered emissive mask stays only where DLSS's anti-ghost option asks for it.
    args.skyBiasMaskKeepUnorderedEmissive =
      RtxOptions::isDLSSEnabled() && ctx.getCommonObjects()->metaDLSS().isBiasCurrentColorEnabled();

    ctx.bindResourceView(COMPOSITE_SKY_FOREGROUND_INPUT, rtOutput.m_skyForeground.view, nullptr);
    ctx.bindResourceView(COMPOSITE_SKY_SECONDARY_HIT_DISTANCE_INPUT, rtOutput.m_downscaled.secondaryHitDistance.view, nullptr);
    ctx.bindResourceView(COMPOSITE_SKY_BIAS_MASK_INPUT_OUTPUT, args.skyWriteBiasMask
      ? rtOutput.m_downscaled.sharedBiasCurrentColorMask.view(Resources::AccessType::ReadWrite)
      : nullptr, nullptr);
    ctx.bindResourceView(COMPOSITE_SKY_DEPTH_INPUT_OUTPUT, rtOutput.m_downscaled.primaryDepth.view, nullptr);
    ctx.bindResourceView(COMPOSITE_SKY_MOTION_VECTOR_INPUT_OUTPUT, rtOutput.m_downscaled.primaryScreenSpaceMotionVector.view, nullptr);
    ctx.bindResourceView(COMPOSITE_SKY_DEPTH_DLSSRR_INPUT_OUTPUT, args.useRayReconstruction
      ? rtOutput.m_downscaled.primaryDepthDLSSRR.view(Resources::AccessType::ReadWrite)
      : nullptr, nullptr);
    ctx.bindResourceView(COMPOSITE_SKY_MOTION_VECTOR_DLSSRR_INPUT_OUTPUT, args.useRayReconstruction
      ? rtOutput.m_downscaled.primaryScreenSpaceMotionVectorDLSSRR.view
      : nullptr, nullptr);

    const OutputBinder binder(ctx, &gpu);
    ctx.bindResourceBuffer(COMPOSITE_SKY_ARGS_INPUT, DxvkBufferSlice(m_argsBuffer, 0, sizeof(numos::AtmosphereArgs)));
    binder.bindView(COMPOSITE_SKY_CLOUD_RENDER_INPUT, out.cloudRender);
    binder.bindView(COMPOSITE_SKY_CLOUD_DEPTH_INPUT, out.cloudDepth);
    binder.bindView(COMPOSITE_SKY_HAZE_NEAR_SCATTER_INPUT, out.apNearScatter);
    binder.bindView(COMPOSITE_SKY_HAZE_FAR_SCATTER_INPUT, out.apFarScatter);
    binder.bindView(COMPOSITE_SKY_HAZE_FAR_TRANSMITTANCE_INPUT, out.apFarTransmittance);
    binder.bindView(COMPOSITE_SKY_HAZE_FROXEL_AUX_INPUT, out.apFroxelAux);
    binder.bindBuffer(COMPOSITE_SKY_HAZE_LIGHTS_INPUT, out.apLights);
    binder.bindBuffer(COMPOSITE_SKY_HAZE_LIGHT_CLUSTERS_INPUT, out.apLightClusters);
    binder.bindSampler(COMPOSITE_SKY_HAZE_SAMPLER_INPUT, out.linearClampSampler);
    binder.bindView(COMPOSITE_SKY_TRANSMITTANCE_LUT_INPUT, out.transmittanceLut);
    binder.bindView(COMPOSITE_SKY_MULTISCATTERING_LUT_INPUT, out.multiscatteringLut);
    binder.bindView(COMPOSITE_SKY_VIEW_LUT_INPUT, out.skyViewLut);
    ctx.bindResourceView(COMPOSITE_SKY_LOWER_AIR, m_impl->lowerAir.view, nullptr);
    binder.bindView(COMPOSITE_SKY_ANTIPODE_CLOUD, m_impl->antipode ? m_impl->antipode->outputs().cloudRender : 0);
    binder.bindView(COMPOSITE_SKY_ANTIPODE_DEPTH, m_impl->antipode ? m_impl->antipode->outputs().cloudDepth : 0);
    binder.bindSampler(COMPOSITE_SKY_VIEW_SAMPLER_INPUT, out.skyViewSampler);
    binder.bindView(COMPOSITE_SKY_CLOUD_TRANSMITTANCE_LUT_INPUT, out.cloudSkyTransmittanceLut);
    binder.bindView(COMPOSITE_SKY_CLOUD_SHADOW_MAP_INPUT, out.cloudShadowMap);
    binder.bindSampler(COMPOSITE_SKY_CLOUD_NOISE_SAMPLER_INPUT, out.cloudNoiseSampler);
    binder.bindView(COMPOSITE_SKY_CLOUD_SECONDARY_LUT_INPUT, out.cloudSecondaryLut);
    binder.bindBuffer(COMPOSITE_SKY_STAR_CELLS_INPUT, out.nightSkyStarCells);
    binder.bindBuffer(COMPOSITE_SKY_STARS_INPUT, out.nightSkyStars);
    binder.bindBuffer(COMPOSITE_SKY_MILKY_WAY_INPUT, out.nightSkyMilkyWay);
    binder.bindView(COMPOSITE_SKY_STARLIGHT_LOW_INPUT, out.nightSkyStarlightLow);
    binder.bindView(COMPOSITE_SKY_MOON_INPUT, out.nightSkyMoon);
  }

}
