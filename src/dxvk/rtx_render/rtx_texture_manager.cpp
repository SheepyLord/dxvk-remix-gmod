/*
* Copyright (c) 2022-2023, NVIDIA CORPORATION. All rights reserved.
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

#include "dxvk_device.h"
#include "rtx_texture_manager.h"
#include "../../util/thread.h"
#include "../../util/rc/util_rc_ptr.h"
#include "dxvk_context.h"
#include "dxvk_scoped_annotation.h"
#include <chrono>

#include "rtx_asset_data_manager.h"
#include "rtx_bindless_resource_manager.h"
#include "rtx_file_watch.h"
#include "rtx_texture.h"
#include "rtx_io.h"
#include "rtx_staging_ring.h"
// NV-DXVK start: R13 replacement textures give way under real memory pressure
#include "rtx_texture_budget.h"
// NV-DXVK end


namespace dxvk {


  size_t g_streamedTextures_budgetBytes = 0;
  size_t g_streamedTextures_usedBytes   = 0;

  constexpr size_t Megabytes = 1024 * 1024;

  static size_t calcTextureMemoryBudget_Megabytes(DxvkDevice* device);
  // NV-DXVK start: R13 the last budget computation, for the budget log line
  struct LastTextureBudget {
    TextureBudgetPressure pressure;
    size_t configuredMib = 0;
    int64_t limitMib = -1;
    int64_t pinnedMib = -1;  // what pinned textures held, summed only under pressure
  };
  static LastTextureBudget g_lastTextureBudget;
  static void logTextureBudget(size_t budgetBytes, size_t requestedBytes, size_t prioritized, size_t demoted);
  static TextureBudgetPressure calcTexturePressure(DxvkDevice* device);
  // Materials' preloads released under pressure and preloaded again when drawn, this session.
  static size_t g_preloadsReleased = 0;
  static size_t g_preloadsRestored = 0;
  // Restored preloads until all their mips are back (textures of the live manager, which never drops
  // one before its destructor clears this list).
  static std::vector<ManagedTexture*> g_restoringPreloads;
  // NV-DXVK end
  // NV-DXVK start: R13-F materials' preloads that wait for their first draw: those still waiting
  // (count and the bytes of all their mips; the mod loader adds, the render thread subtracts), those
  // loaded at their first draw this session, and those of the current frame with the time their
  // synchronous staging took, for one log line at the end of the frame
  static std::atomic<int64_t> g_firstDrawWaiting { 0 };
  static std::atomic<int64_t> g_firstDrawWaitingBytes { 0 };
  static size_t g_firstDrawLoaded = 0;
  static size_t g_firstDrawLoadedBytes = 0;
  struct FirstDrawFrame {
    size_t textures = 0;
    size_t bytes = 0;
    double stagingMs = 0;
  };
  static FirstDrawFrame g_firstDrawFrame;
  // First-draw preloads whose synchronous load was not queued at their first draw, because a load of
  // the texture was in flight: the next frames load them synchronously until every mip is back.
  static std::vector<Rc<ManagedTexture>> g_firstDrawPending;
  // NV-DXVK end
  
  // Returns current VRAM usage by material textures in bytes
  static size_t calcCurrentTextureUsageBytes(DxvkDevice* device) {
    size_t usageBytes = 0;
    for (uint32_t i = 0; i < device->adapter()->memoryProperties().memoryHeapCount; i++) {
      const bool isDeviceLocal = device->adapter()->memoryProperties().memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
      if (isDeviceLocal) {
        usageBytes += device->getMemoryStats(i).usedByCategory(DxvkMemoryStats::Category::RTXMaterialTexture);
      }
    }
    return usageBytes;
  }
  
  // Returns texture memory budget in bytes
  static size_t calcTextureMemoryBudgetBytes(DxvkDevice* device) {
    return calcTextureMemoryBudget_Megabytes(device) * Megabytes;
  }
  
  // Returns true if current texture VRAM usage exceeds budget
  static bool isOverTextureBudget(DxvkDevice* device) {
    return calcCurrentTextureUsageBytes(device) > calcTextureMemoryBudgetBytes(device);
  }

  static size_t stagingBufferSize_Bytes() {
    return std::max(32, RtxOptions::TextureManager::stagingBufferSizeMiB()) * 1024 * 1024;
  }


#define SAMPLER_FEEDBACK_RELATED_PER_TEX 8


  namespace {

    // A staging buffer slice that holds the data of a single mip.
    struct ReadyToCopyMip {
      DxvkBufferSlice srcBuffer;
      VkExtent3D      mipExtent;
      uint32_t        mipLevel;
    };

    // A range of mips to copy to the 'dstTexture'.
    // So that the Vulkan thread would only call 'vkCmdCopyBufferToImage'.
    struct ReadyToCopy {
      Rc<ManagedTexture>          dstTexture;
      std::vector<ReadyToCopyMip> mips; // TODO: fixed size instead of dynamic std::vector
      uint16_t                    mip_begin;
      uint16_t                    mip_end;
      RtxStagingRing*             stagingbuf;
      uint64_t                    generation;
    };

    // A range of mips to copy to the 'dstTexture'.
    // A specialization for RTXIO.
    struct ReadyToCopy_RTXIO {
      Rc<ManagedTexture>  dstTexture;
      Rc<DxvkImageView>   rtxioDst;
      uint16_t            mip_begin;
      uint16_t            mip_end;
      uint64_t            completionSyncpt;
      // A failed load is never published, and only holds rtxioDst until its enqueued reads complete.
      bool                failed;
      uint64_t            generation;
    };

    struct PendingTextureUpload {
      Rc<ManagedTexture> texture;
      uint64_t generation;

      bool operator==(const PendingTextureUpload& other) const {
        return texture == other.texture && generation == other.generation;
      }
    };

    struct PendingTextureUploadHasher {
      size_t operator()(const PendingTextureUpload& upload) const {
        return std::hash<void*>{}(upload.texture.ptr()) ^ std::hash<uint64_t>{}(upload.generation);
      }
    };


    // Size in bytes required to upload a range of mips for the given asset.
    size_t calcSizeForAsset(
      const AssetData& asset,
      const uint32_t mipLevels_begin,
      const uint32_t mipLevels_end /* non-inclusive */ ) {
      const DxvkFormatInfo* formatInfo = imageFormatInfo(asset.info().format);

      size_t resultSize = 0;
      for (uint32_t level = mipLevels_begin; level < mipLevels_end; ++level) {
        const VkExtent3D levelExtent = util::computeMipLevelExtent(asset.info().extent, level);

        // Align image extent to a full block. This is necessary in
        // case the image size is not a multiple of the block size.
        VkExtent3D elementCount = util::computeBlockCount(levelExtent, formatInfo->blockSize);
        elementCount.depth *= asset.info().numLayers;

        // Allocate staging buffer memory for the image data. The
        // pixels or blocks will be tightly packed within the buffer.
        resultSize += dxvk::align(
          formatInfo->elementSize * util::flattenImageExtent(elementCount),
          CACHE_LINE_SIZE);
      }
      return resultSize;
    }


    // Fill staging buffer with the data from an asset.
    std::vector<ReadyToCopyMip> dmaCopyDataToStaging(
      const DxvkBufferSlice& stagingDst,
      AssetData& asset,
      const uint32_t mipLevels_begin,
      const uint32_t mipLevels_end /* non-inclusive */) {

      assert(mipLevels_begin < mipLevels_end);
      assert(stagingDst.length() >= calcSizeForAsset(asset, mipLevels_begin, mipLevels_end));

      auto readyMips = std::vector<ReadyToCopyMip>{};
      readyMips.reserve(mipLevels_end - mipLevels_begin);

      // Upload data through a staging buffer. Special care needs to
      // be taken when dealing with compressed image formats: Rather
      // than copying pixels, we'll be copying blocks of pixels.
      const DxvkFormatInfo* formatInfo = imageFormatInfo(asset.info().format);

      size_t levelByteOffset = 0;
      for (uint32_t level = mipLevels_begin; level < mipLevels_end; ++level) {
        const void* levelData = asset.data(0, level);
        if (levelData == nullptr) {
          return {};
        }

        const VkExtent3D levelExtent = util::computeMipLevelExtent(asset.info().extent, level);

        // Align image extent to a full block. This is necessary in
        // case the image size is not a multiple of the block size.
        VkExtent3D elementCount = util::computeBlockCount(levelExtent, formatInfo->blockSize);
        elementCount.depth *= asset.info().numLayers;

        const uint32_t pitchPerRow   = elementCount.width * formatInfo->elementSize;
        const uint32_t pitchPerLayer = pitchPerRow * elementCount.height;

        // Allocate staging buffer memory for the image data. The
        // pixels or blocks will be tightly packed within the buffer.
        auto levelByteSize = dxvk::align(
          formatInfo->elementSize * util::flattenImageExtent(elementCount),
          CACHE_LINE_SIZE);

        assert(levelByteOffset % CACHE_LINE_SIZE == 0);
        auto dstSlice = stagingDst.subSlice(levelByteOffset, levelByteSize);


        util::packImageData(
         dstSlice.mapPtr(0),
          levelData,
          elementCount,
          formatInfo->elementSize,
          pitchPerRow,
          pitchPerLayer);
        levelByteOffset += levelByteSize;

        readyMips.push_back(ReadyToCopyMip{
          /* .srcBuffer = */ dstSlice,
          /* .mipExtent = */ levelExtent,
          /* .mipLevel  = */ level - mipLevels_begin,
        });
      }

      return readyMips;
    }


    template<
      typename Allocator,
      std::enable_if_t<std::is_same_v<Allocator, RtxStagingRing> || 
                       std::is_same_v<Allocator, DxvkStagingBuffer>, int> = 0
    >
    ReadyToCopy makeStagingForTextureAsset(Allocator& allocator, const Rc<ManagedTexture>& tex, uint64_t generation) {
      ScopedCpuProfileZone();

      const auto [mip_begin, mip_end] = tex->calcRequiredMips_BeginEnd();

      DxvkBufferSlice stagingDst = allocator.alloc(
        CACHE_LINE_SIZE, 
        calcSizeForAsset(*tex->m_assetData, mip_begin, mip_end)
      );
      if (!stagingDst.defined()) {
        return {};
      }

      auto ready = ReadyToCopy{
        /* .dstTexture = */ tex,
        /* .mips       = */ dmaCopyDataToStaging(stagingDst,
                                                 *tex->m_assetData,
                                                 mip_begin,
                                                 mip_end),
        /* .mip_begin  = */ mip_begin,
        /* .mip_end    = */ mip_end,
        /* .stagingbuf = */ (RtxStagingRing*)(std::is_same_v<Allocator, RtxStagingRing> ? (void*)&allocator : nullptr),
        /* .generation = */ generation,
      };

      // Evict all but the tail
      for (uint32_t level = mip_begin;
        level < std::clamp<uint32_t>(mip_end, 0, tex->m_assetData->info().tailStartLevel()); ++level) {
        tex->m_assetData->evictCache(0, level);
      }

      // Release asset source to keep the number of open file low
      tex->m_assetData->releaseSource();
      return ready;
    }


    const char* makeDebugTextureName(const char* filename) {
      if (filename) {
        const char* lastSlash     = strrchr(filename, '/');
        const char* lastBackslash = strrchr(filename, '\\');
        const char* lastSeparator = (lastSlash > lastBackslash) ? lastSlash : lastBackslash;
        if (lastSeparator) {
          assert(*(lastSeparator + 1) != '\0');
          return lastSeparator + 1;
        }
      }
      return filename;
    }


    Rc<DxvkImageView> allocDeviceImage(
      DxvkDevice* device,
      const Rc<AssetData>& asset,
      DxvkImageCreateInfo desc,
      const uint32_t mipLevels_begin,
      const uint32_t mipLevels_end // non-inclusive
    ) {
      assert(mipLevels_begin < mipLevels_end);
      const uint32_t mipLevels = mipLevels_end - mipLevels_begin;

      desc.extent = util::computeMipLevelExtent(asset->info().extent, mipLevels_begin);
      desc.mipLevels = mipLevels;
      desc.layout = VK_IMAGE_LAYOUT_UNDEFINED;

#ifndef NDEBUG
      const char* debugName = makeDebugTextureName(asset->info().filename);
#else
      const char* debugName = "material texture";
#endif

      Rc<DxvkImage> imgAlloc = device->createImage(
        desc,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        DxvkMemoryStats::Category::RTXMaterialTexture,
        debugName);

      DxvkImageViewCreateInfo viewInfo{};
      {
        viewInfo.type = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        viewInfo.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.minLevel = 0;
        viewInfo.numLevels = mipLevels;
        viewInfo.minLayer = 0;
        viewInfo.numLayers = desc.numLayers;
        viewInfo.format = desc.format;
      }
      return device->createImageView(imgAlloc, viewInfo);
    }


    void copyStagingToDevice(DxvkContext* ctx,
                             DxvkBarrierSet& execBarriers,
                             DxvkBarrierSet& execAcquires,
                             const ReadyToCopy& ready) {
      Rc<DxvkCommandList> cmd = ctx->getCommandList();

      const Rc<DxvkImage>& image = ready.dstTexture->m_currentMipView->image();

      if (image->info().layout == VK_IMAGE_LAYOUT_UNDEFINED) {
        ctx->changeImageLayout(image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      }

      for (const ReadyToCopyMip& level : ready.mips) {

        const auto subresources = VkImageSubresourceLayers{
          VK_IMAGE_ASPECT_COLOR_BIT,
          level.mipLevel,
          0,
          image->info().numLayers,
        };
        assert(image->info().numLayers == ready.dstTexture->m_assetData->info().numLayers); // paranoia

        const auto stagingHandle = level.srcBuffer.getSliceHandle();

        // from DxvkContext::updateImage

        // Prepare the image layout. If the given extent covers
        // the entire image, we may discard its previous contents.
        auto subresourceRange = vk::makeSubresourceRange(subresources);
        {
          subresourceRange.aspectMask = image->formatInfo()->aspectMask;
        }

        ctx->prepareImage(execBarriers, image, subresourceRange);

        if (execBarriers.isImageDirty(image, subresourceRange, DxvkAccess::Write)) {
          execBarriers.recordCommands(cmd);
        }

        // Initialize the image if the entire subresource is covered
        VkImageLayout imageLayoutInitial = image->info().layout;
        VkImageLayout imageLayoutTransfer = image->pickLayout(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

        if (image->isFullSubresource(subresources, level.mipExtent)) {
          imageLayoutInitial = VK_IMAGE_LAYOUT_UNDEFINED;
        }

        if (imageLayoutTransfer != imageLayoutInitial) {
          execAcquires.accessImage(
            image,
            subresourceRange,
            imageLayoutInitial,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            imageLayoutTransfer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT);
        }

        execAcquires.recordCommands(cmd);

        // Copy contents of the staging buffer into the image.
        // Since our source data is tightly packed, we do not
        // need to specify any strides.
        VkBufferImageCopy region;
        {
          region.bufferOffset = stagingHandle.offset;
          region.bufferRowLength = 0;
          region.bufferImageHeight = 0;
          region.imageSubresource = subresources;
          region.imageOffset = { 0, 0, 0 };
          region.imageExtent = level.mipExtent;
        }

        cmd->cmdCopyBufferToImage(
          DxvkCmdBuffer::ExecBuffer,
          stagingHandle.handle,
          image->handle(),
          imageLayoutTransfer,
          1,
          &region);

        // Transition image back into its optimal layout
        execBarriers.accessImage(
          image,
          subresourceRange,
          imageLayoutTransfer,
          VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_ACCESS_TRANSFER_WRITE_BIT,
          image->info().layout,
          image->info().stages,
          image->info().access);

        cmd->trackResource<DxvkAccess::Read>(level.srcBuffer.buffer());
      }

      cmd->trackResource<DxvkAccess::Write>(ready.dstTexture->m_currentMipView);
    }


    void flushRtxIo(bool async) {
#ifdef WITH_RTXIO
      if (RtxIo::enabled()) {
        RtxIo::get().flush(async);
      }
#endif
    }


    template<typename T, typename Hasher, typename Predicate>
    void erase_if(std::unordered_set<T, Hasher>& target, Predicate eraseIfTrue) {
      for (auto first = target.begin(), last = target.end(); first != last;) {
        if (eraseIfTrue(*first)) {
          first = target.erase(first);
        } else {
          ++first;
        }
      }
    }


    template<typename T, typename Predicate>
    void erase_ifv(std::vector<T>& target, Predicate eraseIfTrue) {
      auto it = std::remove_if(target.begin(), target.end(), eraseIfTrue);
      auto r = target.end() - it;
      target.erase(it, target.end());
    }

    void releaseStagingReservation(const ReadyToCopy& ready) {
      if (ready.stagingbuf) {
        ready.stagingbuf->onSliceSubmitToCmd();
      }
    }


  } // unnamed namespace


  // AsyncRunner begin


  // Spawns a low-priority thread that loads files, allocates the staging memory for them with a fixed-size allocator,
  // and returns ready-to-copy mip-chains to the Vulkan thread.
  // Enforces strong limits on allocator and amount of textures sent to Vulkan thread, to avoid stutter.
  struct AsyncRunner {

    static constexpr uint32_t MAX_TEXTURE_UPLOADS_PER_FRAME = 32;

    explicit AsyncRunner(const Rc<DxvkDevice>& device)
      : m_ringbuf{ device, stagingBufferSize_Bytes() }
      , m_synchronousAlloc{ device, 4 * Megabytes }
      , m_requiresShutdown{ false }
      , m_thread{ dxvk::thread{ [this] { this->asyncLoop(); } } }
    {
      m_thread.set_priority(ThreadPriority::Lowest);
    }

    ~AsyncRunner() {
      if (!m_requiresShutdown.load()) {
        {
          // Both worker waits re-check m_requiresShutdown under their own mutex, so the flag is
          // published under both: a store made outside a wait mutex can land between a false
          // predicate and the worker sleeping, and the notify would then be dropped. The
          // ready-upload wait is otherwise only released by the render thread
          // (submitTexturesToDeviceLocal), which no longer runs during teardown.
          auto lProcess = std::unique_lock{ m_texturesToProcess_mutex };
          auto lReady = std::unique_lock{ m_readyTextures_mutex };
          m_requiresShutdown.store(true);
        }
        m_texturesToProcess_cond.notify_all();
        m_readyTextures_cond.notify_all();
      }
      if (m_thread.joinable()) {
        m_thread.join();
      }
    }

    AsyncRunner(const AsyncRunner&) = delete;
    AsyncRunner(AsyncRunner&&) noexcept = delete;
    AsyncRunner& operator=(const AsyncRunner&) = delete;
    AsyncRunner& operator=(AsyncRunner&&) noexcept = delete;

    void queueAdd(const Rc<ManagedTexture>& tex, bool allowAsync, uint64_t generation);
    std::vector<ReadyToCopy> retrieveReadyToUploadTextures();
    void invalidateBeforeGeneration(uint64_t generation);
    // NV-DXVK start: R13-F an upload of the texture still waiting for the render thread is replaced
    // by a synchronous one of the mips requested now; false if none waits (none, or on the worker)
    bool replaceReadyWithSync(const Rc<ManagedTexture>& tex, uint64_t generation);
    // NV-DXVK end

    dxvk::mutex m_assetInfoMutex{};

  private:
    void asyncLoop(); // boilerplate

  private:
    // has a limited budget, returns nothing if fails
    RtxStagingRing            m_ringbuf;

    // assumed to have an unlimited budget, never fails
    DxvkStagingBuffer         m_synchronousAlloc;

    std::atomic<bool>         m_requiresShutdown { false };
    std::atomic<uint64_t>     m_minValidGeneration { 1 };
    dxvk::thread              m_thread;

    dxvk::mutex               m_texturesToProcess_mutex;
    dxvk::condition_variable  m_texturesToProcess_cond;
    std::unordered_set<PendingTextureUpload, PendingTextureUploadHasher> m_texturesToProcess;

    dxvk::mutex               m_readyTextures_mutex;
    dxvk::condition_variable  m_readyTextures_cond;
    std::vector<ReadyToCopy>  m_readyTextures;
  };


  void AsyncRunner::queueAdd(const Rc<ManagedTexture>& tex, bool async, uint64_t generation) {
    assert(tex->m_state == ManagedTexture::State::kQueuedForUpload);
    const PendingTextureUpload upload { tex, generation };
    if (async) {
      assert(!m_requiresShutdown.load());
      auto l = std::unique_lock{ m_texturesToProcess_mutex };
      m_texturesToProcess.emplace(upload);
      m_texturesToProcess_cond.notify_one();
    } else {
      auto assetLock = std::unique_lock{ m_assetInfoMutex };
      auto l = std::unique_lock{ m_readyTextures_mutex };
      // In CI, we need to overwrite existing ready requests, never wait even a frame for textures that are kQueuedForUpload
      if (!RtxOptions::asyncAssetLoading() && tex->m_state == ManagedTexture::State::kQueuedForUpload) {
        erase_ifv(m_readyTextures, [&tex](const ReadyToCopy& r) {
          const bool replacesExistingUpload = r.dstTexture == tex;
          if (replacesExistingUpload) {
            releaseStagingReservation(r);
          }
          return replacesExistingUpload;
        });
        tex->m_state = ManagedTexture::State::kVidMem;
      }
      m_readyTextures.push_back(makeStagingForTextureAsset(m_synchronousAlloc, tex, generation));
      assert(m_readyTextures.back().dstTexture.ptr());
    }
  }

  // NV-DXVK start: R13-F as the CI path of queueAdd: the waiting upload's staging is given back and
  // the texture staged again with what it requests now (the render thread uploads it this frame)
  bool AsyncRunner::replaceReadyWithSync(const Rc<ManagedTexture>& tex, uint64_t generation) {
    auto assetLock = std::unique_lock{ m_assetInfoMutex };
    auto l = std::unique_lock{ m_readyTextures_mutex };
    bool replaced = false;
    erase_ifv(m_readyTextures, [&](const ReadyToCopy& r) {
      const bool same = r.dstTexture == tex;
      if (same) {
        releaseStagingReservation(r);
        replaced = true;
      }
      return same;
    });
    if (replaced) {
      m_readyTextures.push_back(makeStagingForTextureAsset(m_synchronousAlloc, tex, generation));
    }
    return replaced;
  }
  // NV-DXVK end

  void AsyncRunner::invalidateBeforeGeneration(uint64_t generation) {
    m_minValidGeneration.store(generation);

    {
      auto l = std::unique_lock{ m_assetInfoMutex };
    }
    {
      auto l = std::unique_lock{ m_texturesToProcess_mutex };
      erase_if(m_texturesToProcess, [generation](const PendingTextureUpload& upload) {
        return upload.generation < generation;
      });
    }
    {
      auto l = std::unique_lock{ m_readyTextures_mutex };
      erase_ifv(m_readyTextures, [generation](const ReadyToCopy& ready) {
        const bool isStale = ready.generation < generation;
        if (isStale) {
          releaseStagingReservation(ready);
        }
        return isStale;
      });
      m_readyTextures_cond.notify_all();
    }
  }


  std::vector<ReadyToCopy> AsyncRunner::retrieveReadyToUploadTextures() {
    auto l = std::unique_lock{ m_readyTextures_mutex };

    std::vector<ReadyToCopy> c = std::move(m_readyTextures);
    m_readyTextures_cond.notify_one();
    return c;
  }


  void AsyncRunner::asyncLoop() {
    env::setThreadName("rtx-texture-async");
    try {
      while (true) {
        if (m_requiresShutdown.load()) {
          break;
        }

        PendingTextureUpload itemToProcess{};
        {
          auto l = std::unique_lock{ m_texturesToProcess_mutex };

          m_texturesToProcess_cond.wait(l, [this]() {
            // proceed if non-empty, or if teardown has been requested
            return !m_texturesToProcess.empty() || m_requiresShutdown.load();
          });

          if (m_requiresShutdown.load()) {
            break;
          }

          if (!m_texturesToProcess.empty()) {
            itemToProcess = std::move(*m_texturesToProcess.begin());
            m_texturesToProcess.erase(m_texturesToProcess.begin());
          }
        }

        if (!itemToProcess.texture.ptr() || itemToProcess.generation < m_minValidGeneration.load()) {
          continue;
        }

        // wait a bit, to not over-commit texture uploads in a single frame
        {
          auto l = std::unique_lock{ m_readyTextures_mutex };
          m_readyTextures_cond.wait(l, [this]() {
            return m_readyTextures.size() < MAX_TEXTURE_UPLOADS_PER_FRAME || m_requiresShutdown.load();
          });
        }

        // Released by teardown rather than by the render thread draining uploads: drop the
        // item, nothing will ever consume it.
        if (m_requiresShutdown.load()) {
          break;
        }

        ReadyToCopy ready{};
        {
          {
            // we need to lock, as 'makeStagingForTextureAsset' need to access 'ManagedTexture::m_assetData'
            // which may be modified by other threads (e.g. file hot reload)
            auto lockAssetInfo = std::unique_lock{ m_assetInfoMutex };

            if (itemToProcess.generation < m_minValidGeneration.load()) {
              continue;
            }

            // NOTE: using a ring buffer to alloc staging memory;
            //       it has a high chance of alloc fail -- until other threads return
            //       memory back to the ring buffer (i.e. after finishing staging->vidmem copy)
            ready = makeStagingForTextureAsset(m_ringbuf, itemToProcess.texture, itemToProcess.generation);
          }

          while (!ready.dstTexture.ptr()) {
            // Ring memory is only recycled once submitted copies retire, which needs the
            // render thread; during teardown that never happens, so bail out instead of
            // spinning forever and wedging the join in ~AsyncRunner.
            if (m_requiresShutdown.load()) {
              return;
            }
            // alloc failed, retry after wait
            this_thread::yield();

            // repeat
            auto lockAssetInfo = std::unique_lock{ m_assetInfoMutex };
            if (itemToProcess.generation < m_minValidGeneration.load()) {
              break;
            }
            ready = makeStagingForTextureAsset(m_ringbuf, itemToProcess.texture, itemToProcess.generation);
          }
        }

        if (!ready.dstTexture.ptr() || ready.generation < m_minValidGeneration.load()) {
          releaseStagingReservation(ready);
          continue;
        }

        {
          auto l = std::unique_lock{ m_readyTextures_mutex };
          // Recheck while holding the destination queue lock. An invalidation can
          // happen after staging completes but before this thread reaches the queue.
          if (ready.generation < m_minValidGeneration.load()) {
            releaseStagingReservation(ready);
          } else {
            m_readyTextures.push_back(std::move(ready));
          }
        }
      }
    } catch (const DxvkError& e) {
      Logger::err(str::format("Exception on rtx-texture-async thread!"));
      Logger::err(e.message());
    }
  }


  // AsyncRunner end


  // AsyncRunner_RTXIO begin

  
#ifdef WITH_RTXIO
  // Spawns a separate thread that sends requests to RTXIO library,
  // needed to avoid situations when RTXIO blocks the Vulkan thread (calling thread).
  struct AsyncRunner_RTXIO {
    AsyncRunner_RTXIO(const AsyncRunner_RTXIO&) = delete;
    AsyncRunner_RTXIO(AsyncRunner_RTXIO&&) noexcept = delete;
    AsyncRunner_RTXIO& operator=(const AsyncRunner_RTXIO&) = delete;
    AsyncRunner_RTXIO& operator=(AsyncRunner_RTXIO&&) noexcept = delete;

    
    explicit AsyncRunner_RTXIO(const Rc<DxvkDevice>& device)
      : m_device{ device }
      , m_requiresShutdown{ false }
      , m_thread{ dxvk::thread{ [this] { this->asyncLoop(); } } }
      , m_texturesToProcess_count{ 0 }
      , m_requiresSyncFlush{ false }
    {
      m_thread.set_priority(ThreadPriority::Lowest);
    }


    ~AsyncRunner_RTXIO() {
      if (!m_requiresShutdown.load()) {
        {
          // Published under the mutex of the worker's only wait, so the notify below cannot be
          // dropped by a store that lands after the wait predicate was evaluated.
          auto l = std::unique_lock{ m_texturesToProcess_mutex };
          m_requiresShutdown.store(true);
        }
        m_texturesToProcess_cond.notify_all();
      }
      if (m_thread.joinable()) {
        m_thread.join();
      }
    }


    void syncPoint(bool blockUntilQueueIsEmpty) {
      if (blockUntilQueueIsEmpty) {
        while (m_texturesToProcess_count.load() != 0) {
          _mm_pause();
        }
      }

      if (blockUntilQueueIsEmpty || m_requiresSyncFlush) {
        // If there is any non-async request in flight,
        // dispatch the RTX IO job synchronously
        flushRtxIo(false);
        m_requiresSyncFlush = false;
      }
    }


    void queueAdd(const Rc<ManagedTexture>& tex, bool async, uint64_t generation) {
      assert(!m_requiresShutdown.load());
      assert(tex->m_state == ManagedTexture::State::kQueuedForUpload);
      if (!async) {
        m_requiresSyncFlush = true;
      }
      auto l = std::unique_lock{ m_texturesToProcess_mutex };
      m_texturesToProcess.emplace(PendingTextureUpload { tex, generation });
      m_texturesToProcess_count = uint32_t(m_texturesToProcess.size());
      m_texturesToProcess_cond.notify_one();
    }

    void invalidateBeforeGeneration(uint64_t generation) {
      m_minValidGeneration.store(generation);
      {
        auto l = std::unique_lock{ m_generationMutex };
      }
      {
        auto l = std::unique_lock{ m_texturesToProcess_mutex };
        erase_if(m_texturesToProcess, [generation](const PendingTextureUpload& upload) {
          return upload.generation < generation;
        });
        m_texturesToProcess_count = uint32_t(m_texturesToProcess.size());
      }
    }


    void asyncLoop() {
      env::setThreadName("rtx-texture-async-rtxio");
      try {
        while (true) {
          if (m_requiresShutdown.load()) {
            break;
          }
          if (!RtxIo::enabled()) {
            break;
          }

          PendingTextureUpload itemToProcess{};
          {
            auto l = std::unique_lock{ m_texturesToProcess_mutex };

            while (m_texturesToProcess.empty() && !m_requiresShutdown.load()) {
              m_texturesToProcess_cond.wait(l);

              l.unlock();
              flushRtxIo(true);
              l.lock();
            }

            if (m_requiresShutdown.load()) {
              break;
            }

            if (!m_texturesToProcess.empty()) {
              itemToProcess = std::move(*m_texturesToProcess.begin());
              m_texturesToProcess.erase(m_texturesToProcess.begin());
              m_texturesToProcess_count = uint32_t(m_texturesToProcess.size());
            }
          }

          if (!itemToProcess.texture.ptr() || itemToProcess.generation < m_minValidGeneration.load()) {
            continue;
          }

          auto generationLock = std::unique_lock{ m_generationMutex };
          if (itemToProcess.generation < m_minValidGeneration.load()) {
            continue;
          }

          const auto [mip_begin, mip_end] = itemToProcess.texture->calcRequiredMips_BeginEnd();
          auto rtxioDst = allocDeviceImage(m_device.ptr(),
                                           itemToProcess.texture->m_assetData,
                                           itemToProcess.texture->imageCreateInfo(),
                                           mip_begin,
                                           mip_end);
          uint64_t completionSyncpt = 0;
          const bool loaded = loadTextureRtxIo(itemToProcess.texture, rtxioDst, mip_begin, mip_end, completionSyncpt);

          if (!loaded) {
            // Marked failed when it is finalized, and only while its generation is current: a purge may reload it.
            Logger::err(str::format("RTX IO failed to load texture: ", itemToProcess.texture->m_assetData->info().filename));
          }

          {
            auto l = std::unique_lock{ m_waitingList_mutex };
            m_waitingList.push_back(ReadyToCopy_RTXIO{
              /* .dstTexture       = */ itemToProcess.texture,
              /* .rtxioDst         = */ rtxioDst,
              /* .mip_begin        = */ mip_begin,
              /* .mip_end          = */ mip_end,
              /* .completionSyncpt = */ completionSyncpt,
              /* .failed           = */ !loaded,
              /* .generation       = */ itemToProcess.generation,
            });
          }
        }
      } catch (const DxvkError& e) {
        Logger::err(str::format("Exception on rtx-texture-async-rtxio thread!"));
        Logger::err(e.message());
      }
    }


    bool finalizeReadyRtxioTextures(DxvkContext* ctx, uint64_t currentGeneration) {
      auto l_canBeRemovedFromWaiting = [ctx, currentGeneration](ReadyToCopy_RTXIO& ready) -> bool {
        // RTX IO writes rtxioDst until completionSyncpt, so the item keeps it referenced until then.
        if (!RtxIo::get().isComplete(ready.completionSyncpt)) {
          return false;
        }
        Rc<ManagedTexture>& tex = ready.dstTexture;
        if (ready.generation != currentGeneration || tex->m_state != ManagedTexture::State::kQueuedForUpload) {
          return true;
        }
        if (ready.failed) {
          // A failed load is never published.
          tex->m_state = ManagedTexture::State::kFailed;
          return true;
        }
        if (ctx) {
          if (ready.rtxioDst->image()->info().layout == VK_IMAGE_LAYOUT_UNDEFINED) {
            ctx->changeImageLayout(ready.rtxioDst->image(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          }
        }
        tex->m_currentMipView   = ready.rtxioDst;
        tex->m_currentMip_begin = ready.mip_begin;
        tex->m_currentMip_end   = ready.mip_end;
        tex->m_state = ManagedTexture::State::kVidMem;
        return true;
      };

      assert(dxvk::this_thread::get_id() != m_thread.get_id());
      if (!RtxIo::enabled()) {
        return false;
      }

      {
        auto l = std::unique_lock{ m_waitingList_mutex };

        // A later syncpoint bounds a read whose own syncpoint could not be queried,
        // so the item is not kept waiting forever.
        for (ReadyToCopy_RTXIO& ready : m_waitingList) {
          if (ready.completionSyncpt == RtxIo::kUnknownSyncpt) {
            ready.completionSyncpt = RtxIo::get().queryNextSyncpt();
          }
        }

        auto newend = std::remove_if(m_waitingList.begin(),
                                     m_waitingList.end(),
                                     l_canBeRemovedFromWaiting);
        const bool anyPromoted = (newend != m_waitingList.end());
        m_waitingList.erase(newend, m_waitingList.end());

        if (!m_waitingList.empty()) {
          // if anything is being waited, flushRtxIo on m_thread
          m_texturesToProcess_cond.notify_one();
        }
        return anyPromoted;
      }
    }

  private:
    Rc<DxvkDevice>                  m_device;
    std::atomic<bool>               m_requiresShutdown { false };
    std::atomic<uint64_t>           m_minValidGeneration { 1 };
    dxvk::thread                    m_thread;

    dxvk::mutex                     m_generationMutex;

    dxvk::mutex                     m_texturesToProcess_mutex;
    dxvk::condition_variable        m_texturesToProcess_cond;
    std::unordered_set<PendingTextureUpload, PendingTextureUploadHasher> m_texturesToProcess;
    std::atomic<uint32_t>           m_texturesToProcess_count;

    dxvk::mutex                     m_waitingList_mutex;
    std::vector<ReadyToCopy_RTXIO>  m_waitingList;

    bool m_requiresSyncFlush; // read-write only from a client thread
  };
#endif


  // AsyncRunner_RTXIO end


  // For each ManagedTexture, keep the data returned by the sampler feedback.
  // It smoothly accumulates the mipcount, trying to avoid spikes,
  // so that it can be further used to request a texture load from a disk.
  struct FeedbackAccum {
    uint32_t  frame;          // Frame when 'mipcount' member was changed.
    float     avgMipcount;    // A running average of all seen mipcount-s.
                              // Used as a smooth fallback, when there's VRAM budget pressure.
    uint8_t   mipcount;       // The max mipcount seen across frames.
  };

  namespace {
    float calcResolutionAndHistoryWeightForTexture(const FeedbackAccum& x, const uint32_t& curframe) {
      uint32_t framediff = (curframe >= x.frame) ? curframe - x.frame : 0;
      float fr_weight = 1.F / (1.F + framediff);

      // need relative mip count? divide by asset_mipcount?
      float mip_weight = float(std::min(x.mipcount, MAX_MIPS)) / float(MAX_MIPS);

      assert(fr_weight >= 0 && fr_weight <= 1);
      assert(mip_weight >= 0 && mip_weight <= 1);

      return (2.0f * mip_weight) + (1.0f * fr_weight);
    }
  } // unnamed namespace


  constexpr VkDeviceSize MiBPerGiB = 1024;
  // Remix needs at least two frames to completely evict the demoted textures.
  // After a global texture demotion event, texture manager will delay future texture promotions
  // by this number of frames to make sure the previously used memory is released and there
  // will be no overcommit.
  constexpr uint32_t kPromotionDelayFrames = 2;

  RtxTextureManager::RtxTextureManager(DxvkDevice* pDevice)
    : CommonDeviceObject(pDevice)
    , m_asyncThread{}
    , m_asyncThread_rtxio{}
  {
    m_sf.m_related = new uint16_t[SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * SAMPLER_FEEDBACK_RELATED_PER_TEX];
    m_sf.m_noisyMipcount = new uint8_t[SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT]{ /* zero-init */ };
    m_sf.m_accumulatedMipcount = new FeedbackAccum[SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT]{ /* zero-init */ };
    m_sf.m_cachedAssetMipcount = new uint8_t[SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT]{ /* zero-init */ };
    m_sf.m_cachedGpubuf = new uint32_t[SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT]; // NO zero-init

    // SAMPLER_FEEDBACK_INVALID must be 0xFFFF (all-0xFF bytes) for memset to fill
    // each uint16_t slot with the correct sentinel value.
    static_assert(SAMPLER_FEEDBACK_INVALID == UINT16_MAX, "SAMPLER_FEEDBACK_INVALID must be 0xFFFF for memset fill to be correct");
    memset(m_sf.m_related, 0xFF, SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * SAMPLER_FEEDBACK_RELATED_PER_TEX * sizeof(m_sf.m_related[0]));

    FileWatch::get().setTextureManager(this);
  }

  void RtxTextureManager::startAsync() {
    if (RtxIo::enabled()) {
      m_asyncThread_rtxio = new AsyncRunner_RTXIO{ m_device };
    } else {
      m_asyncThread = new AsyncRunner{ m_device };
    }
  }

  RtxTextureManager::~RtxTextureManager() {
    releaseFullDetailFeedback();
    FileWatch::get().clearTextureManager(this);
    // NV-DXVK start: R13 the listed textures go with this manager
    g_restoringPreloads.clear();
    // NV-DXVK end
    // NV-DXVK start: R13-F their images must not outlive the device
    g_firstDrawPending.clear();
    // NV-DXVK end

    delete m_sf.m_cachedGpubuf;
    delete m_sf.m_cachedAssetMipcount;
    delete m_sf.m_accumulatedMipcount;
    delete m_sf.m_noisyMipcount;
    delete m_sf.m_related;
    delete m_asyncThread;
    delete m_asyncThread_rtxio;
  }

  static ManagedTexture::State processManagedTextureState(ManagedTexture* tex) {
    assert(tex != nullptr);
    if (tex->m_state == ManagedTexture::State::kFailed) {
      tex->requestMips(0);
      return ManagedTexture::State::kFailed;
    }
    return tex->m_state;
  }

  void RtxTextureManager::scheduleTextureLoad(const Rc<ManagedTexture>& texture, bool async, bool forceUnload) {
    if (!texture.ptr()) {
      return;
    }

    const auto managedState = processManagedTextureState(texture.ptr());
    if (managedState == ManagedTexture::State::kQueuedForUpload) {
      // Texture is in the async thread processing queue, leave it
      return;
    }
    // A failed texture keeps its previous view. Only a forced load (hot reload) retries it.
    if (managedState == ManagedTexture::State::kFailed && !forceUnload) {
      return;
    }
    // If not forced, we can early-out if mip count is already satisfied
    if (!forceUnload) {
      if (managedState == ManagedTexture::State::kVidMem) {
        // If uploaded to GPU, check if requested amount of mips is the same
        if (texture->hasUploadedMips(texture->m_requestedMips, true)) {
          return;
        }
      }
    }

    if (RtxOptions::alwaysWaitForAsyncTextures()) {
      async = false;
    }

    texture->m_state = ManagedTexture::State::kQueuedForUpload;
    const uint64_t generation = m_uploadGeneration.current();
    if (m_asyncThread) {
      m_asyncThread->queueAdd(texture, async, generation);
    } else if (m_asyncThread_rtxio) {
      m_asyncThread_rtxio->queueAdd(texture, async, generation);
    } else {
      assert(0);
    }
  }

  void RtxTextureManager::submitTexturesToDeviceLocal(DxvkContext* ctx,
                                                      DxvkBarrierSet& execBarriers,
                                                      DxvkBarrierSet& execAcquires) {
    ScopedCpuProfileZoneN("Textures: upload to device");

    if (m_asyncThread) {
      for (const ReadyToCopy& ready : m_asyncThread->retrieveReadyToUploadTextures()) {
        const Rc<ManagedTexture>& tex = ready.dstTexture;

        if (!m_uploadGeneration.isCurrent(ready.generation)
         || tex->m_state != ManagedTexture::State::kQueuedForUpload) {
          releaseStagingReservation(ready);
          continue;
        }

        tex->m_currentMipView = allocDeviceImage(m_device,
                                                 tex->m_assetData,
                                                 tex->imageCreateInfo(),
                                                 ready.mip_begin,
                                                 ready.mip_end);
        tex->m_currentMip_begin = ready.mip_begin;
        tex->m_currentMip_end   = ready.mip_end;

        copyStagingToDevice(ctx, execBarriers, execAcquires, ready);
        if (ready.stagingbuf) {
          ready.stagingbuf->onSliceSubmitToCmd();
        }

        tex->m_state = ManagedTexture::State::kVidMem;
      }
    } else if (m_asyncThread_rtxio) {
      m_asyncThread_rtxio->syncPoint(RtxOptions::alwaysWaitForAsyncTextures());
      m_asyncThread_rtxio->finalizeReadyRtxioTextures(ctx, m_uploadGeneration.current());
    }
  }

  void RtxTextureManager::addTexture(const TextureRef& inputTexture, uint16_t associatedFeedbackStamp, bool async, uint32_t& textureIndexOut) {
    if (!inputTexture.isValid()) {
      return;
    }

    textureIndexOut = m_textureCache.track(inputTexture);

    constexpr uint32_t kInvalidSurfaceTextureIndex = 0xFFFFu;
    if (textureIndexOut == kInvalidSurfaceTextureIndex || textureIndexOut >= m_textureCache.getTotalCount()) {
      return;
    }
    const TextureRef& texRef = m_textureCache.at(textureIndexOut);
    if (!texRef.isValid()) {
      return;
    }
    const Rc<ManagedTexture>& tex = texRef.getManagedTexture();
    if (tex == nullptr) {
      return;
    }
    // NV-DXVK start: R13 every consumer tracks through here, also those that do not retain the
    // texture (the terrain baker): a preload in use this frame does not give way
    tex->m_lastTrackedFrame = m_device->getCurrentFrameId();
    // NV-DXVK end

    // NV-DXVK start: R19 a user asked for a stronger preload since the texture was made (the asset cache
    // shares it): it becomes that preload now, as one drawn for the first time, pinned and whole from
    // this frame (below). Only a pinned request also stops it from giving way under pressure.
    const uint8_t preloadRequest = tex->m_preloadRequest.load(std::memory_order_acquire);
    if (preloadRequest > tex->m_preloadStrength) {
      tex->m_preloadStrength = preloadRequest;
      tex->m_preloadYields = PreloadStrength(preloadRequest) != PreloadStrength::Pinned;
      if (!tex->m_preloadOnFirstDraw) {
        tex->m_preloadOnFirstDraw = true;
        g_firstDrawWaiting.fetch_add(1);
        g_firstDrawWaitingBytes.fetch_add(int64_t(calcSizeForAsset(*tex->m_assetData, 0, tex->m_assetData->info().mipLevels)));
      }
    }
    // NV-DXVK end
    // NV-DXVK start: R13-F a material's preload that waited for its first draw is whole from this frame
    if (tex->m_preloadOnFirstDraw) {
      loadPreloadOnFirstDraw(tex);
    }
    // NV-DXVK end

    if (!async || RtxOptions::TextureManager::neverDowngradeTextures()) {
      tex->m_needsReloadAfterPurge.store(false);
      tex->m_canDemote = false;
      tex->requestMips(MAX_MIPS);
      scheduleTextureLoad(tex, false);
      return;
    }
    // Scene purges deliberately retain ManagedTexture objects because cached
    // replacement materials keep TextureRefs to them across map loads. Those
    // materials do not pass through preloadTextureAsset() again, so re-arm the
    // initial mip upload when the cached texture is first rebound in a new scene.
    if (tex->m_needsReloadAfterPurge.exchange(false)) {
      tex->requestMips(1);
      scheduleTextureLoad(tex, false);
    }

    updateSamplerFeedback(tex, associatedFeedbackStamp);
  }

  // NV-DXVK start: R13-F
  void RtxTextureManager::loadPreloadOnFirstDraw(const Rc<ManagedTexture>& tex) {
    // As a preload at mod load: pinned, every mip requested, staged synchronously. The upload goes
    // with this frame's others (submitTexturesToDeviceLocal, before the scene is built and traced),
    // so the frame that first draws the material already samples the whole chain.
    tex->m_preloadOnFirstDraw = false;
    tex->m_needsReloadAfterPurge.store(false);
    tex->m_canDemote = false;
    tex->requestMips(MAX_MIPS);
    // A load in flight makes scheduleTextureLoad leave the texture alone. The mod's own load of the
    // smallest mips still waits for the render thread when the material is drawn in the frame its
    // mod loaded: it is replaced by a load of every mip, uploaded with this frame's. Any other (a
    // load on the worker thread) is listed, and the next frames finish it (garbageCollection).
    const bool loadInFlight = tex->m_state.load() == ManagedTexture::State::kQueuedForUpload;
    const auto start = std::chrono::steady_clock::now();
    bool queued = true;
    if (!loadInFlight) {
      scheduleTextureLoad(tex, false);
    } else {
      queued = m_asyncThread && m_asyncThread->replaceReadyWithSync(tex, m_uploadGeneration.current());
    }
    const double stagingMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (!queued) {
      g_firstDrawPending.push_back(tex);
    }

    const size_t bytes = calcSizeForAsset(*tex->m_assetData, 0, tex->m_assetData->info().mipLevels);
    g_firstDrawWaiting.fetch_sub(1);
    g_firstDrawWaitingBytes.fetch_sub(int64_t(bytes));
    ++g_firstDrawLoaded;
    g_firstDrawLoadedBytes += bytes;
    ++g_firstDrawFrame.textures;
    g_firstDrawFrame.bytes += bytes;
    g_firstDrawFrame.stagingMs += stagingMs;
  }
  // NV-DXVK end

  void RtxTextureManager::updateSamplerFeedback(const Rc<ManagedTexture>& tex, uint16_t associatedFeedbackStamp) {
    m_sf.associate(
      RtxOptions::TextureManager::samplerFeedbackEnable() ? associatedFeedbackStamp : SAMPLER_FEEDBACK_INVALID,
      tex->m_samplerFeedbackStamp
    );
  }

  void RtxTextureManager::assertAllRefCountsZero() {
    auto ls = std::unique_lock{ m_sf.m_idToTexture_mutex };
    for (const auto& tex : m_sf.m_idToTexture) {
      if (tex != nullptr && tex->m_refCount != 0) {
        Logger::err(str::format("[RTX] assertAllRefCountsZero: texture stamp ", tex->m_samplerFeedbackStamp,
          " has ref count ", tex->m_refCount, " after all instances destroyed (retain/release mismatch)"));
        assert(false && "assertAllRefCountsZero: non-zero ref count after instance destruction");
        tex->m_refCount = 0;
      }
    }

    const uint32_t remaining = m_retainedCount.load(std::memory_order_relaxed);
    if (remaining != 0) {
      Logger::err(str::format("[RTX] assertAllRefCountsZero: m_retainedCount is ", remaining,
        " after all per-texture ref counts were zeroed (0<->1 transition tracking is broken)"));
      assert(false && "assertAllRefCountsZero: m_retainedCount inconsistent with per-texture ref counts");
      m_retainedCount.store(0, std::memory_order_relaxed);
    }
  }

  void RtxTextureManager::retainTexture(uint32_t textureIndex) {
    // forEachTextureIndex on RtSurfaceMaterial yields kSurfaceMaterialInvalidTextureIndex
    // (0xFFFFu) for unset texture slots, and in-range indices can point to TextureRefs whose
    // ManagedTexture is still null (loading in progress). Both cases are silent no-ops.
    if (textureIndex >= m_textureCache.getTotalCount()) {
      if (textureIndex != kSurfaceMaterialInvalidTextureIndex) {
        Logger::err(str::format("[RTX] retainTexture: index ", textureIndex,
          " out of range (cache size ", m_textureCache.getTotalCount(),
          "; texture cache is inconsistent with surface material cache"));
        assert(false && "retainTexture: index out of range");
      }
      return;
    }
    const Rc<ManagedTexture>& tex = m_textureCache.at(textureIndex).getManagedTexture();
    if (tex == nullptr) {
      // Game texture: count the binding, so the slot is only kept after the game destroys the
      // texture while an instance still samples it.
      if (m_textureCache.at(textureIndex).getImageView() != nullptr) {
        if (m_gameTextureBindings.size() <= textureIndex) {
          m_gameTextureBindings.resize(m_textureCache.getTotalCount(), 0);
        }
        ++m_gameTextureBindings[textureIndex];
      }
      return;
    }
    if (tex->m_refCount < 0) {
      Logger::err(str::format("[RTX] retainTexture: index ", textureIndex,
        " has negative ref count ", tex->m_refCount,
        "; resetting to 0 so subsequent retains are counted correctly"));
      assert(false && "retainTexture: negative ref count from prior underflow");
      tex->m_refCount = 0;
    }
    if (tex->m_refCount++ == 0) {
      m_retainedCount.fetch_add(1, std::memory_order_relaxed);
    }
  }

  void RtxTextureManager::releaseTexture(uint32_t textureIndex) {
    // Out-of-bounds is silently expected after SceneManager::clear() clears the texture
    // cache before all instance destroy events fire; in that case the release is a no-op.
    if (textureIndex >= m_textureCache.getTotalCount()) {
      return;
    }
    const Rc<ManagedTexture>& tex = m_textureCache.at(textureIndex).getManagedTexture();
    if (tex == nullptr) {
      if (textureIndex < m_gameTextureBindings.size() && m_gameTextureBindings[textureIndex] > 0) {
        --m_gameTextureBindings[textureIndex];
      }
      return;
    }
    if (tex->m_refCount <= 0) {
      Logger::err(str::format("[RTX] releaseTexture: ref count underflow at index ", textureIndex,
        " (count is ", tex->m_refCount, "; mismatched retainTexture/releaseTexture calls)"));
      assert(false && "releaseTexture: ref count underflow");
      return;
    }
    if (--tex->m_refCount == 0) {
      m_retainedCount.fetch_sub(1, std::memory_order_relaxed);
    }
  }

  void RtxTextureManager::releaseApplicationReleasedTextures(std::vector<uint32_t>& boundSlots) {
    // Scan only after the game destroyed a texture, or while destroyed ones are still bound.
    const uint64_t epoch = DxvkImage::applicationReleaseEpoch();
    if (epoch == m_scannedApplicationReleaseEpoch && !m_hasBoundReleasedGameTextures) {
      return;
    }
    m_scannedApplicationReleaseEpoch = epoch;
    m_hasBoundReleasedGameTextures = false;

    const std::vector<TextureRef>& slots = m_textureCache.getObjectTable();
    for (uint32_t i = 0; i < slots.size(); i++) {
      // Copy: free() resets the slot, and this keeps the view valid until the end of the iteration.
      const TextureRef texture = slots[i];
      const DxvkImageView* view = texture.getImageView();
      if (texture.getManagedTexture().ptr() != nullptr || view == nullptr || !view->image()->isApplicationReleased()) {
        continue;
      }
      if (i < m_gameTextureBindings.size() && m_gameTextureBindings[i] > 0) {
        // Still rendered by a bound instance: keep it until that instance rebinds or goes away.
        boundSlots.push_back(i);
        m_hasBoundReleasedGameTextures = true;
        continue;
      }
      // No bound instance samples this slot, so it can be reused for another texture.
      m_textureCache.free(texture);
    }
  }


  void RtxTextureManager::clear() {
    ScopedCpuProfileZone();
    releaseFullDetailFeedback();

    // Only demote textures when we're actually over budget.
    // If we're under budget, there's no reason to demote - keep textures in VRAM
    // so they're ready when the scene returns (e.g., after closing a menu).
    if (isOverTextureBudget(m_device)) {
      manageBudgetWithPriority();
    }

    // Reset sampler feedback relationships so they are rebuilt from scratch by the next
    // dynamic frame rather than carrying over stale groupings from the old scene.
    // SAMPLER_FEEDBACK_INVALID must be 0xFFFF (all-0xFF bytes) for memset to fill
    // each uint16_t slot with the correct sentinel value.
    static_assert(SAMPLER_FEEDBACK_INVALID == UINT16_MAX, "SAMPLER_FEEDBACK_INVALID must be 0xFFFF for memset fill to be correct");
    memset(m_sf.m_related, 0xFF, SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * SAMPLER_FEEDBACK_RELATED_PER_TEX * sizeof(m_sf.m_related[0]));

    m_textureCache.clear();
    m_gameTextureBindings.clear();
    m_hasBoundReleasedGameTextures = false;
    ++m_textureCacheGeneration;
  }

  size_t RtxTextureManager::purgeResidentTextures() {
    ScopedCpuProfileZone();

    const uint64_t generation = m_uploadGeneration.invalidate();
    if (m_asyncThread) {
      m_asyncThread->invalidateBeforeGeneration(generation);
    }
    if (m_asyncThread_rtxio) {
      m_asyncThread_rtxio->invalidateBeforeGeneration(generation);
    }

    size_t purgedTextureCount = 0;
    {
      // The asset map also contains textures that could not receive a sampler
      // feedback slot, so use it as the authoritative residency list.
      auto l = std::unique_lock{ m_assetHashToTextures_mutex };
      for (const auto& [assetHash, texture] : m_assetHashToTextures) {
        if (!texture.ptr()) {
          continue;
        }

        purgedTextureCount += texture->m_currentMipView.ptr() != nullptr;
        texture->m_currentMipView = nullptr;
        texture->m_currentMip_begin = 0;
        texture->m_currentMip_end = 0;
        texture->m_requestedMips.store(0);
        texture->m_state.store(ManagedTexture::State::kInitialized);
        texture->m_needsReloadAfterPurge.store(true);
      }
    }

    {
      auto ls = std::unique_lock{ m_sf.m_idToTexture_mutex };
      static_assert(SAMPLER_FEEDBACK_INVALID == UINT16_MAX,
        "SAMPLER_FEEDBACK_INVALID must be 0xFFFF for memset fill to be correct");
      memset(m_sf.m_related, 0xFF,
        SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * SAMPLER_FEEDBACK_RELATED_PER_TEX * sizeof(m_sf.m_related[0]));
      memset(m_sf.m_noisyMipcount, 0,
        SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * sizeof(m_sf.m_noisyMipcount[0]));
      memset(m_sf.m_accumulatedMipcount, 0,
        SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * sizeof(m_sf.m_accumulatedMipcount[0]));
      memset(m_sf.m_cachedAssetMipcount, 0,
        SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * sizeof(m_sf.m_cachedAssetMipcount[0]));
      memset(m_sf.m_cachedGpubuf, 0,
        SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT * sizeof(m_sf.m_cachedGpubuf[0]));
      m_sf.m_cachedAssetMipcount_length = 0;
    }

    {
      auto lockRequestsList = std::unique_lock{ m_hotreloadMutex };
      m_hotreloadRequests.clear();
    }

    m_wasTextureBudgetPressure = false;
    g_streamedTextures_usedBytes = 0;
    m_textureCache.clear();
    m_gameTextureBindings.clear();
    m_hasBoundReleasedGameTextures = false;
    ++m_textureCacheGeneration;

    return purgedTextureCount;
  }

  void RtxTextureManager::requestHotReload(const Rc<ManagedTexture>& tex) {
    if (!RtxOptions::TextureManager::hotReload()) {
      return;
    }
    if (!m_asyncThread) {
      ONCE(Logger::err("filewatch: hot reload is not available with RTX IO. Only raw native filesystem is supported."));
      return;
    }
    if (!tex.ptr()) {
      return;
    }
    auto lockRequestsList = std::unique_lock{ m_hotreloadMutex };
    m_hotreloadRequests.insert(tex);
  }

  namespace {
    struct FileReadLock {
      explicit FileReadLock(const char* filepath) {
        m_handle = CreateFileA(
          filepath, //
          GENERIC_READ,
          FILE_SHARE_READ, // others can read
          nullptr,
          OPEN_EXISTING,
          FILE_ATTRIBUTE_NORMAL,
          nullptr
        );
      }
      ~FileReadLock() {
        if (m_handle && m_handle != INVALID_HANDLE_VALUE) {
          CloseHandle(m_handle);
        }
      }
      bool otherProcessIsWriting() const {
        return !m_handle || m_handle == INVALID_HANDLE_VALUE;
      }
    private:
      HANDLE m_handle{};
    };
  }

  void RtxTextureManager::processAllHotReloadRequests() {
    if (!RtxOptions::TextureManager::hotReload()) {
      return;
    }
    if (!m_asyncThread) {
      return;
    }
    auto lockRequestsList = std::unique_lock{ m_hotreloadMutex };
    if (m_hotreloadRequests.empty()) {
      return;
    }

    // iterate destructively
    for (auto it = m_hotreloadRequests.begin(); it != m_hotreloadRequests.end();) {
      const Rc<ManagedTexture>& tex = *it;

      const char* filepath = tex->m_assetData->info().filename;
      if (!filepath || filepath[0] == '\0') {
        it = m_hotreloadRequests.erase(it); // pop request
        continue;
      }

      // try lock the file for reading, to ensure that other processes are not writing into it
      FileReadLock fileReadLock = FileReadLock{ filepath };
      if (fileReadLock.otherProcessIsWriting()) {
        // skip and try to check request in the next frame,
        // i.e. wait for full file write from other process
        // NOTE: this keeps the request in 'm_hotreloadRequests'
        ++it;
        continue;
      }

      // NOTE: FileReadLock opened a file FILE_SHARE_READ, so asset manager's 'fopen' call should succeed
      auto newAssetData = AssetDataManager::get().findAsset(filepath, true);
      if (!newAssetData.ptr()) {
        // file doesn't exist
        it = m_hotreloadRequests.erase(it); // pop request
        continue;
      }

      {
        // stall async texture streaming thread while this thread
        // is patching up the file header information ('ManagedTexture::m_assetData')
        auto lockAssetInfo = std::unique_lock{ m_asyncThread->m_assetInfoMutex };
        tex->setAssetData(newAssetData);
        tex->requestMips(0);
      }
      // Scheduled after the lock is released: the synchronous upload path takes
      // m_assetInfoMutex itself, and dxvk::mutex is not recursive.
      constexpr bool forceUnload = true; // do not check current mip count
      scheduleTextureLoad(tex, false, forceUnload );

      it = m_hotreloadRequests.erase(it); // pop request
    }
  }

  void RtxTextureManager::requestFullDetailFeedback(uint32_t textureIndex, uint16_t stamp) {
    if (textureIndex < m_textureCache.getTotalCount()
        && m_textureCache.at(textureIndex).getManagedTexture() != nullptr
        && m_fullDetailFeedbackTextures.emplace(textureIndex, stamp).second) {
      retainTexture(textureIndex);
    }
  }

  void RtxTextureManager::releaseFullDetailFeedback() {
    for (const auto& entry : m_fullDetailFeedbackTextures) {
      releaseTexture(entry.first);
    }
    m_fullDetailFeedbackTextures.clear();
  }

  void RtxTextureManager::prepareSamplerFeedback(DxvkContext* ctx) {
    auto& res = ctx->getCommonObjects()->getResources().getRaytracingOutput();

    // reset device-local sampler feedback buffer
    const auto bytesToClear = m_sf.m_idToTexture_count.load() * sizeof(uint32_t);

    // Note: Only clear the buffer when a non-zero clear size is requested (as Vulkan
    // does not allow for zero-sized clears).
    if (bytesToClear != 0) {
      ctx->clearBuffer(
        res.m_samplerFeedbackDevice,
        0, 
        bytesToClear,
        UINT32_MAX  // to find min during the rendering
      );
    }
    // Particle masks run before this reset, so seed their demand here rather than in the spawn shader.
    for (const auto& entry : m_fullDetailFeedbackTextures) {
      const VkDeviceSize offset = VkDeviceSize(entry.second) * sizeof(uint32_t);
      if (entry.second != SAMPLER_FEEDBACK_INVALID && offset < bytesToClear) {
        ctx->clearBuffer(res.m_samplerFeedbackDevice, offset, sizeof(uint32_t), 0);
      }
    }
  }

  void RtxTextureManager::copySamplerFeedbackToHost(DxvkContext* ctx) {
    auto& res = ctx->getCommonObjects()->getResources().getRaytracingOutput();

    const auto frameid = m_device->getCurrentFrameId();

    const auto curframe = frameid % std::size(res.m_samplerFeedbackReadback);
    const auto prevframe = (frameid + (std::size(res.m_samplerFeedbackReadback) - 1)) % std::size(res.m_samplerFeedbackReadback);
    const auto bytesToCopy = m_sf.m_idToTexture_count.load() * sizeof(uint32_t);

    // Note: Only copy the buffer when a non-zero copy size is requested (as Vulkan
    // does not allow for zero-sized copies).
    if (bytesToCopy != 0) {
      ctx->copyBuffer(
        res.m_samplerFeedbackReadback[curframe],
        0,
        res.m_samplerFeedbackDevice,
        0,
        bytesToCopy);
    }

    {
      const uint32_t* gpuAccessedMips_safeToReadOnHost =
        (const uint32_t*)res.m_samplerFeedbackReadback[prevframe]->mapPtr(0); // approximately...

      garbageCollection(gpuAccessedMips_safeToReadOnHost);
    }
  }

  bool SamplerFeedback::associate(uint16_t stampWithList, uint16_t stampToAdd) {
    assert(stampToAdd != SAMPLER_FEEDBACK_INVALID);
    if (stampWithList == SAMPLER_FEEDBACK_INVALID) {
      return false;
    }
    // no need to add to itself
    if (stampWithList == stampToAdd) {
      return true;
    }
    uint16_t* listOfRelatedStamps = &m_related[ptrdiff_t{ stampWithList } * SAMPLER_FEEDBACK_RELATED_PER_TEX];
    for (uint8_t i = 0; i < SAMPLER_FEEDBACK_RELATED_PER_TEX; i++) {
      // if entry exists
      if (listOfRelatedStamps[i] == stampToAdd) {
        return true;
      }
      // add, if not
      if (listOfRelatedStamps[i] == SAMPLER_FEEDBACK_INVALID) {
        listOfRelatedStamps[i] = stampToAdd;
        return true;
      }
    }
    return false;
  }

  uint32_t SamplerFeedback::fetchNoisyMipCounts(const uint32_t* src_gpubuf) {
    uint32_t textureCount;
    {
      auto ls = std::unique_lock{ m_idToTexture_mutex };

      textureCount = uint32_t(m_idToTexture.size());
      if (textureCount == 0) {
        return 0;
      }

      // optimize access to asset's mipcount, to avoid pointer chase via ManagedTexture,
      // improves cache efficiency
      if (m_cachedAssetMipcount_length != textureCount) {
        memset(m_cachedAssetMipcount, 0, textureCount * sizeof(m_cachedAssetMipcount[0]));
        m_cachedAssetMipcount_length = uint32_t(textureCount);
        for (uint32_t stamp = 0; stamp < textureCount; stamp++) {
          const Rc<ManagedTexture>& tex = m_idToTexture[stamp];
          assert(stamp == tex->m_samplerFeedbackStamp);
          if (tex.ptr()) {
            m_cachedAssetMipcount[stamp] = uint8_t(std::min(tex->m_assetData->info().mipLevels, uint32_t(MAX_MIPS)));
          }
        }
      }
    }

    // Shadow memory to reduce random access via DMA
    memcpy(m_cachedGpubuf, src_gpubuf, textureCount * sizeof(uint32_t));

    // Reset to zero to find a max value for each texture in 'src_gpubuf'
    memset(m_noisyMipcount, 0, textureCount * sizeof(m_noisyMipcount[0]));
    for (uint32_t stamp = 0; stamp < textureCount; stamp++) {
      uint8_t newMipCount;
      {
        const uint32_t assetMipCount = m_cachedAssetMipcount[stamp];

        const uint32_t mipAccessed = std::min(m_cachedGpubuf[stamp], assetMipCount);
        newMipCount = uint8_t(assetMipCount - mipAccessed);
      }
      m_noisyMipcount[stamp] = std::max(m_noisyMipcount[stamp], newMipCount);
    }

    // A single stamp can be associated with many other stamps (SAMPLER_FEEDBACK_RELATED_PER_TEX).
    // (Because sampler feedback is decided on an albedo texture,
    // so expand the mip count of albedo onto roughness, emissive and other textures)
    for (uint32_t stamp = 0; stamp < textureCount; stamp++) {
      uint16_t* listOfRelatedStamps = &m_related[stamp * SAMPLER_FEEDBACK_RELATED_PER_TEX];
      if (listOfRelatedStamps[0] == SAMPLER_FEEDBACK_INVALID) {
        continue;
      }
      const auto newMipCount = m_noisyMipcount[stamp];

      for (uint8_t i = 0; i < SAMPLER_FEEDBACK_RELATED_PER_TEX; i++) {
        uint16_t stampOfRelated = listOfRelatedStamps[i];
        if (stampOfRelated == SAMPLER_FEEDBACK_INVALID) {
          break; // end of list
        }
        m_noisyMipcount[stampOfRelated] = std::max(m_noisyMipcount[stampOfRelated], newMipCount);
      }
    }

    return textureCount;
  }

#define FRAMES_TO_DETAIN 60

  void SamplerFeedback::accumulateMipCounts(uint32_t len, uint32_t curframe, bool canReset) {
    for (uint32_t stamp = 0; stamp < len; stamp++) {
      FeedbackAccum& accum = m_accumulatedMipcount[stamp];

      const auto new_mipcount = m_noisyMipcount[stamp];

      if (new_mipcount != 0) {
        if (new_mipcount >= accum.mipcount) {
          accum.frame = curframe;
          accum.mipcount = new_mipcount;
        }
        // Average only the frames that sampled the texture: frames without feedback would pull it to 0.
        accum.avgMipcount = (float(new_mipcount) + accum.avgMipcount) * 0.5f;
      }

      // Reset only on frames with feedback: a refreshed frame on an unsampled texture would raise its priority again.
      if (canReset && new_mipcount != 0) {
        assert(curframe >= accum.frame);
        if (curframe - accum.frame > FRAMES_TO_DETAIN) {
          accum.frame = curframe;
          accum.mipcount = (uint8_t)std::clamp(accum.avgMipcount, 0.f, float(MAX_MIPS));
        }
      }
    }
  }

  void RtxTextureManager::garbageCollection(const uint32_t* gpuAccessedMips) {
    ScopedCpuProfileZone();

    const auto curframe = m_device->getCurrentFrameId();

    uint32_t sfTextureCount = m_sf.fetchNoisyMipCounts(gpuAccessedMips);
    m_sf.accumulateMipCounts(sfTextureCount, curframe, m_wasTextureBudgetPressure);
    m_wasTextureBudgetPressure = false;

    
    // A texture is settled when its mip request is unchanged and those mips are queued or uploaded.
    // requestMips and scheduleTextureLoad would not change a settled texture, so the pass skips them.
    auto isSettled = [](const ManagedTexture& tex, uint32_t mips) {
      const uint8_t requested = uint8_t(std::clamp<uint32_t>(mips, 1, MAX_MIPS)); // as requestMips() stores it
      const ManagedTexture::State state = tex.m_state;
      return tex.m_requestedMips == requested &&
             (state == ManagedTexture::State::kQueuedForUpload ||
              (state == ManagedTexture::State::kVidMem && tex.hasUploadedMips(requested, true)));
    };

    // A sampler feedback texture with its sort weight, computed once rather than in every sort comparison.
    struct PrioritizedTexture {
      float           weight;
      uint16_t        stamp;
      ManagedTexture* tex;
    };
    static auto prioritylist = std::vector<PrioritizedTexture>{};
    static auto checkonlyframes = std::vector<ManagedTexture*>{};
    // NV-DXVK start: R13 a material's preload gives way under real memory pressure while undrawn.
    // Restored preloads stay listed until all their mips are back: pinned textures leave the lists
    // below, so nothing else would reschedule one whose 1-mip load was already under way.
    std::vector<ManagedTexture*>& restoringPreloads = g_restoringPreloads;
    const bool underPressure = !RtxOptions::TextureManager::neverDowngradeTextures() &&
                               textureBudgetPressureLimitMib(calcTexturePressure(m_device), 32) >= 0;
    size_t pinnedBytes = 0;
    const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
    // NV-DXVK end
    {
      prioritylist.clear();
      checkonlyframes.clear();
      auto ls = std::unique_lock{ m_sf.m_idToTexture_mutex };
      for (const auto& tex : m_sf.m_idToTexture) {
        assert(tex != nullptr);
        // NV-DXVK start: R13 a released preload joins the lists below (an undrawn one drops to its
        // smallest mip there); a restored one is pinned and loaded whole again after the lock.
        // Drawn means an instance holds the texture's material (retainSurfaceMaterial), or something
        // tracked it in the last frames without retaining it (the terrain baker's sources).
        if (tex != nullptr && tex->m_preloadYields) {
          const bool drawn = textureInUse(tex->m_refCount, tex->m_lastTrackedFrame, curframe);
          if (drawn) {
            tex->m_preloadLastDrawnMs = nowMs;
          }
          const int64_t undrawnMs = tex->m_preloadLastDrawnMs < 0 ? INT64_MAX : nowMs - tex->m_preloadLastDrawnMs;
          switch (preloadPinChange(underPressure, !tex->m_canDemote, drawn, undrawnMs)) {
          case PreloadPinChange::Release:
            tex->m_canDemote = true;
            ++g_preloadsReleased;
            break;
          case PreloadPinChange::Restore:
            tex->m_canDemote = false;
            tex->requestMips(MAX_MIPS);
            restoringPreloads.push_back(tex.ptr());
            ++g_preloadsRestored;
            break;
          case PreloadPinChange::Keep:
            break;
          }
        }
        // Under pressure, what pinned textures hold: the budget below cannot shrink it.
        if (underPressure && tex != nullptr && !tex->m_canDemote && tex->m_currentMipView.ptr() != nullptr) {
          pinnedBytes += calcSizeForAsset(*tex->m_assetData, tex->m_currentMip_begin, tex->m_currentMip_end);
        }
        // NV-DXVK end
        if (tex != nullptr && tex->m_canDemote) {
          if (tex->m_refCount > 0 && tex->m_samplerFeedbackStamp != SAMPLER_FEEDBACK_INVALID) {
            const float weight = calcResolutionAndHistoryWeightForTexture(m_sf.m_accumulatedMipcount[tex->m_samplerFeedbackStamp], curframe);
            prioritylist.push_back({ weight, tex->m_samplerFeedbackStamp, tex.ptr() });
          } else if (!isSettled(*tex, tex->m_refCount > 0 ? MAX_MIPS : 0)) {
            checkonlyframes.push_back(tex.ptr());
          }
        }
      }
    }

    // NV-DXVK start: R13 restored preloads load whole again, in the background
    for (size_t i = 0; i < restoringPreloads.size();) {
      ManagedTexture* tex = restoringPreloads[i];
      const ManagedTexture::State state = tex->m_state.load();
      const bool done = tex->m_canDemote                       // released again
                     || state == ManagedTexture::State::kFailed
                     || (state == ManagedTexture::State::kVidMem && tex->hasUploadedMips(MAX_MIPS, false));
      if (done) {
        restoringPreloads[i] = restoringPreloads.back();
        restoringPreloads.pop_back();
        continue;
      }
      scheduleTextureLoad(tex, true);
      ++i;
    }
    // NV-DXVK end

    // NV-DXVK start: R13-F first-draw preloads whose load was not queued at their first draw load
    // whole synchronously, for the next frame (pinned textures leave the lists below)
    for (size_t i = 0; i < g_firstDrawPending.size();) {
      const Rc<ManagedTexture>& tex = g_firstDrawPending[i];
      const ManagedTexture::State state = tex->m_state.load();
      const bool done = tex->m_canDemote                       // released under pressure since
                     || state == ManagedTexture::State::kFailed
                     || (state == ManagedTexture::State::kVidMem && tex->hasUploadedMips(MAX_MIPS, false));
      if (done) {
        g_firstDrawPending[i] = g_firstDrawPending.back();
        g_firstDrawPending.pop_back();
        continue;
      }
      scheduleTextureLoad(tex, false);
      ++i;
    }
    if (g_firstDrawFrame.textures > 0) {
      Logger::info(str::format("[RTX Preload] {\"frame\":", curframe,
        ",\"first_draw_textures\":", g_firstDrawFrame.textures, ",\"first_draw_bytes\":", g_firstDrawFrame.bytes,
        ",\"staging_ms\":", int64_t(g_firstDrawFrame.stagingMs * 10 + 0.5) / 10.0, ",\"pending\":", g_firstDrawPending.size(),
        ",\"loaded_textures\":", g_firstDrawLoaded, ",\"loaded_bytes\":", g_firstDrawLoadedBytes,
        ",\"waiting_textures\":", g_firstDrawWaiting.load(), ",\"waiting_bytes\":", g_firstDrawWaitingBytes.load(), "}"));
      g_firstDrawFrame = {};
    }
    // NV-DXVK end


    // Non-SF textures (sky, terrain, etc.): keep at full mips while active in the scene,
    // evict once the scene clears (m_refCount > 0 reset in clear()).
    for (ManagedTexture* tex : checkonlyframes) {
      assert(tex && tex->m_canDemote);
      tex->requestMips(tex->m_refCount > 0 ? MAX_MIPS : 0);
      scheduleTextureLoad(tex, true);
    }

    
    // For sampler-feedback textures, make a list, so that the low priority textures are at the end.
    // If full list doesn't fit into the budget, demote the low priority ones.
    {
      auto l_sort = [](const PrioritizedTexture& a, const PrioritizedTexture& b) {
        if (std::abs(a.weight - b.weight) < 0.00001f) {
          return (a.stamp < b.stamp); // stable fallback, if too similar
        }
        return a.weight > b.weight;
      };
      std::sort(prioritylist.begin(), prioritylist.end(), l_sort);
    }
    {
      // NV-DXVK start: R13 under pressure, streamed textures get the limit less what pinned ones hold
      size_t budgetBytes = calcTextureMemoryBudgetBytes(m_device);
      g_lastTextureBudget.pinnedMib = underPressure ? int64_t(pinnedBytes >> 20) : -1;
      const int64_t streamedMib = streamedTextureLimitMib(g_lastTextureBudget.limitMib, int64_t(pinnedBytes >> 20), 32);
      if (underPressure && streamedMib >= 0) {
        budgetBytes = std::min(budgetBytes, size_t(streamedMib) * Megabytes);
      }
      size_t       usedBytes   = 0;
      size_t       demoted     = 0;
      // NV-DXVK end
      for (const PrioritizedTexture& prioritized : prioritylist) {
        ManagedTexture* tex = prioritized.tex;
        assert(tex && tex->m_canDemote && tex->m_samplerFeedbackStamp != SAMPLER_FEEDBACK_INVALID);
        // for low memory GPUs we should do our best to not blow through all memory, lower the highest quality mip level
        // need to account for textures that dont have more than 1 mip level here too.
        const uint32_t allmipcount = tex->m_assetData->info().mipLevels - ((RtxOptions::lowMemoryGpu() && tex->m_assetData->info().mipLevels > 0) ? 1u : 0u);

        uint32_t mipc = m_sf.m_accumulatedMipcount[tex->m_samplerFeedbackStamp].mipcount;
        mipc = std::min(mipc, allmipcount);

        // TODO: potential bottleneck
        // Size the mips the loader uploads, the smallest mipc ones, also when low memory mode leaves out the top mip.
        // The loader always uploads at least the asset's minimum mip tail.
        const uint32_t mipLevels = tex->m_assetData->info().mipLevels;
        const uint32_t uploadMipCount = std::clamp(mipc, tex->m_assetMininumLevelsToUpload, mipLevels);
        size_t byteSize = calcSizeForAsset(*tex->m_assetData, mipLevels - uploadMipCount, mipLevels);

        if (usedBytes + byteSize <= budgetBytes) {
          usedBytes += byteSize;
        } else {
          // doesn't fit => demote
          mipc = 0;
          m_wasTextureBudgetPressure = true;
          // NV-DXVK start: R13 budget log
          ++demoted;
          // NV-DXVK end
        }

        if (!isSettled(*tex, mipc)) {
          tex->requestMips(mipc);
          scheduleTextureLoad(tex, true);
        }
      }
      assert(usedBytes <= budgetBytes);

      // for debug report
      g_streamedTextures_budgetBytes = budgetBytes;
      g_streamedTextures_usedBytes   = usedBytes;
      // NV-DXVK start: R13 budget log
      logTextureBudget(budgetBytes, usedBytes, prioritylist.size(), demoted);
      // NV-DXVK end
    }
    // Mask consumers must remain retained until all collection decisions and load requests are complete.
    releaseFullDetailFeedback();
  }

  void RtxTextureManager::manageBudgetWithPriority() {
    ScopedCpuProfileZone();
    
    const size_t budgetBytes = calcTextureMemoryBudgetBytes(m_device);
    size_t currentUsage = calcCurrentTextureUsageBytes(m_device);
    
    if (currentUsage <= budgetBytes) {
      return;  // Already under budget
    }
    
    auto demoteTexture = [&](ManagedTexture* tex) {
      const uint32_t allmipcount = tex->m_assetData->info().mipLevels;
      const uint32_t currentMips = tex->m_requestedMips.load();
      
      if (currentMips > 0) {
        const size_t oldSize = calcSizeForAsset(*tex->m_assetData, allmipcount - currentMips, allmipcount);
        tex->requestMips(0);
        scheduleTextureLoad(tex, false);
        currentUsage -= oldSize;
        m_wasTextureBudgetPressure = true;
      }
    };
    
    // Demote active scene textures (m_refCount > 0) to free budget.
    // Skip newly loaded textures (m_refCount > 0 == false) since they haven't been
    // registered yet and are needed for the incoming scene.
    {
      auto ls = std::unique_lock{ m_sf.m_idToTexture_mutex };
      for (const auto& tex : m_sf.m_idToTexture) {
        if (currentUsage <= budgetBytes) {
          break;
        }
        if (tex != nullptr && tex->m_canDemote && tex->m_refCount > 0) {
          demoteTexture(tex.ptr());
        }
      }
    }
    
    // Update debug stats
    g_streamedTextures_budgetBytes = budgetBytes;
    g_streamedTextures_usedBytes = currentUsage;
  }

  XXH64_hash_t RtxTextureManager::getUniqueKey() {
    static uint64_t ID;
    XXH64_hash_t key;

    do {
#ifdef _DEBUG
      assert(ID + 1 > ID && "Texture hash key id rollover detected!");
#endif
      ++ID;
      key = XXH3_64bits(&ID, sizeof(ID));
    } while (key == kInvalidTextureKey);

    return key;
  }

  bool warnIfTextureSuboptimal(const AssetData& assetData) {
    const auto& extent = assetData.info().extent;

    // Large textures that have only a single mip level are considered suboptimal since they
    // may cause high pressure on memory and/or cause hitches when loaded at runtime.
    const bool result = (assetData.info().mipLevels == 1) && (extent.width * extent.height >= 512 * 512);
    if (result) {
      Logger::warn(str::format("A suboptimal replacement texture detected: ",
                                    assetData.info().filename,
                                    "! Please make sure all replacement textures have mip-maps."));
    }
    return result;
  }

  // TODO: handle large textures that exceed STAGING_BUDGET (e.g. 8k textures),
  //       at the moment, if this function returns true, the texture will not be considered for texture streaming
  bool WAR_doesAssetFitIntoFixedAllocator(const AssetData& assetData) {
    size_t byteSize = calcSizeForAsset(assetData, 0, assetData.info().mipLevels);
    if (byteSize <= stagingBufferSize_Bytes()) {
      return true;
    }
    Logger::err(str::format(
      "Texture (",
      assetData.info().extent.width,
      "x",
      assetData.info().extent.height,
      ") doesn't fit into STAGING memory for streaming (TEXTURE=",
      byteSize / Megabytes,
      "MB, but STAGING=",
      stagingBufferSize_Bytes() / Megabytes,
      "MB)"
      ". Forcing synchronous upload, disabling texture streaming on: ",
      assetData.info().filename));
    return false;
  }

  Rc<ManagedTexture> RtxTextureManager::preloadTextureAsset(const Rc<AssetData>& assetData,
                                                            ColorSpace colorSpace,
                                                            bool forceLoad,
                                                            bool preloadYields) {

    const XXH64_hash_t hash = assetData->hash();

    {
      auto l = std::unique_lock{ m_assetHashToTextures_mutex };

      auto it = m_assetHashToTextures.find(hash);
      if (it != m_assetHashToTextures.end()) {
        // Is this truly the same asset?
        if (it->second->m_assetData->info().matches(assetData->info())) {
          // NV-DXVK start: R19 the texture takes the strongest preload its users ask for: a material that
          // preloads may get a texture another material made to stream. Its next addTexture applies it.
          // A texture too large to stream was made pinned, so this request needs no mustLoadWhole.
          const bool materialPreload = forceLoad && preloadYields;
          const bool waitsForFirstDraw = preloadWaitsForFirstDraw(preloadOnFirstDraw(), materialPreload, false,
                                                                  RtxOptions::TextureManager::neverDowngradeTextures());
          raisePreloadRequest(it->second->m_preloadRequest, preloadStrength(forceLoad, preloadYields, waitsForFirstDraw, false));
          // NV-DXVK end
          return it->second;
        }

        // Else, clear out the old
        m_assetHashToTextures.erase(it);
      }
    }

    {
      VkFormatProperties properties = m_device->adapter()->formatProperties(assetData->info().format);

      if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ||
          !(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_DST_BIT)) {
        std::ostringstream formatStr;
        formatStr << assetData->info().format;

        Logger::err(str::format(
          "Ignoring replacement texture with unsupported format [", formatStr.str(), "]: ",
          assetData->info().filename));
        return {};
      }
    }

    warnIfTextureSuboptimal(*assetData);
    // NV-DXVK start: R13 a texture too large for the streaming staging buffer must stay whole
    const bool mustLoadWhole = m_asyncThread && !WAR_doesAssetFitIntoFixedAllocator(*assetData);
    if (mustLoadWhole) {
      forceLoad = true;
    }
    // NV-DXVK end

    Rc<ManagedTexture> texture = TextureUtils::createTexture(assetData, colorSpace);
    // NV-DXVK start: R13-F a material's preload waits for the material's first draw (addTexture)
    const bool waitsForFirstDraw = preloadWaitsForFirstDraw(preloadOnFirstDraw(), forceLoad && preloadYields, mustLoadWhole,
                                                            RtxOptions::TextureManager::neverDowngradeTextures());
    if (forceLoad && !waitsForFirstDraw) {
    // NV-DXVK end
      texture->m_canDemote = false;
      // NV-DXVK start: R13 a material's preload may give way under real memory pressure
      texture->m_preloadYields = preloadYields && !mustLoadWhole;
      // NV-DXVK end
      texture->requestMips(MAX_MIPS);
      scheduleTextureLoad(texture, false);
    } else {
      texture->m_canDemote = true;
      // NV-DXVK start: R13-F until then it holds its smallest mips, as a streamed texture does
      if (waitsForFirstDraw) {
        texture->m_preloadYields = true;
        texture->m_preloadOnFirstDraw = true;
        g_firstDrawWaiting.fetch_add(1);
        g_firstDrawWaitingBytes.fetch_add(int64_t(calcSizeForAsset(*assetData, 0, assetData->info().mipLevels)));
      }
      // NV-DXVK end
      texture->requestMips(1);
      scheduleTextureLoad(texture, false);
    }
    // NV-DXVK start: R19 what this texture is made as; a later user can only raise it
    const PreloadStrength strength = preloadStrength(forceLoad, preloadYields, waitsForFirstDraw, mustLoadWhole);
    texture->m_preloadStrength = uint8_t(strength);
    texture->m_preloadRequest.store(uint8_t(strength), std::memory_order_relaxed);
    // NV-DXVK end

    {
      auto ls = std::unique_lock{ m_sf.m_idToTexture_mutex };

      if (m_sf.m_idToTexture.size() < SAMPLER_FEEDBACK_MAX_TEXTURE_COUNT) {
        texture->m_samplerFeedbackStamp = m_sf.m_idToTexture_count.fetch_add(1);
        m_sf.m_idToTexture.push_back(texture);
      } else {
        assert(0);
        Logger::err("Sampler feedback stamp overflow!");
        texture->m_samplerFeedbackStamp = SAMPLER_FEEDBACK_INVALID;
      }
    }

    {
      FileWatch::get().watchTexture(this, texture);

      auto l = std::unique_lock{ m_assetHashToTextures_mutex };
      const Rc<ManagedTexture>& stored = m_assetHashToTextures.emplace(hash, texture).first->second;
      // NV-DXVK start: R19 another thread stored a texture for this asset first: it takes this request too
      if (stored.ptr() != texture.ptr()) {
        raisePreloadRequest(stored->m_preloadRequest, strength);
      }
      // NV-DXVK end
      return stored;
    }
  }

  // NV-DXVK start: R13 replacement textures give way under real memory pressure
  static size_t calcConfiguredTextureBudget_Megabytes(DxvkDevice* device);

  // Headroom of the largest device-local heap, where textures live, in MiB: the driver's live
  // budget minus what the process uses there (less DXVK's free chunk space, which new
  // allocations reuse). Negative when the driver holds the process over its budget.
  // For tests, DXVK_TEXTURE_PRESSURE_TEST_BUDGET_MIB caps the budget this rule sees (the driver's
  // own budget is unchanged). Real pressure is hard to make on a large card: WDDM pages another
  // process's memory before it lowers a foreground game's budget. Unset or 0: the driver's budget.
  static int64_t pressureTestBudgetMib() {
    static const int64_t value = [] {
      const std::string text = env::getEnvVar("DXVK_TEXTURE_PRESSURE_TEST_BUDGET_MIB");
      const int64_t mib = text.empty() ? 0 : int64_t(std::strtoll(text.c_str(), nullptr, 10));
      if (mib > 0) {
        Logger::warn(str::format("[RTX Texture Budget] test budget: ", mib, " MiB (DXVK_TEXTURE_PRESSURE_TEST_BUDGET_MIB)"));
      }
      return std::max<int64_t>(mib, 0);
    }();
    return value;
  }

  static TextureBudgetPressure calcTexturePressure(DxvkDevice* device) {
    TextureBudgetPressure pressure;
    const VkPhysicalDeviceMemoryProperties memory = device->adapter()->memoryProperties();
    const DxvkAdapterMemoryInfo memHeapInfo = device->adapter()->getMemoryHeapInfo();
    VkDeviceSize largest = 0;
    for (uint32_t i = 0; i < memory.memoryHeapCount; i++) {
      if (!(memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) || memory.memoryHeaps[i].size <= largest) {
        continue;
      }
      largest = memory.memoryHeaps[i].size;
      const DxvkMemoryStats stats = device->getMemoryStats(i);
      const int64_t retainedMib = int64_t(stats.totalAllocated() >> 20) - int64_t(stats.totalUsed() >> 20);
      pressure.budgetMib = int64_t(memHeapInfo.heaps[i].memoryBudget >> 20);
      pressure.usedMib = int64_t(memHeapInfo.heaps[i].memoryAllocated >> 20) - std::max<int64_t>(retainedMib, 0);
      pressure.known = pressure.budgetMib > 0;
    }
    if (pressure.known && pressureTestBudgetMib() > 0) {
      pressure.budgetMib = std::min(pressure.budgetMib, pressureTestBudgetMib());
    }
    for (uint32_t i = 0; i < memory.memoryHeapCount; i++) {
      if (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
        pressure.textureMib += int64_t(device->getMemoryStats(i).usedByCategory(DxvkMemoryStats::Category::RTXMaterialTexture) >> 20);
      }
    }
    return pressure;
  }

  // The configured budget (percentage or fixed) where memory is free. Under real pressure it is
  // capped: within the margin below the driver's budget textures stop growing, and over it they
  // give back the overflow plus the margin. Nothing changes while the margin is free.
  static size_t calcTextureMemoryBudget_Megabytes(DxvkDevice* device) {
    constexpr int64_t MinBudgetMib = 32;
    const size_t configured = calcConfiguredTextureBudget_Megabytes(device);
    const TextureBudgetPressure pressure = calcTexturePressure(device);
    const int64_t limit = textureBudgetPressureLimitMib(pressure, MinBudgetMib);
    g_lastTextureBudget = { pressure, configured, limit };
    return limit < 0 ? configured : std::min(configured, size_t(limit));
  }

  // At a change of regime (free, within the margin, over the budget), every 10 s under pressure
  // and every 5 minutes otherwise.
  static void logTextureBudget(size_t budgetBytes, size_t requestedBytes, size_t prioritized, size_t demoted) {
    static std::chrono::steady_clock::time_point s_last = {};
    static int s_lastRegime = -2;
    const TextureBudgetPressure& pressure = g_lastTextureBudget.pressure;
    const int regime = !pressure.known ? -1
                     : pressure.headroomMib() >= pressure.marginMib() ? 0
                     : pressure.headroomMib() >= 0 ? 1 : 2;
    const auto now = std::chrono::steady_clock::now();
    const auto interval = regime >= 1 ? std::chrono::seconds(10) : std::chrono::seconds(300);
    // A preload released or restored since the last line also logs, at most once a second.
    static size_t s_lastPreloadChanges = 0;
    const size_t preloadChanges = g_preloadsReleased + g_preloadsRestored;
    const bool preloadsChanged = preloadChanges != s_lastPreloadChanges && now - s_last >= std::chrono::seconds(1);
    if (regime == s_lastRegime && now - s_last < interval && !preloadsChanged) {
      return;
    }
    s_lastRegime = regime;
    s_last = now;
    s_lastPreloadChanges = preloadChanges;
    static const char* const kRegimes[] = { "unknown", "free", "margin", "over" };
    Logger::info(str::format("[RTX Texture Budget] {\"regime\":\"", kRegimes[regime + 1],
      "\",\"budget_bytes\":", budgetBytes, ",\"configured_mib\":", g_lastTextureBudget.configuredMib,
      ",\"pressure_limit_mib\":", g_lastTextureBudget.limitMib, ",\"pinned_mib\":", g_lastTextureBudget.pinnedMib,
      ",\"fixed\":", RtxOptions::TextureManager::fixedBudgetEnable() ? "true" : "false",
      ",\"percentage\":", RtxOptions::TextureManager::budgetPercentageOfAvailableVram(),
      ",\"driver_budget_mib\":", pressure.budgetMib, ",\"driver_used_mib\":", pressure.usedMib,
      ",\"texture_mib\":", pressure.textureMib, ",\"requested_bytes\":", requestedBytes,
      ",\"prioritized\":", prioritized, ",\"demoted\":", demoted,
      ",\"preloads_released\":", g_preloadsReleased, ",\"preloads_restored\":", g_preloadsRestored, "}"));
  }

  static size_t calcConfiguredTextureBudget_Megabytes(DxvkDevice* device) {
  // NV-DXVK end
    constexpr int MinBudgetMib = 32;

    if (RtxOptions::TextureManager::fixedBudgetEnable()) {
      return std::max(RtxOptions::TextureManager::fixedBudgetMiB(), MinBudgetMib);
    }


    // How much VRAM is free to use
    VkDeviceSize availableMemorySizeMib = 0;
    const VkPhysicalDeviceMemoryProperties memory = device->adapter()->memoryProperties();
    const DxvkAdapterMemoryInfo memHeapInfo = device->adapter()->getMemoryHeapInfo();
    for (uint32_t i = 0; i < memory.memoryHeapCount; i++) {
      bool isDeviceLocal = memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
      if (!isDeviceLocal) {
        continue;
      }

      VkDeviceSize remixFreeMemMib =
        (device->getMemoryStats(i).totalAllocated() >> 20) -
        (device->getMemoryStats(i).totalUsed() >> 20);

      VkDeviceSize memBudgetMib = memHeapInfo.heaps[i].memoryBudget >> 20;
      VkDeviceSize memUsedMib = (memHeapInfo.heaps[i].memoryAllocated >> 20) - remixFreeMemMib;

      if (memBudgetMib > memUsedMib) {
        availableMemorySizeMib = std::max(memBudgetMib - memUsedMib, availableMemorySizeMib);
      }
    }
    if (!device->getCommon()->getResources().isResourceReady()) {
      // Reserve space for various non-texture GPU resources (buffers, etc)

      const auto adaptiveResolutionReservedGPUMemoryMiB =
        static_cast<std::int32_t>(RtxOptions::adaptiveResolutionReservedGPUMemoryGiB() * MiBPerGiB);

      // Note: int32_t used for clamping behavior on underflow.
      availableMemorySizeMib = std::max(static_cast<std::int32_t>(availableMemorySizeMib) - adaptiveResolutionReservedGPUMemoryMiB, 0);
    }


    // How much VRAM is already allocated for existing textures
    VkDeviceSize currentUsageMib = 0;
    for (uint32_t i = 0; i < device->adapter()->memoryProperties().memoryHeapCount; i++) {
      bool isDeviceLocal = device->adapter()->memoryProperties().memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
      if (isDeviceLocal) {
        currentUsageMib += device->getMemoryStats(i).usedByCategory(DxvkMemoryStats::Category::RTXMaterialTexture) >> 20;
      }
    }


    // NOTE: the percentage needs to be a portion of the WHOLE range, not only the available mem
    VkDeviceSize wholeTextureBudgetMib = availableMemorySizeMib + currentUsageMib;


    float percentage = std::clamp(RtxOptions::TextureManager::budgetPercentageOfAvailableVram(), 0, 100) / 100.f;
    return std::max(size_t(wholeTextureBudgetMib * percentage), size_t(MinBudgetMib));
  }
}
