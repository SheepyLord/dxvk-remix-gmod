#pragma once

// NV-DXVK start: Game render target use census.
#include "../dxvk/rtx_render/rtx_game_render_target.h"
// NV-DXVK end
// NV-DXVK start: On-demand game render target backing.
#include "rtx_fork_render_target.h"
// NV-DXVK end
#include "d3d9_format.h"
#include "d3d9_util.h"
#include "d3d9_caps.h"

#include "../dxvk/dxvk_device.h"

#include "../util/util_bit.h"

namespace dxvk {

    class D3D9DeviceEx;

  /**
   * \brief Image memory mapping mode
   * 
   * Determines how exactly \c LockBox will
   * behave when mapping an image.
   */
  enum D3D9_COMMON_TEXTURE_MAP_MODE {
    D3D9_COMMON_TEXTURE_MAP_MODE_NONE,      ///< No mapping available
    D3D9_COMMON_TEXTURE_MAP_MODE_BACKED,    ///< Mapped image through buffer
    D3D9_COMMON_TEXTURE_MAP_MODE_SYSTEMMEM, ///< Only a buffer - no image
  };
  
  /**
   * \brief Common texture description
   * 
   * Contains all members that can be
   * defined for 2D, Cube and 3D textures.
   */
  struct D3D9_COMMON_TEXTURE_DESC {
    UINT                Width;
    UINT                Height;
    UINT                Depth;
    UINT                ArraySize;
    UINT                MipLevels;
    DWORD               Usage;
    D3D9Format          Format;
    D3DPOOL             Pool;
    D3DMULTISAMPLE_TYPE MultiSample;
    DWORD               MultisampleQuality;
    bool                Discard;
    bool                IsBackBuffer;
    bool                IsAttachmentOnly;
    // NV-DXVK start: stable descriptor hashing for identifying render targets.
    // Forcing the extra padding byte at the end of the struct to be 0 initialized.  This is required for a stable hash.
    unsigned char padding = 0;
    
    XXH64_hash_t CalculateHash() const {
      // Warning: if this assert triggers, then hashes of this struct have been invalidated.  To maintain stable hashes, we should transition
      // to copying the data into a local struct that mimics the old struct fields and hashing that.
      assert(sizeof(D3D9_COMMON_TEXTURE_DESC) == 44);

      return XXH3_64bits(this, sizeof(D3D9_COMMON_TEXTURE_DESC));
    }
    // NV-DXVK end
  };

  struct D3D9ColorView {
    inline Rc<DxvkImageView>& Pick(bool Srgb) {
      return Srgb ? this->Srgb : this->Color;
    }

    inline const Rc<DxvkImageView>& Pick(bool Srgb) const {
      return Srgb ? this->Srgb : this->Color;
    }

    Rc<DxvkImageView> Color;
    Rc<DxvkImageView> Srgb;
  };

  template <typename T>
  using D3D9SubresourceArray = std::array<T, caps::MaxSubresources>;

  using D3D9SubresourceBitset = bit::bitset<caps::MaxSubresources>;

  // NV-DXVK start: Defer clears of unbacked game attachments.
  struct D3D9RecordedClear;
  // NV-DXVK end

  class D3D9CommonTexture {
    // NV-DXVK start: R13 managed texture memory; the device owns the release passes
    friend class D3D9DeviceEx;
    // NV-DXVK end

  public:

    D3D9CommonTexture(
            D3D9DeviceEx*             pDevice,
      const D3D9_COMMON_TEXTURE_DESC* pDesc,
            D3DRESOURCETYPE           ResourceType,
    // NV-DXVK start: On-demand game render target backing.
            HANDLE*                   pSharedHandle,
            D3D9TargetBacking         backing = D3D9TargetBacking::Immediate);
    // NV-DXVK end

    ~D3D9CommonTexture();

    // NV-DXVK start: Game render target use census.
    void TrackGameRenderTarget();

    void RecordGameTargetUse(GameTargetUse use) const {
      if (unlikely(m_gameTargetRecord != nullptr)) {
        RecordTrackedUse(use);
      }
    }
    // NV-DXVK end

    /**
     * \brief Device
     * \returns The parent device
     */
    D3D9DeviceEx* Device() const {
      return m_device;
    }

    /**
      * \brief Texture properties
      *
      * The returned data can be used to fill in
      * \c D3D11_TEXTURE2D_DESC and similar structs.
      * \returns Pointer to texture description
      */
    const D3D9_COMMON_TEXTURE_DESC* Desc() const {
      return &m_desc;
    }

