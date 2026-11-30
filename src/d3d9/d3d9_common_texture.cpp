#include "d3d9_common_texture.h"
// NV-DXVK start: Defer clears of unbacked game attachments.
#include "d3d9_initializer.h"
#include "d3d9_recorded_clear.h"
// NV-DXVK end

#include "d3d9_util.h"
#include "d3d9_device.h"
#include "d3d9_texture.h"
#include "d3d9_texture_hash.h"
// NV-DXVK start: Game render target use census.
#include "rtx_fork_render_target_options.h"
// NV-DXVK end
#include <d3d9types.h>

#include "../util/util_shared_res.h"

#include <algorithm>
#include <iostream>
#include <sstream>
#include "../dxvk/imgui/dxvk_imgui.h"

#include <charconv>

namespace dxvk {
  // NV-DXVK start: On-demand game render target backing.
  struct D3D9CommonTexture::DeferredTarget : ImGUI::RenderTargetPreview {
    DeferredTarget(D3D9CommonTexture* pOwner, const DxvkImageCreateInfo& info)
    : imageInfo(info), pTexture(pOwner),
      descriptorHash(pOwner->IsRenderTarget() ? pOwner->Desc()->CalculateHash() : kEmptyHash) {
      // The tagging catalog can retain the descriptor after the D3D9 object is gone.
      if (info.viewFormatCount) {
        std::copy_n(info.viewFormats, info.viewFormatCount, viewFormats.begin());
        imageInfo.viewFormats = viewFormats.data();
      }
    }

    const DxvkImageCreateInfo& info() const override { return imageInfo; }

    Rc<DxvkImageView> view() override {
      std::lock_guard lock(mutex);
      if (pTexture && pTexture->IsTargetPending()) {
        pTexture->TryMaterializeTarget();
      }
      return preview;
    }

    D3D9RecordedClears clears;
    DxvkImageCreateInfo imageInfo;
    std::array<VkFormat, 2> viewFormats = {};
    D3D9CommonTexture* pTexture;
    const XXH64_hash_t descriptorHash;
    Rc<DxvkImageView> preview;
    std::recursive_mutex mutex;
    std::once_flag interopReady;
    bool registeredPreview = false;
  };

  namespace {
    XXH64_hash_t reserveRenderTargetHash(const VkExtent3D& extent) {
      // Existing replacements depend on the process-wide creation ordinal, including never-used targets.
      static std::atomic<uint32_t> nextOrdinal { 0 };
      const uint32_t ordinal = nextOrdinal.fetch_add(1, std::memory_order_relaxed);
      return XXH3_64bits_withSeed(&ordinal, sizeof(ordinal), XXH3_64bits(&extent, sizeof(extent)));
    }
  }
  // NV-DXVK end

  D3D9CommonTexture::D3D9CommonTexture(
          D3D9DeviceEx*             pDevice,
    const D3D9_COMMON_TEXTURE_DESC* pDesc,
          D3DRESOURCETYPE           ResourceType,
  // NV-DXVK start: On-demand game render target backing.
          HANDLE*                   pSharedHandle,
          D3D9TargetBacking         backing)
  // NV-DXVK end
    : m_device(pDevice), m_desc(*pDesc), m_type(ResourceType) {
    if (m_desc.Format == D3D9Format::Unknown)
      m_desc.Format = (m_desc.Usage & D3DUSAGE_DEPTHSTENCIL)
                    ? D3D9Format::D32
                    : D3D9Format::X8R8G8B8;

    for (uint32_t i = 0; i < m_dirtyBoxes.size(); i++) {
      AddDirtyBox(nullptr, i);
    }

    if (m_desc.Pool != D3DPOOL_DEFAULT) {
      const uint32_t subresources = CountSubresources();
      for (uint32_t i = 0; i < subresources; i++) {
        SetNeedsUpload(i, true);
      }
      if (pSharedHandle) {
        throw DxvkError("D3D9: Incompatible pool type for texture sharing.");
      }
    }

    m_mapping = pDevice->LookupFormat(m_desc.Format);

    m_mapMode        = DetermineMapMode();
    m_shadow         = DetermineShadowState();
    m_supportsFetch4 = DetermineFetch4Compatibility();

    // NV-DXVK start: On-demand game render target backing.
    if (canDeferGameTarget(backing, m_type, m_desc.Pool, m_desc.Usage, m_desc.IsBackBuffer, pSharedHandle != nullptr) &&
        m_mapMode == D3D9_COMMON_TEXTURE_MAP_MODE_BACKED && m_mapping.FormatColor != VK_FORMAT_UNDEFINED &&
        m_mapping.ConversionFormatInfo.FormatType == D3D9ConversionFormat_None &&
        !m_device->GetOptions()->memoryTrackTest && !RtxOptions::keepTexturesForTagging() &&
        D3D9RenderTargetOptions::deferGameRenderTargetMemory()) {
      try {
        m_deferredTarget = std::make_shared<DeferredTarget>(this, GetPrimaryImageInfo(m_type, false, nullptr));
      } catch (const std::bad_alloc&) {
        throw DxvkError("D3D9: Out of memory creating a render target descriptor");
      }
      if (IsRenderTarget()) {
        m_stableHash.store(reserveRenderTargetHash(m_deferredTarget->imageInfo.extent), std::memory_order_relaxed);
      }
      m_targetPending.store(true, std::memory_order_relaxed);
    }
    // NV-DXVK end

    // NV-DXVK start: keep the existing CPU backing; allocate static managed 2D images on demand
    // R13: the same class of textures has its memory managed (one copy, idle image release).
    const bool staticManaged2D =
      !m_device->GetOptions()->evictManagedOnUnlock && m_desc.Pool == D3DPOOL_MANAGED &&
      m_type == D3DRTYPE_TEXTURE && m_desc.Usage == 0 && !m_shadow &&
      m_mapping.FormatColor != VK_FORMAT_UNDEFINED &&
      m_mapping.ConversionFormatInfo.FormatType == D3D9ConversionFormat_None;
    const bool deferImage = m_device->GetOptions()->deferManagedTextures && staticManaged2D;
    m_memoryManaged = staticManaged2D && m_mapMode == D3D9_COMMON_TEXTURE_MAP_MODE_BACKED &&
      m_device->GetManagedMemoryPolicy().active();
    if (m_mapMode == D3D9_COMMON_TEXTURE_MAP_MODE_BACKED && !deferImage && !IsDeferredGameTarget()) {
      // NV-DXVK end
      bool plainSurface = m_type == D3DRTYPE_SURFACE &&
                          !(m_desc.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL));

      try {
        m_image = CreatePrimaryImage(ResourceType, plainSurface, pSharedHandle);
      }
      catch (const DxvkError& e) {
        // D3DUSAGE_AUTOGENMIPMAP and offscreen plain is mutually exclusive
        // so we can combine their retry this way.
        if (m_desc.Usage & D3DUSAGE_AUTOGENMIPMAP || plainSurface) {
          m_desc.Usage &= ~D3DUSAGE_AUTOGENMIPMAP;
          m_desc.MipLevels = 1;
          m_image = CreatePrimaryImage(ResourceType, false, pSharedHandle);
        }
        else
          throw e;
      }

      if (pSharedHandle && *pSharedHandle == nullptr) {
        *pSharedHandle = m_image->sharedHandle();
        ExportImageInfo();
      }

      CreateSampleView(0);

      if (!IsManaged()) {
        m_size = m_image->memSize();
        if (!m_device->ChangeReportedMemory(-m_size))
          throw DxvkError("D3D9: Reporting out of memory from tracking.");
      }
    }