    /**
     * \brief Vulkan Format
     * \returns The Vulkan format of the resource
     */
    const D3D9_VK_FORMAT_MAPPING& GetFormatMapping() const {
      return m_mapping;
    }

    /**
     * \brief Counts number of subresources
     * \returns Number of subresources
     */
    UINT CountSubresources() const {
      return m_desc.ArraySize * m_desc.MipLevels;
    }

    /**
     * \brief Map mode
     * \returns Map mode
     */
    D3D9_COMMON_TEXTURE_MAP_MODE GetMapMode() const {
      return m_mapMode;
    }

    // NV-DXVK start: On-demand game render target backing.
    const Rc<DxvkImage>& GetImage() const {
      if (unlikely(IsTargetPending())) {
        const_cast<D3D9CommonTexture*>(this)->MaterializeTarget();
      }
      return m_image;
    }

    bool IsTargetPending() const {
      return m_targetPending.load(std::memory_order_acquire);
    }

    bool IsDeferredGameTarget() const { return m_deferredTarget != nullptr; }
    bool PrepareGameTarget(GameTargetUse use) {
      if (unlikely(IsTargetPending()) && !TryMaterializeTarget()) {
        return false;
      }
      RecordGameTargetUse(use);
      return true;
    }

    bool RecordClear(const D3D9RecordedClear& clear) {
      return unlikely(IsTargetPending()) && RecordPendingClear(clear);
    }

    bool HasImageOrPendingTarget() const { return IsTargetPending() || m_image != nullptr; }
    XXH64_hash_t GetRenderTargetDescriptorHash() const;

    bool PrepareInteropImage();

    VkFormat GetImageFormat() const {
      return m_mapping.ConversionFormatInfo.FormatColor != VK_FORMAT_UNDEFINED
        ? m_mapping.ConversionFormatInfo.FormatColor
        : m_mapping.FormatColor;
    }

    VkSampleCountFlagBits GetSampleCount() const {
      VkSampleCountFlagBits samples;
      DecodeMultiSampleType(m_desc.MultiSample, m_desc.MultisampleQuality, &samples);
      return samples;
    }
    // NV-DXVK end

    // NV-DXVK start: metadata/CPU access must not make an unused managed image resident
    // R13: what created a deferred image, counted for the managed texture log.
    enum class ImageCause : uint32_t { Sample, View, Flush, PreLoad, Draw, MipGen, Count };
    void EnsureImage(ImageCause cause);
    // NV-DXVK end

    // NV-DXVK start: R13 managed texture memory
    /**
     * \brief The texture's Remix hash, also while its image is released for the budget
     * \returns The image's hash, the hash it had when it was released, or kEmptyHash
     */
    XXH64_hash_t GetStableHash() const {
      // NV-DXVK start: R13 the device's pass may release a memory-managed texture's image on the
      // render thread at any time, while the API reads the hash from other threads (ToPBR from Lua):
      // for those textures read only the atomic copy, never m_image.
      if (m_memoryManaged || IsDeferredGameTarget()) {
        return m_stableHash.load(std::memory_order_acquire);
      }
      return m_image != nullptr ? m_image->getHash() : XXH64_hash_t(0);
      // NV-DXVK end
    }

    /**
     * \brief Whether the device manages this texture's memory (static managed 2D textures)
     */
    bool IsMemoryManaged() const {
      return m_memoryManaged;
    }

    /**
     * \brief Records a draw, upload or creation in presented seconds
     */
    void MarkUsed(uint32_t tick) {
      m_lastUseTick = tick;
    }

    /**
     * \brief Keeps the CPU copy for good: the application may write through an old lock pointer
     */
    void KeepHostCopy() {
      m_keepHostCopy = true;
    }
    // NV-DXVK end

    /**
     * \brief Get a copy of the main image, but with a single sample
     * This function will allocate/reuse an image with the same info
     * as the main image
     * \returns An image with identical info, but 1 sample
     */
    const Rc<DxvkImage>& GetResolveImage() {
      // NV-DXVK start: On-demand game render target backing.
      GetImage();
      // NV-DXVK end
      if (unlikely(m_resolveImage == nullptr))
        m_resolveImage = CreateResolveImage();

      return m_resolveImage;
    }

    const Rc<DxvkBuffer>& GetBuffer(UINT Subresource) {
      return m_buffers[Subresource];
    }


    DxvkBufferSliceHandle GetMappedSlice(UINT Subresource) {
      return m_mappedSlices[Subresource];
    }


    DxvkBufferSliceHandle DiscardMapSlice(UINT Subresource) {
      DxvkBufferSliceHandle handle = m_buffers[Subresource]->allocSlice();
      m_mappedSlices[Subresource] = handle;
      return handle;
    }

    /**
     * \brief Computes subresource from the subresource index
     *
     * Used by some functions that operate on only
     * one subresource, such as \c UpdateSurface.
     * \param [in] Aspect The image aspect
     * \param [in] Subresource Subresource index
     * \returns The Vulkan image subresource
     */
    VkImageSubresource GetSubresourceFromIndex(
            VkImageAspectFlags    Aspect,
            UINT                  Subresource) const;

    /**
     * \brief Normalizes and validates texture description
     * 
     * Fills in undefined values and validates the texture
     * parameters. Any error returned by this method should
     * be forwarded to the application.
     * \param [in,out] pDesc Texture description
     * \returns \c S_OK if the parameters are valid
     */
    static HRESULT NormalizeTextureProperties(
            D3D9DeviceEx*              pDevice,
            D3D9_COMMON_TEXTURE_DESC*  pDesc);

    /**
     * \brief Shadow
     * \returns Whether the texture is to be depth compared
     */
    bool IsShadow() const {
      return m_shadow;
    }

    /**
     * \brief FETCH4 compatibility
     * \returns Whether the format of the texture supports the FETCH4 hack
     */
    bool SupportsFetch4() const {
      return m_supportsFetch4;
    }

    /**
     * \brief Null
     * \returns Whether the texture is D3DFMT_NULL or not
     */
    bool IsNull() const {
      return m_desc.Format == D3D9Format::NULL_FORMAT;
    }

    /**
     * \brief Subresource
     * \returns The subresource idx of a given face and mip level
     */
    UINT CalcSubresource(UINT Face, UINT MipLevel) const {
      return Face * m_desc.MipLevels + MipLevel;
    }

    /**
     * \brief Creates buffers
     * Creates mapping and staging buffers for all subresources
     * allocates new buffers if necessary
     */
    void CreateBuffers() {
      const uint32_t count = CountSubresources();
      for (uint32_t i = 0; i < count; i++)
        CreateBufferSubresource(i);
    }

    /**
     * \brief Creates a buffer
     * Creates mapping and staging buffers for a given subresource
     * allocates new buffers if necessary
     * \returns Whether an allocation happened
     */
    bool CreateBufferSubresource(UINT Subresource);

    /**
     * \brief Destroys a buffer
     * Destroys mapping and staging buffers for a given subresource
     */
    void DestroyBufferSubresource(UINT Subresource) {
      // NV-DXVK start: R13 CPU copy accounting
      DropBuffer(Subresource);
      // NV-DXVK end
      SetWrittenByGPU(Subresource, true);
    }

    // NV-DXVK start: R13 frees one subresource's CPU copy and keeps the device's count of them
    void DropBuffer(UINT Subresource);
    // NV-DXVK end

    bool IsDynamic() const {
      return m_desc.Usage & D3DUSAGE_DYNAMIC;
    }

    /**
     * \brief Managed
     * \returns Whether a resource is managed (pool) or not
     */
    bool IsManaged() const {
      return IsPoolManaged(m_desc.Pool);
    }

    /**
     * \brief Render Target
     * \returns Whether a resource is a render target or not
     */
    bool IsRenderTarget() const {
      return m_desc.Usage & D3DUSAGE_RENDERTARGET;
    }

    /**
     * \brief Depth stencil
     * \returns Whether a resource is a depth stencil or not
     */
    bool IsDepthStencil() const {
      return m_desc.Usage & D3DUSAGE_DEPTHSTENCIL;
    }

    /**
     * \brief Autogen Mipmap
     * \returns Whether the texture is to have automatic mip generation
     */
    bool IsAutomaticMip() const {
      return m_desc.Usage & D3DUSAGE_AUTOGENMIPMAP;
    }

    /**
     * \brief Checks whether sRGB views can be created
     * \returns Whether the format is sRGB compatible.
     */
    bool IsSrgbCompatible() const {
      return m_mapping.FormatSrgb;
    }