    if (m_mapMode == D3D9_COMMON_TEXTURE_MAP_MODE_SYSTEMMEM)
      CreateBuffers();

    m_exposedMipLevels = m_desc.MipLevels;

    if (m_desc.Usage & D3DUSAGE_AUTOGENMIPMAP)
      m_exposedMipLevels = 1;
  }

  // NV-DXVK start: On-demand game render target backing.
  XXH64_hash_t D3D9CommonTexture::GetRenderTargetDescriptorHash() const {
    if (unlikely(IsTargetPending())) {
      return m_deferredTarget->descriptorHash;
    }
    return m_image != nullptr ? m_image->getDescriptorHash() : kEmptyHash;
  }

  bool D3D9CommonTexture::RecordPendingClear(const D3D9RecordedClear& clear) {
    std::lock_guard lock(m_deferredTarget->mutex);
    if (!IsTargetPending() || ((clear.aspects & VK_IMAGE_ASPECT_COLOR_BIT) && !IsRenderTarget())) {
      return false;
    }
    m_deferredTarget->clears.record(clear);
    return true;
  }

  void D3D9CommonTexture::InitTargetContents(DxvkContext* pContext, const Rc<DxvkImage>& image) {
    const auto& clears = m_deferredTarget->clears.entries();
    std::vector<D3D9ColorView> views;
    if (!clears.empty()) {
      // Build every attachment view before recording any commands, so allocation failure is retryable.
      views.resize(CountSubresources());
      for (const auto& clear : clears) {
        auto& view = views[clear.subresource].Pick(clear.srgb);
        if (view == nullptr) {
          const auto sub = GetSubresourceFromIndex(clear.aspects, clear.subresource);
          const auto usage = (clear.aspects & VK_IMAGE_ASPECT_COLOR_BIT)
            ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
            : VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
          view = CreateViewForImage(image, sub.arrayLayer, sub.mipLevel, usage, clear.srgb);
        }
      }
    }

    D3D9Initializer::InitImage(pContext, image);
    for (const auto& clear : clears) {
      clear.apply(pContext, views[clear.subresource].Pick(clear.srgb));
    }
  }

  bool D3D9CommonTexture::TryMaterializeTarget() {
    try {
      MaterializeTarget();
      return true;
    } catch (const DxvkError& error) {
      Logger::err(error.message());
    } catch (const std::bad_alloc&) {
      Logger::err("D3D9: Out of memory allocating a game render target");
    }
    return false;
  }

  bool D3D9CommonTexture::PrepareInteropImage() {
    if (!PrepareGameTarget(GameTargetUse::VkImage) || m_image == nullptr) {
      return false;
    }
    if (IsDeferredGameTarget()) {
      // The raw handle can be submitted outside DXVK's queues.
      std::call_once(m_deferredTarget->interopReady, [this] {
        m_device->GetDXVKDevice()->waitForResource(m_image, DxvkAccess::Write);
      });
    }
    return true;
  }

  void D3D9CommonTexture::MaterializeTarget() {
    ScopedCpuProfileZone();
    std::lock_guard lock(m_deferredTarget->mutex);
    if (!IsTargetPending()) {
      return;
    }

    const auto image = AllocatePrimaryImage(m_deferredTarget->imageInfo);
    auto views = CreateSampleViews(image, m_sampleLod);
    m_device->InitGameRenderTarget(*this, image);
    m_deferredTarget->clears = {};
    if (m_gameTargetRecord) {
      image->setGameTargetRecord(m_gameTargetRecord);
    }
    if (IsRenderTarget()) {
      m_deferredTarget->preview = views.Color;
    }
    m_size = image->memSize();
    m_device->ChangeReportedMemory(-m_size);
    m_image = image;
    m_sampleView = std::move(views);
    if (m_gameTargetRecord) {
      m_gameTargetRecord->setImageBytes(m_size);
    }
    m_targetPending.store(false, std::memory_order_release);
  }
  // NV-DXVK end

  // NV-DXVK start: initialize on the same ordered command stream as the first use/upload
  void D3D9CommonTexture::EnsureImage(ImageCause cause) {
    if (unlikely(IsTargetPending())) {
      MaterializeTarget();
      return;
    }
    if (m_image != nullptr || m_mapMode != D3D9_COMMON_TEXTURE_MAP_MODE_BACKED) {
      return;
    }
    ScopedCpuProfileZone();
    m_image = CreatePrimaryImage(m_type, false, nullptr);
    try {
      m_device->InitDeferredTexture(this);
      CreateSampleView(m_sampleLod);
    } catch (...) {
      m_sampleView = {};
      m_image = nullptr;
      throw;
    }
    // NV-DXVK start: R13 count what created it
    m_device->CountManagedImage(uint32_t(cause), m_image->memSize());
    // NV-DXVK end
    // NV-DXVK start: R13 a released image comes back with the identity it had; its data
    // follows through the pending uploads of every subresource
    const bool reupload = m_imageReleased;
    if (m_imageReleased) {
      m_imageReleased = false;
      // The stable hash stays as it was throughout, so the API never sees the empty new image's hash.
      const XXH64_hash_t releasedHash = m_stableHash.load(std::memory_order_relaxed);
      if (releasedHash != kEmptyHash) {
        m_image->setHash(releasedHash);
        ImGUI::AddTexture(releasedHash, m_sampleView.Color, ImGUI::kTextureFlagsDefault);
      }
    }
    if (m_memoryManaged) {
      m_device->TrackManagedTexture(this, reupload);
    }
    // NV-DXVK end
  }
  // NV-DXVK end


  // NV-DXVK start: R13 CPU copy accounting
  void D3D9CommonTexture::DropBuffer(UINT Subresource) {
    if (m_buffers[Subresource] != nullptr) {
      m_device->CountTextureCopy(-int64_t(m_buffers[Subresource]->info().size), IsManaged());
      m_buffers[Subresource] = nullptr;
    }
  }
  // NV-DXVK end


  // NV-DXVK start: Game render target use census.
  void D3D9CommonTexture::TrackGameRenderTarget() {
    if (!(IsRenderTarget() || IsDepthStencil())) {
      return;
    }
    if (D3D9RenderTargetOptions::logGameRenderTargetUse()) {
      GameTargetSnapshot data;
      data.created = m_device->GetDXVKDevice()->getPresentCount();
      data.width = m_desc.Width;
      data.height = m_desc.Height;
      data.depth = m_desc.Depth;
      data.layers = m_desc.ArraySize;
      data.levels = m_desc.MipLevels;
      data.samples = GetSampleCount();
      data.usage = m_desc.Usage;
      data.format = uint32_t(m_desc.Format);
      data.type = uint32_t(m_type);
      const VkFormat format = GetImageFormat();
      if (format != VK_FORMAT_UNDEFINED) {
        for (uint32_t level = 0; level < data.levels; ++level) {
          data.bytes += util::computeImageDataSize(format, GetExtentMip(level)) * data.layers * data.samples;
        }
      }
      data.imageBytes = m_image != nullptr ? m_image->memSize() : 0;
      try {
        m_gameTargetRecord = m_device->GetGameTargetLog().add(data);
        if (m_image != nullptr) {
          m_image->setGameTargetRecord(m_gameTargetRecord);
        }
      } catch (const std::bad_alloc&) {
        Logger::warn("D3D9: Out of memory recording game render target use");
      }
    }
    if (IsDeferredGameTarget() && IsRenderTarget()) {
      // Reserve both GUI keys in creation order, including duplicate descriptor hashes.
      try {
        ImGUI::AddRenderTargetPreview(GetStableHash(), m_deferredTarget->descriptorHash, m_deferredTarget);
        m_deferredTarget->registeredPreview = true;
      } catch (const std::bad_alloc&) {
        throw DxvkError("D3D9: Out of memory registering a render target preview");
      }
    }
  }

  void D3D9CommonTexture::RecordTrackedUse(GameTargetUse use) const {
    if (D3D9RenderTargetOptions::logGameRenderTargetUse()) {
      m_gameTargetRecord->record(use, m_device->GetDXVKDevice()->getPresentCount());
    }
  }
  // NV-DXVK end

  D3D9CommonTexture::~D3D9CommonTexture() {
    // NV-DXVK start: Game render target use census.
    if (IsDeferredGameTarget() && IsRenderTarget()) {
      std::lock_guard lock(m_deferredTarget->mutex);
      // A developer can turn on retention after this texture was created.
      if (IsTargetPending() && m_deferredTarget->registeredPreview &&
          m_device->CanInitializeTextures() && RtxOptions::keepTexturesForTagging()) {
        PrepareGameTarget(GameTargetUse::Preview);
      }
      m_deferredTarget->pTexture = nullptr;
      if (IsTargetPending() && m_deferredTarget->registeredPreview) {
        ImGUI::ReleaseTexture(GetStableHash());
        ImGUI::ReleaseTexture(m_deferredTarget->descriptorHash);
      }
    }
    if (m_gameTargetRecord) {
      m_gameTargetRecord->release();
    }
    // NV-DXVK end
    // NV-DXVK start: R13 leave the device's resident set before any member goes; count the copies out
    if (m_memoryManaged) {
      m_device->ForgetManagedTexture(this);
    }
    for (uint32_t i = 0; i < CountSubresources(); i++) {
      DropBuffer(i);
    }
    // NV-DXVK end
    if (m_size != 0)
      m_device->ChangeReportedMemory(m_size);

    // Release this texture from ImGUI
    if (m_image != nullptr) {
      // NV-DXVK start: lets Remix's texture cache free the image once nothing renders with it
      m_image->markApplicationReleased();
      // NV-DXVK end
      if (m_image->getHash() != kEmptyHash) {
        ImGUI::ReleaseTexture(m_image->getHash());
      }
      if (m_image->getDescriptorHash() != kEmptyHash) {
        ImGUI::ReleaseTexture(m_image->getDescriptorHash());
      }
    }
  }


  VkImageSubresource D3D9CommonTexture::GetSubresourceFromIndex(
          VkImageAspectFlags    Aspect,
          UINT                  Subresource) const {
    VkImageSubresource result;
    result.aspectMask     = Aspect;
    result.mipLevel       = Subresource % m_desc.MipLevels;
    result.arrayLayer     = Subresource / m_desc.MipLevels;
    return result;
  }
  

  HRESULT D3D9CommonTexture::NormalizeTextureProperties(
          D3D9DeviceEx*             pDevice,
          D3D9_COMMON_TEXTURE_DESC* pDesc) {
    auto* options = pDevice->GetOptions();

    //////////////////////
    // Mapping Validation
    auto mapping = pDevice->LookupFormat(pDesc->Format);

    // Handle DisableA8RT hack for The Sims 2
    if (pDesc->Format == D3D9Format::A8       &&
       (pDesc->Usage & D3DUSAGE_RENDERTARGET) &&
        options->disableA8RT)
      return D3DERR_INVALIDCALL;

    // If the mapping is invalid then lets return invalid
    // Some edge cases:
    // NULL format does not map to anything, but should succeed
    // SCRATCH textures can still be made if the device does not support
    // the format at all.

    if (!mapping.IsValid() && pDesc->Format != D3D9Format::NULL_FORMAT) {
      auto info = pDevice->UnsupportedFormatInfo(pDesc->Format);

      if (pDesc->Pool != D3DPOOL_SCRATCH || info->elementSize == 0)
        return D3DERR_INVALIDCALL;
    }

    ///////////////////
    // Desc Validation

    if (pDesc->Width == 0 || pDesc->Height == 0 || pDesc->Depth == 0)
      return D3DERR_INVALIDCALL;
    
    if (FAILED(DecodeMultiSampleType(pDesc->MultiSample, pDesc->MultisampleQuality, nullptr)))
      return D3DERR_INVALIDCALL;

    // Using MANAGED pool with DYNAMIC usage is illegal
    if (IsPoolManaged(pDesc->Pool) && (pDesc->Usage & D3DUSAGE_DYNAMIC))
      return D3DERR_INVALIDCALL;

    // D3DUSAGE_WRITEONLY doesn't apply to textures.
    if (pDesc->Usage & D3DUSAGE_WRITEONLY)
      return D3DERR_INVALIDCALL;

    // RENDERTARGET and DEPTHSTENCIL must be default pool
    constexpr DWORD incompatibleUsages = D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL;
    if (pDesc->Pool != D3DPOOL_DEFAULT && (pDesc->Usage & incompatibleUsages))
      return D3DERR_INVALIDCALL;
    
    // Use the maximum possible mip level count if the supplied
    // mip level count is either unspecified (0) or invalid
    const uint32_t maxMipLevelCount = pDesc->MultiSample <= D3DMULTISAMPLE_NONMASKABLE
      ? util::computeMipLevelCount({ pDesc->Width, pDesc->Height, pDesc->Depth })
      : 1u;

    if (pDesc->Usage & D3DUSAGE_AUTOGENMIPMAP)
      pDesc->MipLevels = 0;
    
    if (pDesc->MipLevels == 0 || pDesc->MipLevels > maxMipLevelCount)
      pDesc->MipLevels = maxMipLevelCount;

    return D3D_OK;
  }


  bool D3D9CommonTexture::CreateBufferSubresource(UINT Subresource) {
    if (m_buffers[Subresource] != nullptr)
      return false;

    DxvkBufferCreateInfo info;
    info.size   = GetMipSize(Subresource);
    info.usage  = VK_BUFFER_USAGE_TRANSFER_SRC_BIT
                | VK_BUFFER_USAGE_TRANSFER_DST_BIT
                | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    info.stages = VK_PIPELINE_STAGE_TRANSFER_BIT;
    info.access = VK_ACCESS_TRANSFER_READ_BIT
                | VK_ACCESS_TRANSFER_WRITE_BIT;

    if (m_mapping.ConversionFormatInfo.FormatType != D3D9ConversionFormat_None) {
      info.usage  |= VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
      info.stages |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    }

    VkMemoryPropertyFlags memType = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                  | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                  | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

    // NV-DXVK start: R13 the census names texture copies apart from vertex/index buffers
    m_buffers[Subresource] = m_device->GetDXVKDevice()->createBuffer(info, memType, DxvkMemoryStats::Category::AppBuffer, "d3d9 texture copy");
    m_device->CountTextureCopy(int64_t(info.size), IsManaged());
    // NV-DXVK end
    m_mappedSlices[Subresource] = m_buffers[Subresource]->getSliceHandle();

    return true;
  }


  VkDeviceSize D3D9CommonTexture::GetMipSize(UINT Subresource) const {
    const UINT MipLevel = Subresource % m_desc.MipLevels;

    const DxvkFormatInfo* formatInfo = m_mapping.FormatColor != VK_FORMAT_UNDEFINED
      ? imageFormatInfo(m_mapping.FormatColor)
      : m_device->UnsupportedFormatInfo(m_desc.Format);

    const VkExtent3D mipExtent = util::computeMipLevelExtent(
      GetExtent(), MipLevel);
    
    const VkExtent3D blockCount = util::computeBlockCount(
      mipExtent, formatInfo->blockSize);

    const uint32_t planeCount = m_mapping.ConversionFormatInfo.PlaneCount;

    return std::min(planeCount, 2u)
         * align(formatInfo->elementSize * blockCount.width, 4)
         * blockCount.height
         * blockCount.depth;
  }


  // NV-DXVK start: On-demand game render target backing.
  Rc<DxvkImage> D3D9CommonTexture::CreatePrimaryImage(D3DRESOURCETYPE ResourceType, bool TryOffscreenRT, HANDLE* pSharedHandle) const {
    return AllocatePrimaryImage(GetPrimaryImageInfo(ResourceType, TryOffscreenRT, pSharedHandle));
  }

  DxvkImageCreateInfo D3D9CommonTexture::GetPrimaryImageInfo(D3DRESOURCETYPE ResourceType, bool TryOffscreenRT, HANDLE* pSharedHandle) const {
  // NV-DXVK end
    DxvkImageCreateInfo imageInfo;
    imageInfo.type            = GetImageTypeFromResourceType(ResourceType);
    // NV-DXVK start: On-demand game render target backing.
    imageInfo.format          = GetImageFormat();
    // NV-DXVK end
    imageInfo.flags           = 0;
    imageInfo.sampleCount     = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.extent.width    = m_desc.Width;
    imageInfo.extent.height   = m_desc.Height;
    imageInfo.extent.depth    = m_desc.Depth;
    imageInfo.numLayers       = m_desc.ArraySize;
    imageInfo.mipLevels       = m_desc.MipLevels;
    imageInfo.usage           = VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                              | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                              | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.stages          = VK_PIPELINE_STAGE_TRANSFER_BIT
                              | m_device->GetEnabledShaderStages();
    imageInfo.access          = VK_ACCESS_TRANSFER_READ_BIT
                              | VK_ACCESS_TRANSFER_WRITE_BIT
                              | VK_ACCESS_SHADER_READ_BIT;
    imageInfo.tiling          = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.layout          = VK_IMAGE_LAYOUT_GENERAL;
    imageInfo.shared          = m_desc.IsBackBuffer;

    if (pSharedHandle) {
      imageInfo.sharing.type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT;
      imageInfo.sharing.mode = (*pSharedHandle == INVALID_HANDLE_VALUE || *pSharedHandle == nullptr)
        ? DxvkSharedHandleMode::Export
        : DxvkSharedHandleMode::Import;
      imageInfo.sharing.type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT;
      imageInfo.sharing.handle = *pSharedHandle;
      imageInfo.shared = true;
      // TODO: validate metadata?
    }

    if (m_mapping.ConversionFormatInfo.FormatType != D3D9ConversionFormat_None) {
      imageInfo.usage  |= VK_IMAGE_USAGE_STORAGE_BIT;
      imageInfo.stages |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    }

    // NV-DXVK start: On-demand game render target backing.
    imageInfo.sampleCount = GetSampleCount();
    // NV-DXVK end

    // The image must be marked as mutable if it can be reinterpreted
    // by a view with a different format. Depth-stencil formats cannot
    // be reinterpreted in Vulkan, so we'll ignore those.
    auto formatProperties = imageFormatInfo(m_mapping.FormatColor);

    bool isMutable     = m_mapping.FormatSrgb != VK_FORMAT_UNDEFINED;
    bool isColorFormat = (formatProperties->aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) != 0;

    if (isMutable && isColorFormat) {
      imageInfo.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;

      imageInfo.viewFormatCount = 2;
      imageInfo.viewFormats     = m_mapping.Formats;
    }

    // Are we an RT, need to gen mips or an offscreen plain surface?
    if (m_desc.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP) || TryOffscreenRT) {
      imageInfo.usage  |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
      imageInfo.stages |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      imageInfo.access |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT
                       |  VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    }

    if (m_desc.Usage & D3DUSAGE_DEPTHSTENCIL) {
      imageInfo.usage  |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
      imageInfo.stages |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                       |  VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
      imageInfo.access |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                       |  VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    }

    if (ResourceType == D3DRTYPE_CUBETEXTURE)
      imageInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;

    // Some image formats (i.e. the R32G32B32 ones) are
    // only supported with linear tiling on most GPUs
    if (!CheckImageSupport(&imageInfo, VK_IMAGE_TILING_OPTIMAL))
      imageInfo.tiling = VK_IMAGE_TILING_LINEAR;

    // We must keep LINEAR images in GENERAL layout, but we
    // can choose a better layout for the image based on how
    // it is going to be used by the game.
    if (imageInfo.tiling == VK_IMAGE_TILING_OPTIMAL && imageInfo.sharing.mode == DxvkSharedHandleMode::None)
      imageInfo.layout = OptimizeLayout(imageInfo.usage);

    // For some formats, we need to enable render target
    // capabilities if available, but these should
    // in no way affect the default image layout
    imageInfo.usage |= EnableMetaCopyUsage(imageInfo.format, imageInfo.tiling);

    // Check if we can actually create the image
    if (!CheckImageSupport(&imageInfo, imageInfo.tiling)) {
      throw DxvkError(str::format(
        "D3D9: Cannot create texture:",
        "\n  Type:    ", std::hex, ResourceType,
        "\n  Format:  ", m_desc.Format,
        "\n  Extent:  ", m_desc.Width,
                    "x", m_desc.Height,
                    "x", m_desc.Depth,
        "\n  Samples: ", m_desc.MultiSample,
        "\n  Layers:  ", m_desc.ArraySize,
        "\n  Levels:  ", m_desc.MipLevels,
        "\n  Usage:   ", std::hex, m_desc.Usage,
        "\n  Pool:    ", std::hex, m_desc.Pool));
    }
    
  // NV-DXVK start: On-demand game render target backing.
    return imageInfo;
  }

  Rc<DxvkImage> D3D9CommonTexture::AllocatePrimaryImage(const DxvkImageCreateInfo& imageInfo) const {
  // NV-DXVK end
    // NV-DXVK start: add debug names to VkImage objects
    auto image = m_device->GetDXVKDevice()->createImage(imageInfo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, DxvkMemoryStats::Category::AppTexture, "D3D9 texture primary");
    image->setD3D9MemoryInfo(m_desc.Pool, uint32_t(m_desc.Format), m_desc.MipLevels);
    // Calculate hash for the render target textures
    if (image->getHash() == kEmptyHash && IsRenderTarget()) {
      image->setHash(IsDeferredGameTarget()
        ? m_stableHash.load(std::memory_order_relaxed)
        : reserveRenderTargetHash(imageInfo.extent));

      // Generate descriptor hash from the image properties (not including actual pixel data)
      const auto descriptorHash = IsDeferredGameTarget() ? m_deferredTarget->descriptorHash : m_desc.CalculateHash();

      // save hash to dxvkImage
      image->setDescriptorHash(descriptorHash);
    }
    return image;
    // NV-DXVK end
  }


  Rc<DxvkImage> D3D9CommonTexture::CreateResolveImage() const {
    DxvkImageCreateInfo imageInfo = m_image->info();
    imageInfo.sampleCount = VK_SAMPLE_COUNT_1_BIT;

    // NV-DXVK start: add debug names to VkImage objects
    auto image = m_device->GetDXVKDevice()->createImage(imageInfo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, DxvkMemoryStats::Category::AppTexture, "D3D9 texture resolve");
    image->setD3D9MemoryInfo(m_desc.Pool, uint32_t(m_desc.Format), m_desc.MipLevels);
    return image;
    // NV-DXVK end
  }


  BOOL D3D9CommonTexture::DetermineShadowState() const {
    constexpr std::array<D3D9Format, 3> blacklist = {
      D3D9Format::INTZ, D3D9Format::DF16, D3D9Format::DF24
    };

    return IsDepthFormat(m_desc.Format)
        && std::find(blacklist.begin(), blacklist.end(), m_desc.Format) == blacklist.end();
  }


  BOOL D3D9CommonTexture::DetermineFetch4Compatibility() const {
    constexpr std::array<D3D9Format, 8> singleChannelFormats = {
      D3D9Format::INTZ, D3D9Format::DF16, D3D9Format::DF24,
      D3D9Format::R16F, D3D9Format::R32F, D3D9Format::A8,
      D3D9Format::L8, D3D9Format::L16
    };

    return std::find(singleChannelFormats.begin(), singleChannelFormats.end(), m_desc.Format) != singleChannelFormats.end();
  }


  BOOL D3D9CommonTexture::CheckImageSupport(
    const DxvkImageCreateInfo*  pImageInfo,
          VkImageTiling         Tiling) const {
    const Rc<DxvkAdapter> adapter = m_device->GetDXVKDevice()->adapter();
    
    VkImageFormatProperties formatProps = { };
    
    VkResult status = adapter->imageFormatProperties(
      pImageInfo->format, pImageInfo->type, Tiling,
      pImageInfo->usage, pImageInfo->flags, formatProps);
    
    if (status != VK_SUCCESS)
      return FALSE;
    
    return (pImageInfo->extent.width  <= formatProps.maxExtent.width)
        && (pImageInfo->extent.height <= formatProps.maxExtent.height)
        && (pImageInfo->extent.depth  <= formatProps.maxExtent.depth)
        && (pImageInfo->numLayers     <= formatProps.maxArrayLayers)
        && (pImageInfo->mipLevels     <= formatProps.maxMipLevels)
        && (pImageInfo->sampleCount    & formatProps.sampleCounts);
  }


  VkImageUsageFlags D3D9CommonTexture::EnableMetaCopyUsage(
          VkFormat              Format,
          VkImageTiling         Tiling) const {
    VkFormatFeatureFlags requestedFeatures = 0;

    if (Format == VK_FORMAT_D16_UNORM || Format == VK_FORMAT_D32_SFLOAT)
      requestedFeatures |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;

    if (Format == VK_FORMAT_R16_UNORM || Format == VK_FORMAT_R32_SFLOAT)
      requestedFeatures |=  VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;

    if (requestedFeatures == 0)
      return 0;

    // Enable usage flags for all supported and requested features
    VkFormatProperties properties = m_device->GetDXVKDevice()->adapter()->formatProperties(Format);

    requestedFeatures &= Tiling == VK_IMAGE_TILING_OPTIMAL
      ? properties.optimalTilingFeatures
      : properties.linearTilingFeatures;
    
    VkImageUsageFlags requestedUsage = 0;
    
    if (requestedFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
      requestedUsage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    
    if (requestedFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)
      requestedUsage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    return requestedUsage;
  }


  VkImageType D3D9CommonTexture::GetImageTypeFromResourceType(D3DRESOURCETYPE Type) {
    switch (Type) {
      case D3DRTYPE_SURFACE:
      case D3DRTYPE_TEXTURE:       return VK_IMAGE_TYPE_2D;
      case D3DRTYPE_VOLUMETEXTURE: return VK_IMAGE_TYPE_3D;
      case D3DRTYPE_CUBETEXTURE:   return VK_IMAGE_TYPE_2D;
      default: throw DxvkError("D3D9CommonTexture: Unhandled resource type");
    }
  }


  VkImageViewType D3D9CommonTexture::GetImageViewTypeFromResourceType(
          D3DRESOURCETYPE  Dimension,
          UINT             Layer) {
    switch (Dimension) {
      case D3DRTYPE_SURFACE:
      case D3DRTYPE_TEXTURE:       return VK_IMAGE_VIEW_TYPE_2D;
      case D3DRTYPE_VOLUMETEXTURE: return VK_IMAGE_VIEW_TYPE_3D;
      case D3DRTYPE_CUBETEXTURE:   return Layer == AllLayers
                                        ? VK_IMAGE_VIEW_TYPE_CUBE
                                        : VK_IMAGE_VIEW_TYPE_2D;
      default: throw DxvkError("D3D9CommonTexture: Unhandled resource type");
    }
  }


  VkImageLayout D3D9CommonTexture::OptimizeLayout(VkImageUsageFlags Usage) const {
    const VkImageUsageFlags usageFlags = Usage;
    
    // Filter out unnecessary flags. Transfer operations
    // are handled by the backend in a transparent manner.
    Usage &= ~(VK_IMAGE_USAGE_TRANSFER_DST_BIT
             | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    
    // Ignore sampled bit in case the image was created with
    // an image flag that only allows attachment usage
    if (m_desc.IsAttachmentOnly)
      Usage &= ~VK_IMAGE_USAGE_SAMPLED_BIT;

    // If the image is used only as an attachment, we never
    // have to transform the image back to a different layout
    if (Usage == VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
      return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    
    if (Usage == VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
      return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    
    Usage &= ~(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
             | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    
    // If the image is used for reading but not as a storage
    // image, we can optimize the image for texture access
    if (Usage == VK_IMAGE_USAGE_SAMPLED_BIT) {
      return usageFlags & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
        ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    
    // Otherwise, we have to stick with the default layout
    return VK_IMAGE_LAYOUT_GENERAL;
  }


  void D3D9CommonTexture::ExportImageInfo() {
    /* From MSDN:
      Textures being shared from D3D9 to D3D11 have the following restrictions.

      - Textures must be 2D
      - Only 1 mip level is allowed
      - Texture must have default usage
      - Texture must be write only
      - MSAA textures are not allowed
      - Bind flags must have SHADER_RESOURCE and RENDER_TARGET set
      - Only R10G10B10A2_UNORM, R16G16B16A16_FLOAT and R8G8B8A8_UNORM formats are allowed
    */
    DXGI_FORMAT dxgiFormat = DXGI_FORMAT_UNKNOWN;

    switch (m_desc.Format) {
      case D3D9Format::A2B10G10R10: dxgiFormat = DXGI_FORMAT_R10G10B10A2_UNORM; break;
      case D3D9Format::A16B16G16R16F: dxgiFormat = DXGI_FORMAT_R16G16B16A16_FLOAT; break;
      case D3D9Format::A8B8G8R8: dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM; break;
      case D3D9Format::X8B8G8R8: dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM; break; /* No RGBX in DXGI */
      case D3D9Format::A8R8G8B8: dxgiFormat = DXGI_FORMAT_B8G8R8A8_UNORM; break;
      case D3D9Format::X8R8G8B8: dxgiFormat = DXGI_FORMAT_B8G8R8X8_UNORM; break;
      default:
        Logger::warn(str::format("D3D9: Unsupported format for shared textures: ", m_desc.Format));
        return;
    }

    if (m_desc.Depth == 1 && m_desc.MipLevels == 1 && m_desc.MultiSample == D3DMULTISAMPLE_NONE &&
        m_desc.Usage & D3DUSAGE_RENDERTARGET && dxgiFormat != DXGI_FORMAT_UNKNOWN) {
      HANDLE ntHandle = openKmtHandle(m_image->sharedHandle());

      DxvkSharedTextureMetadata metadata;

      metadata.Width              = m_desc.Width;
      metadata.Height             = m_desc.Height;
      metadata.MipLevels          = m_desc.MipLevels;
      metadata.ArraySize          = m_desc.ArraySize;
      metadata.Format             = dxgiFormat;
      metadata.SampleDesc.Count   = 1;
      metadata.SampleDesc.Quality = 0;
      metadata.Usage              = D3D11_USAGE_DEFAULT;
      metadata.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
      metadata.CPUAccessFlags     = 0;
      metadata.MiscFlags          = D3D11_RESOURCE_MISC_SHARED;
      metadata.TextureLayout      = D3D11_TEXTURE_LAYOUT_UNDEFINED;

      if (ntHandle == INVALID_HANDLE_VALUE || !setSharedMetadata(ntHandle, &metadata, sizeof(metadata)))
        Logger::warn("D3D9: Failed to write shared resource info for a texture");

      if (ntHandle != INVALID_HANDLE_VALUE)
        ::CloseHandle(ntHandle);
    }
  }


  Rc<DxvkImageView> D3D9CommonTexture::CreateView(
          UINT                   Layer,
          UINT                   Lod,
          VkImageUsageFlags      UsageFlags,
          bool                   Srgb) {
    // NV-DXVK start: subresource views also require GPU backing
    EnsureImage(ImageCause::View);
    return CreateViewForImage(m_image, Layer, Lod, UsageFlags, Srgb);
  }

  Rc<DxvkImageView> D3D9CommonTexture::CreateViewForImage(const Rc<DxvkImage>& image, UINT Layer, UINT Lod,
                                                          VkImageUsageFlags UsageFlags, bool Srgb) {
    // NV-DXVK end
    DxvkImageViewCreateInfo viewInfo;
    viewInfo.format    = m_mapping.ConversionFormatInfo.FormatColor != VK_FORMAT_UNDEFINED
                       ? PickSRGB(m_mapping.ConversionFormatInfo.FormatColor, m_mapping.ConversionFormatInfo.FormatSrgb, Srgb)
                       : PickSRGB(m_mapping.FormatColor, m_mapping.FormatSrgb, Srgb);
    viewInfo.aspect    = imageFormatInfo(viewInfo.format)->aspectMask;
    viewInfo.swizzle   = m_mapping.Swizzle;
    viewInfo.usage     = UsageFlags;
    viewInfo.type      = GetImageViewTypeFromResourceType(m_type, Layer);
    viewInfo.minLevel  = Lod;
    viewInfo.numLevels = m_desc.MipLevels - Lod;
    viewInfo.minLayer  = Layer == AllLayers ? 0                : Layer;
    viewInfo.numLayers = Layer == AllLayers ? m_desc.ArraySize : 1;

    // Remove the stencil aspect if we are trying to create a regular image
    // view of a depth stencil format 
    if (UsageFlags != VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
      viewInfo.aspect &= ~VK_IMAGE_ASPECT_STENCIL_BIT;

    if (UsageFlags == VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ||
        UsageFlags == VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
      viewInfo.numLevels = 1;

    // Remove swizzle on depth views.
    if (UsageFlags == VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
      viewInfo.swizzle = { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                           VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY };

    // Create the underlying image view object
    // NV-DXVK start: Views can be prepared before first use publishes the primary image.
    return m_device->GetDXVKDevice()->createImageView(image, viewInfo);
    // NV-DXVK end
  }


  void D3D9CommonTexture::PreLoadAll() {
    if (!IsManaged())
      return;

    auto lock = m_device->LockDevice();
    // NV-DXVK start: R13 a PreLoad, counted apart from draws
    m_device->UploadManagedTexture(this, ImageCause::PreLoad);
    // NV-DXVK end
    m_device->MarkTextureUploaded(this);
  }


  void D3D9CommonTexture::PreLoadSubresource(UINT Subresource) {
    if (IsManaged()) {
      auto lock = m_device->LockDevice();

      if (NeedsUpload(Subresource)) {
        m_device->FlushImage(this, Subresource);
        SetNeedsUpload(Subresource, false);

        if (!NeedsAnyUpload())
          m_device->MarkTextureUploaded(this);
      }
    }
  }


  void D3D9CommonTexture::CreateSampleView(UINT Lod) {
    // NV-DXVK start: SetLOD does not preload a managed resource
    // SetLOD may precede first use or race an interop request for backing.
    std::unique_lock<std::recursive_mutex> targetLock;
    if (IsDeferredGameTarget()) {
      targetLock = std::unique_lock<std::recursive_mutex>(m_deferredTarget->mutex);
    }
    m_sampleLod = Lod;
    if (m_image == nullptr) {
      return;
    }
    // NV-DXVK end
    // This will be a no-op for SYSTEMMEM types given we
    // don't expose the cap to allow texturing with them.
    if (unlikely(m_mapMode == D3D9_COMMON_TEXTURE_MAP_MODE_SYSTEMMEM))
      return;

  // NV-DXVK start: On-demand game render target backing.
    m_sampleView = CreateSampleViews(m_image, Lod);
    RegisterTargetViews(m_image, m_sampleView);
  }

  D3D9ColorView D3D9CommonTexture::CreateSampleViews(const Rc<DxvkImage>& image, UINT lod) {
    D3D9ColorView views;
    views.Color = CreateViewForImage(image, AllLayers, lod, VK_IMAGE_USAGE_SAMPLED_BIT, false);
    if (IsSrgbCompatible()) {
      views.Srgb = CreateViewForImage(image, AllLayers, lod, VK_IMAGE_USAGE_SAMPLED_BIT, true);
    }
    return views;
  }

  void D3D9CommonTexture::RegisterTargetViews(const Rc<DxvkImage>& image, const D3D9ColorView& views) {
  // NV-DXVK end
    if (IsRenderTarget()) {
      // Assumption: All image hashes are created before creating sample view. Put assert here to track hash bugs.
      // NV-DXVK start: On-demand game render target backing.
      assert(image->getHash() != kEmptyHash);
      ImGUI::AddTexture(image->getHash(), views.Color, ImGUI::kTextureFlagsDefault);
      ImGUI::AddTexture(image->getDescriptorHash(), views.Color, ImGUI::kTextureFlagsRenderTarget);
      // NV-DXVK end
    }
  }

  void D3D9CommonTexture::SetupForRtxFrom(const D3D9CommonTexture* source) {
    ScopedCpuProfileZone();

    if (nullptr == source)
      return;

    if (m_type != D3DRTYPE_TEXTURE || (m_desc.Usage & D3DUSAGE_DEPTHSTENCIL))
      return;

    if (m_image->getHash() != kEmptyHash) {
      // Already setup.
      return;
    }

    // Use subresource 0 for hashing
    constexpr uint32_t subresource = 0;
    const auto& buffer = source->m_buffers[subresource];

    // Data may not be there yet
    if (nullptr == buffer.ptr())
      return;

    const bool useObsoleteHashMethod = NeedsUpload(subresource) &&
      RtxOptions::useObsoleteHashOnTextureUpload();

    // Generate hash from CPU buffer, without the texel bits the format leaves undefined
    const XXH64_hash_t imageHash = HashTextureData(
      buffer->mapPtr(0), buffer->info().size,
      source->Desc()->Format, source->Desc()->Width,
      useObsoleteHashMethod);

    // save hash to dxvkImage
    m_image->setHash(imageHash);
    // NV-DXVK start: R13 the copy the API reads from other threads
    m_stableHash.store(imageHash, std::memory_order_release);
    // NV-DXVK end

    // Let ImGUI know about this texture
    ImGUI::AddTexture(imageHash, m_sampleView.Color, ImGUI::kTextureFlagsDefault);
    if (IsRenderTarget()) {
      // Generate descriptor hash from the image properties (not including actual pixel data)
      XXH64_hash_t descriptorHash = m_desc.CalculateHash();
      m_image->setDescriptorHash(descriptorHash);

      ImGUI::AddTexture(descriptorHash, m_sampleView.Color, ImGUI::kTextureFlagsRenderTarget);
    }
  }

  void D3D9CommonTexture::SetupForRtx() {
    SetupForRtxFrom(this);
  }

  void D3D9CommonTexture::ClearHash() {
    // NV-DXVK start: R13 a rewrite while the image is released recomputes the hash on re-upload
    m_stableHash.store(kEmptyHash, std::memory_order_release);
    // NV-DXVK end
    if (m_image == nullptr) {
      return;
    }

    if (m_image->getHash() != kEmptyHash) {
      ImGUI::ReleaseTexture(m_image->getHash());
      m_image->setHash(kEmptyHash);
    }

    if (m_image->getDescriptorHash() != kEmptyHash) {
      ImGUI::ReleaseTexture(m_image->getDescriptorHash());
      m_image->setDescriptorHash(kEmptyHash);
    }
  }

}