    /**
     * \brief Recreate main image view
     * Recreates the main view of the sampler w/ a specific LOD.
     * SetLOD only works on MANAGED textures so this is A-okay.
     */
    void CreateSampleView(UINT Lod);

    /**
     * \brief Extent
     * \returns The extent of the top-level mip
     */
    VkExtent3D GetExtent() const {
      return VkExtent3D{ m_desc.Width, m_desc.Height, m_desc.Depth };
    }

    /**
     * \brief Mip Extent
     * \returns The extent of a mip or subresource
     */
    VkExtent3D GetExtentMip(UINT Subresource) const {
      UINT MipLevel = Subresource % m_desc.MipLevels;
      return util::computeMipLevelExtent(GetExtent(), MipLevel);
    }

    bool MarkHazardous() {
      return std::exchange(m_hazardous, true);
    }

    D3DRESOURCETYPE GetType() {
      return m_type;
    }

    const D3D9_VK_FORMAT_MAPPING& GetMapping() { return m_mapping; }

    void SetLocked(UINT Subresource, bool value) { m_locked.set(Subresource, value); }

    bool GetLocked(UINT Subresource) const { return m_locked.get(Subresource); }

    bool IsAnySubresourceLocked() const { return m_locked.any(); }

    void SetWrittenByGPU(UINT Subresource, bool value) { m_wasWrittenByGPU.set(Subresource, value); }

    bool WasWrittenByGPU(UINT Subresource) const { return m_wasWrittenByGPU.get(Subresource); }

    void MarkAllWrittenByGPU() { m_wasWrittenByGPU.setAll(); }

    void SetReadOnlyLocked(UINT Subresource, bool readOnly) { return m_readOnly.set(Subresource, readOnly); }

    bool GetReadOnlyLocked(UINT Subresource) const { return m_readOnly.get(Subresource); }

    const Rc<DxvkImageView>& GetSampleView(bool srgb) const {
      // NV-DXVK start: a sampling view is a real GPU use
      if (unlikely(GetImage() == nullptr)) {
        const_cast<D3D9CommonTexture*>(this)->EnsureImage(ImageCause::Sample);
      }
      // NV-DXVK end
      return m_sampleView.Pick(srgb && IsSrgbCompatible());
    }

    VkImageLayout DetermineRenderTargetLayout() const {
      // NV-DXVK start: Attachment layout queries require backing.
      const auto& image = GetImage();
      // NV-DXVK end
      return image != nullptr &&
             image->info().tiling == VK_IMAGE_TILING_OPTIMAL &&
            !m_hazardous
        ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
        : VK_IMAGE_LAYOUT_GENERAL;
    }

    VkImageLayout DetermineDepthStencilLayout(bool write, bool hazardous) const {
      VkImageLayout layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

      if (unlikely(hazardous)) {
        layout = write
          ? VK_IMAGE_LAYOUT_GENERAL
          : VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT_OPTIMAL;
      }

      // NV-DXVK start: On-demand game render target backing.
      if (unlikely(GetImage()->info().tiling != VK_IMAGE_TILING_OPTIMAL)) {
        layout = VK_IMAGE_LAYOUT_GENERAL;
      }
      // NV-DXVK end

      return layout;
    }

    Rc<DxvkImageView> CreateView(
            UINT                   Layer,
            UINT                   Lod,
            VkImageUsageFlags      UsageFlags,
            bool                   Srgb);
    D3D9SubresourceBitset& GetUploadBitmask() { return m_needsUpload; }

    void SetAllNeedUpload() {
      m_needsUpload.setAll();
    }
    void SetNeedsUpload(UINT Subresource, bool upload) { m_needsUpload.set(Subresource, upload); }
    bool NeedsUpload(UINT Subresource) const { return m_needsUpload.get(Subresource); }
    bool NeedsAnyUpload() { return m_needsUpload.any(); }
    void ClearNeedsUpload() { return m_needsUpload.clearAll();  }
    bool DoesStagingBufferUploads(UINT Subresource) const { return m_uploadUsingStaging.get(Subresource); }

    void EnableStagingBufferUploads(UINT Subresource) {
      m_uploadUsingStaging.set(Subresource, true);
    }

    void SetNeedsMipGen(bool value) { m_needsMipGen = value; }
    bool NeedsMipGen() const { return m_needsMipGen; }

    DWORD ExposedMipLevels() { return m_exposedMipLevels; }

    void SetMipFilter(D3DTEXTUREFILTERTYPE filter) { m_mipFilter = filter; }
    D3DTEXTUREFILTERTYPE GetMipFilter() const { return m_mipFilter; }

    void PreLoadAll();
    void PreLoadSubresource(UINT Subresource);

    void SetupForRtx();
    void SetupForRtxFrom(const D3D9CommonTexture* source);
    void ClearHash();
    
    void AddDirtyBox(CONST D3DBOX* pDirtyBox, uint32_t layer) {
      if (pDirtyBox) {
        D3DBOX box = *pDirtyBox;
        if (box.Right <= box.Left
          || box.Bottom <= box.Top
          || box.Back <= box.Front)
          return;

        box.Right = std::min(box.Right, m_desc.Width);
        box.Bottom = std::min(box.Bottom, m_desc.Height);
        box.Back = std::min(box.Back, m_desc.Depth);

        D3DBOX& dirtyBox = m_dirtyBoxes[layer];
        if (dirtyBox.Left == dirtyBox.Right) {
          dirtyBox = box;
        } else {
          dirtyBox.Left    = std::min(dirtyBox.Left,   box.Left);
          dirtyBox.Right   = std::max(dirtyBox.Right,  box.Right);
          dirtyBox.Top     = std::min(dirtyBox.Top,    box.Top);
          dirtyBox.Bottom  = std::max(dirtyBox.Bottom, box.Bottom);
          dirtyBox.Front   = std::min(dirtyBox.Front,  box.Front);
          dirtyBox.Back    = std::max(dirtyBox.Back,   box.Back);
        }
      } else {
        m_dirtyBoxes[layer] = { 0, 0, m_desc.Width, m_desc.Height, 0, m_desc.Depth };
      }
    }

    void ClearDirtyBoxes() {
      for (uint32_t i = 0; i < m_dirtyBoxes.size(); i++) {
        m_dirtyBoxes[i] = { 0, 0, 0, 0, 0, 0 };
      }
    }

    const D3DBOX& GetDirtyBox(uint32_t layer) const {
      return m_dirtyBoxes[layer];
    }

    static VkImageType GetImageTypeFromResourceType(
            D3DRESOURCETYPE  Dimension);

     /**
     * \brief Tracks sequence number for a given subresource
     *
     * Stores which CS chunk the resource was last used on.
     * \param [in] Subresource Subresource index
     * \param [in] Seq Sequence number
     */
    void TrackMappingBufferSequenceNumber(UINT Subresource, uint64_t Seq) {
      if (Subresource < m_seqs.size())
        m_seqs[Subresource] = Seq;
    }

    /**
     * \brief Queries sequence number for a given subresource
     *
     * Returns which CS chunk the resource was last used on.
     * \param [in] Subresource Subresource index
     * \returns Sequence number for the given subresource
     */
    uint64_t GetMappingBufferSequenceNumber(UINT Subresource) {
      return Subresource < m_seqs.size()
        ? m_seqs[Subresource]
        : 0ull;
    }

  private:

    // NV-DXVK start: Game render target use census.
    void RecordTrackedUse(GameTargetUse use) const;
    std::shared_ptr<GameTargetRecord> m_gameTargetRecord;
    // NV-DXVK end

    // NV-DXVK start: On-demand game render target backing.
    friend class D3D9Initializer;
    bool RecordPendingClear(const D3D9RecordedClear& clear);
    void InitTargetContents(DxvkContext* pContext, const Rc<DxvkImage>& image);
    struct DeferredTarget;
    std::shared_ptr<DeferredTarget> m_deferredTarget;
    std::atomic<bool> m_targetPending { false };

    bool TryMaterializeTarget();
    void MaterializeTarget();
    DxvkImageCreateInfo GetPrimaryImageInfo(D3DRESOURCETYPE type, bool tryOffscreenRT, HANDLE* pSharedHandle) const;
    Rc<DxvkImage> AllocatePrimaryImage(const DxvkImageCreateInfo& info) const;
    Rc<DxvkImageView> CreateViewForImage(const Rc<DxvkImage>& image, UINT layer, UINT lod, VkImageUsageFlags usage, bool srgb);
    D3D9ColorView CreateSampleViews(const Rc<DxvkImage>& image, UINT lod);
    void RegisterTargetViews(const Rc<DxvkImage>& image, const D3D9ColorView& views);
    // NV-DXVK end

    D3D9DeviceEx*                 m_device;
    D3D9_COMMON_TEXTURE_DESC      m_desc;
    D3DRESOURCETYPE               m_type;
    D3D9_COMMON_TEXTURE_MAP_MODE  m_mapMode;

    Rc<DxvkImage>                 m_image;
    Rc<DxvkImage>                 m_resolveImage;
    D3D9SubresourceArray<
      Rc<DxvkBuffer>>             m_buffers;
    D3D9SubresourceArray<
      DxvkBufferSliceHandle>      m_mappedSlices;
    D3D9SubresourceArray<
      uint64_t>                   m_seqs = { };

    D3D9_VK_FORMAT_MAPPING        m_mapping;

    bool                          m_shadow; //< Depth Compare-ness
    bool                          m_supportsFetch4;

    int64_t                       m_size = 0;

    bool                          m_systemmemModified = false;

    bool                          m_hazardous = false;

    D3D9ColorView                 m_sampleView;
    // NV-DXVK start: SetLOD before first use remains a metadata operation
    UINT                          m_sampleLod = 0;
    // NV-DXVK end

    // NV-DXVK start: R13 managed texture memory (see D3D9DeviceEx::ManageManagedTextureMemory)
    bool                          m_memoryManaged = false;   // static managed 2D, patch 0022's class
    bool                          m_registered = false;      // counted in the device's resident set
    bool                          m_keepHostCopy = false;    // never release the CPU copy
    bool                          m_imageReleased = false;   // image dropped; data in m_buffers or zero
    bool                          m_readbackPending = false; // CPU copies being read back before a release
    uint32_t                      m_lastUseTick = 0;
    uint32_t                      m_lastLockTick = 0;
    uint32_t                      m_readbackTick = 0;
    uint64_t                      m_readbackSequence = 0;
    VkDeviceSize                  m_residentBytes = 0;       // image bytes counted while registered
    // The hash the image has, or had when it was released (kEmptyHash = 0). Written with every hash
    // change on the device's threads; read from any thread (GetStableHash).
    std::atomic<XXH64_hash_t>     m_stableHash = { 0 };
    D3D9SubresourceBitset         m_hostCopyReleased = { };  // data only on the GPU
    // NV-DXVK end

    D3D9SubresourceBitset         m_locked = { };

    D3D9SubresourceBitset         m_readOnly = { };

    D3D9SubresourceBitset         m_wasWrittenByGPU = { };

    D3D9SubresourceBitset         m_needsUpload = { };

    D3D9SubresourceBitset         m_uploadUsingStaging = { };

    DWORD                         m_exposedMipLevels = 0;

    bool                          m_needsMipGen = false;

    D3DTEXTUREFILTERTYPE          m_mipFilter = D3DTEXF_LINEAR;

    std::array<D3DBOX, 6>         m_dirtyBoxes;

    /**
     * \brief Mip level
     * \returns Size of packed mip level in bytes
     */
    VkDeviceSize GetMipSize(UINT Subresource) const;

    Rc<DxvkImage> CreatePrimaryImage(D3DRESOURCETYPE ResourceType, bool TryOffscreenRT, HANDLE* pSharedHandle) const;

    Rc<DxvkImage> CreateResolveImage() const;

    BOOL DetermineShadowState() const;

    BOOL DetermineFetch4Compatibility() const;

    BOOL CheckImageSupport(
      const DxvkImageCreateInfo*  pImageInfo,
            VkImageTiling         Tiling) const;

    VkImageUsageFlags EnableMetaCopyUsage(
            VkFormat              Format,
            VkImageTiling         Tiling) const;

    D3D9_COMMON_TEXTURE_MAP_MODE DetermineMapMode() const {
      if (m_desc.Format == D3D9Format::NULL_FORMAT)
        return D3D9_COMMON_TEXTURE_MAP_MODE_NONE;

      if (m_desc.Pool == D3DPOOL_SYSTEMMEM || m_desc.Pool == D3DPOOL_SCRATCH)
        return D3D9_COMMON_TEXTURE_MAP_MODE_SYSTEMMEM;

      return D3D9_COMMON_TEXTURE_MAP_MODE_BACKED;
    }

    VkImageLayout OptimizeLayout(
            VkImageUsageFlags         Usage) const;

    void ExportImageInfo();

    static VkImageViewType GetImageViewTypeFromResourceType(
            D3DRESOURCETYPE  Dimension,
            UINT             Layer);

    static constexpr UINT AllLayers = UINT32_MAX;

  };

}
