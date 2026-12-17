/*
* Copyright (c) 2023, NVIDIA CORPORATION. All rights reserved.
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
#include "rtx_asset_data_manager.h"
#include "rtx_utils.h"
#include <unordered_set>
#include "rtx_options.h"
#include "rtx_asset_package.h"
#include "rtx_file_watch.h"
#include "rtx_io.h"
#include "dxvk_scoped_annotation.h"
#include <gli/gli.hpp>
// NV-DXVK start: the partial loader's header reader, checked against the file (R19)
#include "rtx_dds_file_parser.h"
// NV-DXVK end
// NV-DXVK start: the mod texture cache (ADR 0195)
#include "dxvk_format.h"
#include "dxvk_util.h"
#include "rtx_mod_texture_store.h"
// NV-DXVK end
#ifdef WITH_RTXIO
#include <rtxio/rtxioCompression.h>
#endif
#include <shlwapi.h>
// NV-DXVK start: textures kept in .usdz archives (ADR 0340)
#include <cwchar>
// NV-DXVK end

namespace dxvk {

  // TODO: cache texture mips in CPU-RAM that are less than 32x32 (2^5) to reduce disk-access
  static constexpr uint8_t kMipLevelsToCache = 5;

  inline size_t getImageLayerSize(VkFormat format, const VkExtent3D& extent0, uint32_t level) {
    const DxvkFormatInfo* formatInfo = imageFormatInfo(format);
    const VkExtent3D levelExtent = util::computeMipLevelExtent(extent0, level);
    const VkExtent3D elementCount = util::computeBlockCount(levelExtent, formatInfo->blockSize);
    const size_t rowPitch = elementCount.width * formatInfo->elementSize;
    return rowPitch * elementCount.height;
  }

  class GliTextureData : public AssetData {
    AssetType type() const {
      switch (m_texture.target()) {
      case gli::target::TARGET_1D:
      case gli::target::TARGET_1D_ARRAY:
        return AssetType::Image1D;
      case gli::target::TARGET_2D:
      case gli::target::TARGET_2D_ARRAY:
      case gli::target::TARGET_CUBE:
      case gli::target::TARGET_CUBE_ARRAY:
        return AssetType::Image2D;
      case gli::target::TARGET_3D:
        return AssetType::Image3D;
      default:
        break;
      }

      assert(0 && "Unsupported gli image target type!");

      return AssetType::Unknown;
    }

    VkExtent3D extent(int level) const {
      const auto ext = m_texture.extent(level);
      return VkExtent3D {
        static_cast<uint32_t>(ext.x),
        static_cast<uint32_t>(ext.y),
        static_cast<uint32_t>(ext.z),
      };
    }

  public:
    bool load(const std::string& filename) {
      // NV-DXVK start: DDS only (R19). findAsset admits only .dds names, but gli::load also tries a
      // file as KMG and KTX, whose readers copy what their headers claim without checking the size.
      m_texture = gli::load_dds(filename.c_str());
      // NV-DXVK end

      if (!m_texture.empty()) {
        m_filename = filename;

        m_info.type = type();
        m_info.compression = AssetCompression::None;
        m_info.format = static_cast<VkFormat>(m_texture.format());
        m_info.extent = extent(0);
        m_info.mipLevels = m_texture.levels();
        m_info.mininumLevelsToUpload = std::min(uint32_t(kMipLevelsToCache), m_info.mipLevels);
        m_info.numLayers = m_texture.layers();
        // The error_code overload makes a file that is deleted or renamed after parsing fail the load instead of throwing.
        std::error_code ec;
        m_info.lastWriteTime = std::filesystem::last_write_time(m_filename, ec);
        if (ec) {
          return false;
        }
        m_info.filename = m_filename.c_str();

        m_hash = XXH64_std_hash<std::string> {}(m_filename);

        return true;
      }

      return false;
    }

    const void* data(int layer, int level) override {
      return m_texture.data(layer, 0, level);
    }

    void evictCache(int, int) override { }

    void releaseSource() override { }

    void placement(
      int       layer,
      int       face,
      int       level,
      uint64_t& offset,
      size_t&   size) const override {
      assert(0 && "Data placement interface is not supported by GliTextureData");
      offset = 0;
      size = 0;
    }

  private:
    gli::texture m_texture;
    std::string m_filename;
  };

  // NV-DXVK: DdsFileParser moved to rtx_dds_file_parser.h (R19).

  class DdsTextureData : public DdsFileParser, public AssetData {
    HANDLE m_hFile{};
    HANDLE m_hMapping{};
    const uint8_t* m_lpBaseAddress{};
    // NV-DXVK start: the mapped view, which starts before the DDS when it lies in an archive (ADR 0340)
    const uint8_t* m_lpView{};
    // NV-DXVK end

  private:
    AssetType type() const {
      if (m_width > 1 && m_height == 1 && m_depth == 1) {
        return AssetType::Image1D;
      }
      if (m_depth > 1) {
        return AssetType::Image3D;
      }
      return AssetType::Image2D;
    }

  public:

    ~DdsTextureData() override {
      DdsTextureData::releaseSource();
    }

    const void* data(int layer, int level) override {
      // NV-DXVK start: the mod texture cache (ADR 0195): the smallest mips an earlier start kept, until uploaded
      if (layer == 0 && m_tail.firstLevel != UINT32_MAX && !m_tail.bytes.empty() && level >= 0 &&
          uint32_t(level) >= m_tail.firstLevel && level < m_levels) {
        return m_tail.bytes.data() + m_tailOffsets[size_t(level) - m_tail.firstLevel];
      }
      // NV-DXVK end
      // NV-DXVK start: nothing for a subresource the file does not have (R19)
      uint64_t dataOffset;
      size_t dataSize;
      if (!getDataPlacement(layer, 0, level, dataOffset, dataSize) || m_fileSize < dataOffset + dataSize) {
        Logger::warn(str::format("Corrupted DDS file discovered: ", m_filename));
        return nullptr;
      }
      // NV-DXVK end
      if (!m_hFile) {
        // NOTE: relaxing the share mode from 0 (no sharing) to FILE_SHARE_READ,
        //       so that other CreateFile calls in this process and other processes can still open it for reading;
        //       see the table in https://learn.microsoft.com/en-us/windows/win32/fileio/creating-and-opening-files
        HANDLE hFile = CreateFile(m_filename.c_str(),
                                  GENERIC_READ, FILE_SHARE_READ, NULL,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) {
          ONCE(Logger::warn(str::format("CreateFile fail (error=", GetLastError(), "): ", m_filename)));
          return nullptr;
        }
        // NV-DXVK start: the view must hold all of the data parse() checked (R19). A file that shrank
        // since (a mod replaced on disk) would otherwise be read past the end of its mapping; the assert
        // that stood here is compiled out of release builds.
        // ADR 0340: a DDS in an archive needs its own bytes, from where it starts, in the file.
        LARGE_INTEGER mappedSize {};
        if (!GetFileSizeEx(hFile, &mappedSize) || mappedSize.QuadPart < 0 ||
            uint64_t(mappedSize.QuadPart) < m_baseOffset + m_dataOffset + m_dataSize ||
            (m_baseOffset != 0 && uint64_t(mappedSize.QuadPart) < m_baseOffset + m_fileSize)) {
          ONCE(Logger::warn(str::format("DDS file is shorter than when it was read: ", m_filename)));
          CloseHandle(hFile);
          return nullptr;
        }
        // NV-DXVK end

        HANDLE hMapping = CreateFileMapping(hFile, NULL,
                                            PAGE_READONLY, 0, 0, NULL);
        if (hMapping == NULL) {
          ONCE(Logger::warn(str::format("CreateFileMapping fail (error=", GetLastError(), "): ", m_filename)));
          CloseHandle(hFile);
          return nullptr;
        }

        // NV-DXVK start: a DDS in an archive maps only its own bytes, from the allocation granule it starts
        // in (ADR 0340); a loose file is mapped whole, as before.
        uint64_t viewStart = 0;
        SIZE_T viewBytes = 0;
        if (m_baseOffset != 0) {
          SYSTEM_INFO system {};
          GetSystemInfo(&system);
          viewStart = m_baseOffset - m_baseOffset % system.dwAllocationGranularity;
          viewBytes = SIZE_T(m_baseOffset - viewStart + m_fileSize);
        }
        LPVOID lpView = MapViewOfFile(hMapping, FILE_MAP_READ,
                                      DWORD(viewStart >> 32), DWORD(viewStart & 0xFFFFFFFFull), viewBytes);
        if (lpView == NULL) {
          ONCE(Logger::warn(str::format("MapViewOfFile fail (error=", GetLastError(), "): ", m_filename)));
          CloseHandle(hMapping);
          CloseHandle(hFile);
          return nullptr;
        }

        m_hFile = hFile;
        m_hMapping = hMapping;
        m_lpView = (const uint8_t*)lpView;
        m_lpBaseAddress = m_lpView + (m_baseOffset - viewStart);
        // NV-DXVK end
      }

      return m_lpBaseAddress + dataOffset;
    }

    void evictCache(int layer, int level) override {
      // NV-DXVK start: the mod texture cache (ADR 0195): the kept mips go once the smallest is copied (the last
      // dmaCopyDataToStaging copies); a later upload of them reads the file, as before
      if (layer == 0 && level == m_levels - 1 && !m_tail.bytes.empty()) {
        m_tail = DdsAssetTail {};
        m_tailOffsets.clear();
        m_tailOffsets.shrink_to_fit();
      }
      // NV-DXVK end
    }

    void releaseSource() override {
      if (m_hFile) {
        // NV-DXVK start: the view, which starts before the DDS in an archive (ADR 0340)
        UnmapViewOfFile(m_lpView);
        // NV-DXVK end
        CloseHandle(m_hMapping);
        CloseHandle(m_hFile);
        m_hFile = nullptr;
        m_hMapping = nullptr;
        m_lpBaseAddress = nullptr;
        m_lpView = nullptr;
      }

      closeHandle();
    }

    void placement(
      int       layer,
      int       face,
      int       level,
      uint64_t& offset64,
      size_t&   size) const override {
      // NV-DXVK start: 64-bit offsets; nothing placed for a subresource the file does not have (R19)
      if (getDataPlacement(layer, face, level, offset64, size)) {
        // ADR 0340: in the file, where a reader such as RTX IO opens it (info().filename)
        offset64 += m_baseOffset;
      }
      // NV-DXVK end
    }

    // NV-DXVK start: a DDS inside an archive (ADR 0340): base and length place it in the file, and identity
    // (the loose path a mod references it by) names it, so each one is its own asset. A loose file is its
    // own name.
    bool load(const std::string& filename, uint64_t base = 0, uint64_t length = UINT64_MAX,
              const std::string* identity = nullptr) {
      if (parse(filename, base, length)) {
    // NV-DXVK end
        m_info.type = type();
        m_info.compression = AssetCompression::None;
        m_info.format = static_cast<VkFormat>(m_format);
        m_info.extent = { m_width, m_height, m_depth };
        m_info.mipLevels = m_levels;
        m_info.mininumLevelsToUpload = std::min(int(kMipLevelsToCache), m_levels);
        m_info.numLayers = m_layers;
        // The error_code overload makes a file that is deleted or renamed after parsing fail the load instead of throwing.
        std::error_code ec;
        m_info.lastWriteTime = std::filesystem::last_write_time(m_filename, ec);
        if (ec) {
          return false;
        }
        m_info.filename = m_filename.c_str();

        // NV-DXVK start: an archive's DDS by the path it is referenced by (ADR 0340)
        m_hash = XXH64_std_hash<std::string> {}(identity != nullptr ? *identity : m_filename);
        // NV-DXVK end

        return true;
      }
      return false;
    }

    // NV-DXVK start: the mod texture cache (ADR 0195)
    // The bytes dmaCopyDataToStaging reads from data(0, level): whole blocks, every layer, tightly packed.
    size_t stagingReadSize(int level) const {
      const DxvkFormatInfo* formatInfo = imageFormatInfo(m_info.format);
      if (formatInfo == nullptr) {
        return 0;
      }
      const VkExtent3D levelExtent = util::computeMipLevelExtent(m_info.extent, uint32_t(level));
      VkExtent3D elementCount = util::computeBlockCount(levelExtent, formatInfo->blockSize);
      elementCount.depth *= m_info.numLayers;
      return size_t(formatInfo->elementSize) * size_t(util::flattenImageExtent(elementCount));
    }

    void record(DdsAssetRecord& out) const {
      out.fileSize = m_fileSize;
      out.dataOffset = m_dataOffset;
      out.dataSize = m_dataSize;
      out.sizeOfAllLevels = uint64_t(m_sizeOfAllLevels);
      out.format = uint32_t(m_format);
      out.width = m_width;
      out.height = m_height;
      out.depth = m_depth;
      out.levels = m_levels;
      out.layers = m_layers;
      out.faces = m_faces;
      out.levelSizes.assign(m_levelSizes.begin(), m_levelSizes.begin() + m_levels);
      out.lastWriteTime = int64_t(m_info.lastWriteTime.time_since_epoch().count());
    }

    // The smallest mips a new texture uploads first (mininumLevelsToUpload), read through data() as an upload
    // reads them, when this is one 2D image and they take at most maxBytes.
    void readTail(size_t maxBytes, DdsAssetTail& out) {
      out = DdsAssetTail {};
      if (m_layers != 1 || m_faces != 1 || m_depth > 1 || m_info.mininumLevelsToUpload == 0 ||
          m_info.mininumLevelsToUpload > uint32_t(m_levels)) {
        return;
      }
      const uint32_t first = uint32_t(m_levels) - m_info.mininumLevelsToUpload;
      std::vector<uint8_t> bytes;
      for (uint32_t level = first; level < uint32_t(m_levels); ++level) {
        uint64_t offset;
        size_t placed;
        const size_t size = stagingReadSize(int(level));
        if (size == 0 || !getDataPlacement(0, 0, int(level), offset, placed) || offset + size > m_fileSize ||
            bytes.size() + size > maxBytes) {
          return;
        }
        const uint8_t* source = static_cast<const uint8_t*>(data(0, int(level)));
        if (source == nullptr) {
          return;
        }
        bytes.insert(bytes.end(), source, source + size);
      }
      out.firstLevel = first;
      out.bytes = std::move(bytes);
    }

    // As load() leaves the asset, from what an earlier load() of the same, unchanged file recorded.
    bool restore(const std::string& filename, const DdsAssetRecord& r, DdsAssetTail tail) {
      if (r.levels <= 0 || r.levels > int32_t(m_levelSizes.size()) || r.levelSizes.size() != size_t(r.levels) ||
          r.layers <= 0 || r.faces <= 0) {
        return false;
      }
      m_filename = filename;
      m_fileSize = r.fileSize;
      m_dataOffset = r.dataOffset;
      m_dataSize = r.dataSize;
      m_sizeOfAllLevels = size_t(r.sizeOfAllLevels);
      m_format = gli::format(r.format);
      m_width = r.width;
      m_height = r.height;
      m_depth = r.depth;
      m_levels = r.levels;
      m_layers = r.layers;
      m_faces = r.faces;
      m_levelSizes = {};
      for (int32_t level = 0; level < r.levels; ++level) {
        m_levelSizes[size_t(level)] = size_t(r.levelSizes[size_t(level)]);
      }

      m_info.type = type();
      m_info.compression = AssetCompression::None;
      m_info.format = static_cast<VkFormat>(m_format);
      m_info.extent = { m_width, m_height, m_depth };
      m_info.mipLevels = m_levels;
      m_info.mininumLevelsToUpload = std::min(int(kMipLevelsToCache), m_levels);
      m_info.numLayers = m_layers;
      m_info.lastWriteTime = std::filesystem::file_time_type(std::filesystem::file_time_type::duration(r.lastWriteTime));
      m_info.filename = m_filename.c_str();

      m_hash = XXH64_std_hash<std::string> {}(m_filename);

      setTail(std::move(tail));
      return true;
    }

    // data() serves the smallest mips from these bytes until they are uploaded, when they are exactly the levels
    // and sizes readTail() reads.
    void setTail(DdsAssetTail tail) {
      if (tail.firstLevel == UINT32_MAX || m_layers != 1 || m_faces != 1 || m_depth > 1 ||
          m_info.mininumLevelsToUpload == 0 || tail.firstLevel != uint32_t(m_levels) - m_info.mininumLevelsToUpload) {
        return;
      }
      size_t expected = 0;
      std::vector<size_t> offsets;
      for (uint32_t level = tail.firstLevel; level < uint32_t(m_levels); ++level) {
        offsets.push_back(expected);
        expected += stagingReadSize(int(level));
      }
      if (expected == tail.bytes.size() && expected > 0) {
        m_tail = std::move(tail);
        m_tailOffsets = std::move(offsets);
      }
    }

  private:
    DdsAssetTail m_tail;
    std::vector<size_t> m_tailOffsets;
    // NV-DXVK end
  };

  // NV-DXVK start: the mod texture cache (ADR 0195)
  Rc<AssetData> loadDdsAssetForCache(const std::string& filename, size_t maxTailBytes,
                                     DdsAssetRecord& record, DdsAssetTail& tail) {
    Rc<DdsTextureData> dds = new DdsTextureData;
    if (!dds->load(filename)) {
      return nullptr;
    }
    dds->record(record);
    dds->readTail(maxTailBytes, tail);
    dds->releaseSource();
    // The first upload copies these bytes instead of opening the file a second time.
    dds->setTail(tail);
    return dds;
  }

  Rc<AssetData> restoreDdsAsset(const std::string& filename, const DdsAssetRecord& record, DdsAssetTail tail) {
    Rc<DdsTextureData> dds = new DdsTextureData;
    if (!dds->restore(filename, record, std::move(tail))) {
      return nullptr;
    }
    return dds;
  }
  // NV-DXVK end

  class PackagedAssetData : public AssetData {
  public:
    PackagedAssetData() = delete;
    PackagedAssetData(const Rc<AssetPackage>& package, uint32_t assetIdx)
    : m_package(package)
    , m_assetIdx(assetIdx) {
      m_assetDesc = package->getAssetDesc(assetIdx);

      if (m_assetDesc == nullptr) {
        throw DxvkError("Asset description was not found in the package!");
      }

      auto dataBlobDesc = package->getDataBlobDesc(m_assetDesc->baseBlobIdx);

      if (dataBlobDesc == nullptr) {
        throw DxvkError("Asset data blob was not found in the package!");
      }

      m_info.type = type();
      m_info.compression = compression();
      m_info.format = static_cast<VkFormat>(m_assetDesc->format);
      m_info.extent = extent(0);
      m_info.mipLevels = m_assetDesc->numMips;
      // At the moment RTX IO can only load mip tail all at once,
      // i.e. we need to upload a mip amount of max(N, numTailMips).
      m_info.mininumLevelsToUpload = std::clamp<uint16_t>(m_assetDesc->numTailMips, 1, m_assetDesc->numMips);
      m_info.numLayers = m_assetDesc->arraySize;
      m_info.lastWriteTime = std::filesystem::last_write_time(m_package->getFilename());
      m_info.filename = m_package->getVolumeFilename(dataBlobDesc->volume);

      m_hash = XXH64_std_hash<std::string> {}(m_package->getFilename());
      m_hash ^= XXH3_64bits(&m_assetIdx, sizeof(m_assetIdx));
    }

    // Returns the runtime type of a package entry.
    // Returns Unknown for entries that are not images or buffers, such as USD layers, which only the USD resolver reads.
    static AssetType toAssetType(AssetPackage::AssetDesc::Type type) {
      switch (type) {
      case AssetPackage::AssetDesc::Type::BUFFER:
        return AssetType::Buffer;
      case AssetPackage::AssetDesc::Type::IMAGE_1D:
        return AssetType::Image1D;
      case AssetPackage::AssetDesc::Type::IMAGE_2D:
      case AssetPackage::AssetDesc::Type::IMAGE_CUBE:
        return AssetType::Image2D;
      case AssetPackage::AssetDesc::Type::IMAGE_3D:
        return AssetType::Image3D;
      case AssetPackage::AssetDesc::Type::RAW_FILE:
      case AssetPackage::AssetDesc::Type::UNKNOWN:
      default:
        return AssetType::Unknown;
      }
    }

    AssetType type() const {
      const AssetType assetType = toAssetType(m_assetDesc->type);
      // findAsset skips the entries that have no runtime type.
      assert(assetType != AssetType::Unknown && "Unknown asset type");
      return assetType;
    }

    AssetCompression compression() const {
      const auto blobDesc = m_package->getDataBlobDesc(
        m_assetDesc->baseBlobIdx);

      // We support only the GDeflate compression method atm
      return blobDesc->compression != 0 ?
        AssetCompression::GDeflate : AssetCompression::None;
    }

    VkExtent3D extent(int level) const {
      if (type() == AssetType::Buffer) {
        return VkExtent3D { m_assetDesc->size, 1, 1 };
      }

      return VkExtent3D{
        std::max<uint32_t>(m_assetDesc->width >> level, 1u),
        std::max<uint32_t>(m_assetDesc->height >> level, 1u),
        std::max<uint32_t>(m_assetDesc->depth >> level, 1u)
      };
    }

    const void* data(int layer, int level) override {
      const uint32_t blobIdx = getBlobIndex(layer, 0, level);
      const bool isTail = isTailLevel(level);

      const auto it = m_data.find(blobIdx);
      if (it != m_data.end() && !it->second.empty()) {
        const uint8_t* data = it->second.data();

        if (type() == AssetType::Buffer || !isTail) {
          return data;
        }

        // For images we need to handle the tail
        return data + getTailOffset(level);
      }

      if (auto blobDesc = m_package->getDataBlobDesc(blobIdx)) {
#ifdef WITH_RTXIO
        if (blobDesc->compression != RTXIO_COMPRESSION_NONE &&
          blobDesc->compression != RTXIO_COMPRESSION_GDEFLATE_1_0) {
          throw DxvkError("Unsupported asset data compression method discovered.");
        }
#else
        if (blobDesc->compression != 0) {
          throw DxvkError("Compressed data blobs cannot be read without RTX IO.");
        }
#endif

        // Callers copy the size the asset declares, which an uncompressed blob must cover.
        // That is the buffer's width, the loose mip's size, or the whole packed tail of mips.
        if (blobDesc->compression == 0) {
          size_t requiredSize;
          if (type() == AssetType::Buffer) {
            requiredSize = m_info.extent.width;
          } else if (!isTail) {
            requiredSize = getImageLayerSize(m_info.format, m_info.extent, level);
          } else {
            buildTailLayout();
            requiredSize = getTailOffset(m_assetDesc->numMips);
          }

          if (blobDesc->size < requiredSize) {
            throw DxvkError("Packaged asset data is shorter than its declared size.");
          }
        }

        std::vector<uint8_t> data(blobDesc->size);
        if (m_package->readDataBlob(blobIdx, data.data(), data.size()) != data.size()) {
          throw DxvkError("Unable to read asset data from the package.");
        }

#ifdef WITH_RTXIO
        if (blobDesc->compression == RTXIO_COMPRESSION_GDEFLATE_1_0) {
          size_t uncompressedSize;

          if (type() != AssetType::Buffer) {
            if (!isTail) {
              // Calculate loose image layer uncompressed size
              uncompressedSize = getImageLayerSize(m_info.format, m_info.extent, level);
            } else {
              // Handle tail images
              buildTailLayout();
              uncompressedSize = getTailOffset(m_assetDesc->numMips);
            }
          } else {
            uncompressedSize = m_info.extent.width;
          }

          std::vector<uint8_t> uncompressed(uncompressedSize);

          if (!rtxioDecompress(uncompressed.data(), uncompressedSize, data.data(), data.size(), 8)) {
            throw DxvkError("Unable to decompress asset data.");
          }

          data = std::move(uncompressed);
        }
#endif

        const auto [insertedIterator, insertionSuccessful] = m_data.try_emplace(blobIdx, std::move(data));

        // Note: Element with this blobIdx shouldn't exist due to being checked earlier, and because evicting the
        // cache erases the element fully. If in the future the vector is kept around in the map to reuse its memory
        // (due to using clear rather than freeing the memory fully) then this logic will have to change.
        assert(insertionSuccessful);

        const uint8_t* rawData = insertedIterator->second.data();

        if (type() == AssetType::Buffer || !isTail) {
          return rawData;
        }

        buildTailLayout();
        return rawData + getTailOffset(level);
      }

      return nullptr;
    }

    void evictCache(int layer, int level) override {
      const uint32_t blobIdx = getBlobIndex(layer, 0, level);

      // Note: Release the vector stored at the given blob index to free up its memory fully.
      m_data.erase(blobIdx);
    }

    void releaseSource() override {
    }

    void placement(
      int       layer,
      int       face,
      int       level,
      uint64_t& offset,
      size_t&   size) const override {

      uint32_t blobIdx = getBlobIndex(layer, face, level);

      if (auto blobDesc = m_package->getDataBlobDesc(blobIdx)) {
        offset = blobDesc->offset;
        size = blobDesc->size;
        return;
      }

      assert(0 && "Data blob was not found!");
    }

  private:
    // Returns the byte offset of the given level inside a layer's tail blob.
    // Passing numMips returns the size of the whole tail blob.
    // Each layer has its own tail blob that holds the tail mips tightly packed,
    // so the layout is the same for all layers.
    size_t getTailOffset(uint32_t level) const {
      return m_tailLayout[level - m_info.tailStartLevel()];
    }

    void buildTailLayout() {
      if (!m_tailLayout.empty()) {
        return;
      }

      m_tailLayout.reserve(m_assetDesc->numTailMips + 1);

      uint32_t tailImageOffset = 0;
      for (uint32_t n = m_info.tailStartLevel(); n < m_assetDesc->numMips; n++) {
        m_tailLayout.push_back(tailImageOffset);
        tailImageOffset += getImageLayerSize(m_info.format, m_info.extent, n);
      }

      // The last entry is the total size of the tail blob.
      m_tailLayout.push_back(tailImageOffset);
    }

    bool isTailLevel(int level) const {
      return type() != AssetType::Buffer && level >= m_assetDesc->numMips - m_assetDesc->numTailMips;
    }

    uint32_t getBlobIndex(int       layer,
                          int       face,
                          int       level) const {
      if (m_assetDesc->type == AssetPackage::AssetDesc::Type::BUFFER) {
        return m_assetDesc->baseBlobIdx;
      }

      if (m_assetDesc->type == AssetPackage::AssetDesc::Type::IMAGE_CUBE) {
        layer = layer * 6 + face;
      }

      const uint32_t numLooseMips =
        m_assetDesc->numMips - m_assetDesc->numTailMips;

      // Loose blobs are stored layer-major and followed by one tail blob per layer.
      if (level >= numLooseMips) {
        return m_assetDesc->tailBlobIdx + layer;
      }

      return m_assetDesc->baseBlobIdx + level + layer * numLooseMips;
    }

    Rc<AssetPackage> m_package;
    const AssetPackage::AssetDesc* m_assetDesc = nullptr;
    uint32_t m_assetIdx;

    std::unordered_map<uint32_t, std::vector<uint8_t>> m_data;
    std::vector<uint32_t> m_tailLayout;
  };

  AssetDataManager::AssetDataManager() {
  }

  AssetDataManager::~AssetDataManager() {
    FileWatch::get().removeAllWatchDirs();
  }

  void AssetDataManager::setSearchPaths(const std::vector<std::filesystem::path>& paths) {
    // Normalise paths (standardize case and trailing separator)
    auto normalise = [](const std::filesystem::path& p) {
      auto s = std::filesystem::absolute(p).make_preferred().string();
      std::for_each(s.begin(), s.end(), [](char& c) { c = tolower(c); });
      if (!s.empty() && s.back() != '\\' && s.back() != '/') {
        s.push_back('\\');
      }
      return s;
    };

    // deduplicate keeping the last occurrence of each path (last = highest
    // precedence within a mod). Process in reverse so earlier occurrences are the ones skipped.
    std::unordered_set<std::string> seen;
    seen.reserve(paths.size());
    std::vector<std::string> normalised;
    normalised.reserve(paths.size());
    for (auto it = paths.rbegin(); it != paths.rend(); ++it) {
      auto s = normalise(*it);
      if (seen.insert(s).second) {
        normalised.push_back(std::move(s));
      }
    }
    std::reverse(normalised.begin(), normalised.end());

    // Held across the mounting below: findAsset must never observe a path whose packages
    // have not been attached yet, or an asset under a freshly published path resolves as
    // missing on another mod's worker.
    std::lock_guard<std::mutex> lock(m_searchPathMutex);

    // Move existing entries into a map for O(1) carry-over lookup.
    // Entries that survive into rebuilt keep their mounted packages; entries that
    // fall off the end of oldEntries are destroyed here, releasing their packages.
    std::unordered_map<std::string, SearchPathEntry> oldEntries;
    oldEntries.reserve(m_searchPaths.size());
    for (auto& e : m_searchPaths) {
      oldEntries.emplace(e.path, std::move(e));
    }
    m_searchPaths.clear();

    std::vector<SearchPathEntry> rebuilt;
    rebuilt.reserve(normalised.size());

    for (auto& searchPath : normalised) {
      auto it = oldEntries.find(searchPath);
      if (it != oldEntries.end()) {
        rebuilt.push_back(std::move(it->second));
        oldEntries.erase(it);
        continue;
      }

      // New path: mount packages inline so we hold a direct ref without a second search.
      Logger::info(str::format("Adding asset search path: ", searchPath));
      SearchPathEntry& entry = rebuilt.emplace_back(SearchPathEntry { searchPath, PackageSet {} });

      // Find the packages
      std::error_code ec;
      std::vector<std::filesystem::directory_entry> packages;
      // NV-DXVK start: textures kept in .usdz archives (ADR 0340)
      std::vector<std::filesystem::directory_entry> archives;
      // NV-DXVK end
      for (const auto& entry : std::filesystem::directory_iterator(searchPath, ec)) {
        if (entry.path().extension() == ".pkg" || entry.path().extension() == ".rtxio") {
          packages.push_back(entry);
        }
        // NV-DXVK start: textures kept in .usdz archives (ADR 0340)
        else if (_wcsicmp(entry.path().extension().c_str(), L".usdz") == 0) {
          archives.push_back(entry);
        }
        // NV-DXVK end
      }

      // error_code overload: a mod directory that vanishes mid-reload only warns here.
      if (ec) {
        Logger::warn(str::format("Could not enumerate packages under: ", searchPath,
                                 " (", ec.message(), ")"));
      }

      // Sort packages in natural order
      std::sort(packages.begin(), packages.end(), [](const auto& a, const auto& b) {
        return ::StrCmpLogicalW(a.path().filename().wstring().c_str(),
                                b.path().filename().wstring().c_str()) < 0;
      });

      for (const auto& fsEntry : packages) {
        const auto packagePath = fsEntry.path().string();
        Rc<AssetPackage> package = new AssetPackage(packagePath);
        if (package->initialize()) {
          entry.packages.emplace_back(std::move(package));
          Logger::info(str::format("Mounted a package at: ", fsEntry.path()));
        } else {
          Logger::warn(str::format("Corrupted package discovered at: ", fsEntry.path()));
        }
      }

      // NV-DXVK start: textures kept in .usdz archives (ADR 0340), in natural order like the packages. An
      // archive with no stored file (a USD layer packed with compression) serves nothing and is not kept.
      std::sort(archives.begin(), archives.end(), [](const auto& a, const auto& b) {
        return ::StrCmpLogicalW(a.path().filename().wstring().c_str(),
                                b.path().filename().wstring().c_str()) < 0;
      });
      for (const auto& fsEntry : archives) {
        auto archive = std::make_shared<UsdzArchive>();
        if (!archive->open(fsEntry.path().string())) {
          Logger::warn(str::format("Not a texture archive: ", fsEntry.path(), " (", archive->error(), ")"));
        } else if (archive->size() != 0) {
          Logger::info(str::format("Mounted a texture archive at: ", fsEntry.path(), " (", archive->size(),
                                   " stored files, ", archive->skipped(), " left out)"));
          entry.archives.emplace_back(std::move(archive));
        }
      }
      // NV-DXVK end
    }

    for (const auto& [path, _] : oldEntries) {
      Logger::info(str::format("Removing asset search path: ", path));
    }
    // oldEntries goes out of scope here, releasing the stale PackageSets.

    m_searchPaths = std::move(rebuilt);

    // Arm all entries, not just new ones. installDir is idempotent for already-watched dirs.
    for (const auto& entry : m_searchPaths) {
      FileWatch::get().installDir(entry.path.c_str());
    }
  }

  void AssetDataManager::mountPackage(const std::string& path, SearchPathPlacement placement) {
    // Make path preferred and lowercase
    auto packagePath = std::filesystem::absolute(path).make_preferred().string();
    std::for_each(packagePath.begin(), packagePath.end(), [](char& c) { c = tolower(c); });

    auto packageSearchPath = std::filesystem::path(packagePath).remove_filename().string();

    SearchPathEntry* entry = nullptr;

    std::lock_guard<std::mutex> lock(m_searchPathMutex);

    for (auto& searchPathEntry : m_searchPaths) {
      if (searchPathEntry.path == packageSearchPath) {
        for (const auto& package : searchPathEntry.packages) {
          if (package->getFilename() == packagePath) {
            // already mounted
            return;
          }
        }
        entry = &searchPathEntry;
        break;
      }
    }

    const bool isNewEntry = entry == nullptr;

    if (entry == nullptr) {
      m_searchPaths.push_back({});
      entry = &m_searchPaths.back();
    }

    entry->path = packageSearchPath;

    Rc<AssetPackage> package = new AssetPackage(packagePath);
    if (package->initialize()) {
      if (placement == SearchPathPlacement::Bottom) {
        entry->packages.emplace_front(std::move(package));
      } else {
        entry->packages.emplace_back(std::move(package));
      }
      Logger::info(str::format("Mounted a package at: ", packagePath));
    } else {
      Logger::warn(str::format("Corrupted package discovered at: ", packagePath));
      if (isNewEntry) {
        m_searchPaths.pop_back();
        return;
      }
    }

    FileWatch::get().installDir(packageSearchPath.c_str());
  }

  Rc<AssetData> AssetDataManager::findAsset(const std::string& filename, bool allowOnlyPartialDdsLoader) {
    ScopedCpuProfileZone();

    if (filename.empty()) {
      return {};
    }

    const char* extension = strrchr(filename.c_str(), '.');
    const bool isDDS = extension ? _stricmp(extension, ".dds") == 0 : false;

    if (isDDS && RtxOptions::usePartialDdsLoader()) {
      Rc<DdsTextureData> dds = new DdsTextureData;
      if (dds->load(filename)) {
        return dds;
      }
    }

    // Search paths are stored absolute, lowercase and with preferred separators, so an absolute
    // filename has to be normalized the same way before it can be matched against them.
    const bool isAbsolutePath = filename.length() > 1 && (filename[1] == ':' || filename[0] == '\\');
    std::string filenameLower;
    if (isAbsolutePath) {
      filenameLower = std::filesystem::absolute(filename).make_preferred().string();
      std::for_each(filenameLower.begin(), filenameLower.end(), [](char& c) { c = tolower(c); });
    }

    // NV-DXVK start: a texture found in a .usdz archive is read after the walk, outside the lock (ADR 0340)
    std::shared_ptr<const UsdzArchive> archive;
    UsdzArchive::Member member;
    {
    // NV-DXVK end
    // Held across the whole walk: a USD mod rebuild finishing on the render thread
    // mutates m_searchPaths, and this runs on another mod's rebuild worker. The
    // empty() early-out folded into the loop rather than read outside the lock.
    std::lock_guard<std::mutex> lock(m_searchPathMutex);
    // Highest precedence last, so walk the list backwards
    for (auto itBase = m_searchPaths.rbegin(); itBase != m_searchPaths.rend(); ++itBase) {
      const auto& basePath = itBase->path;

      std::string relativePath = filename;

      // An absolute path is packaged only relative to a search path it lies under. A plain length
      // check would hand every other mod's packages a garbage relative path.
      if (isAbsolutePath) {
        if (filenameLower.size() <= basePath.size() || filenameLower.rfind(basePath, 0) != 0) {
          continue;
        }
        relativePath = filename.substr(basePath.length());
      }

      auto& packages = itBase->packages;

      // Iterate package set in reverse alphabetical order
      for (auto it = packages.rbegin(); it != packages.rend(); ++it) {
        uint32_t assetIdx = (*it)->findAsset(relativePath);
        if (AssetPackage::kNoAssetIdx != assetIdx) {
          const AssetPackage::AssetDesc* desc = (*it)->getAssetDesc(assetIdx);
          if (desc != nullptr && PackagedAssetData::toAssetType(desc->type) == AssetType::Unknown) {
            const LogLevel level = RtxOptions::Automation::suppressAssetLoadingErrors() ? LogLevel::Warn : LogLevel::Error;
            Logger::log(level, str::format("Skipped ", relativePath, " in package ", (*it)->getFilename(),
                                           " because it is not stored as an image or buffer."));
            continue;
          }
          return new PackagedAssetData(*it, assetIdx);
        }
      }

      // NV-DXVK start: then the directory's .usdz archives, in reverse natural order like the packages
      // (ADR 0340). Only DDS: the partial loader reads a member where it lies.
      if (isDDS) {
        for (auto it = itBase->archives.rbegin(); it != itBase->archives.rend() && archive == nullptr; ++it) {
          if (const UsdzArchive::Member* found = (*it)->find(relativePath)) {
            archive = *it;
            member = *found;
          }
        }
        if (archive != nullptr) {
          break;
        }
      }
      // NV-DXVK end
    }
    // NV-DXVK start: ADR 0340
    }

    if (archive != nullptr) {
      uint64_t offset = 0;
      Rc<DdsTextureData> dds = new DdsTextureData;
      if (archive->dataOffset(member, offset) && dds->load(archive->filename(), offset, member.size, &filename)) {
        return dds;
      }
      Logger::warn(str::format("A texture in ", archive->filename(), " cannot be read: ", filename));
      return nullptr;
    }
    // NV-DXVK end

    // NOTE: 'allowOnlyPartialDdsLoader' can be set to true,
    //       if a raw file is required for file streaming.
    // NOTE: GliTextureData fully loads a file into RAM,
    //       so it's better to avoid it for texture streaming
    if (allowOnlyPartialDdsLoader) {
      return nullptr;
    }

    // Fallback to GLI
    Rc<GliTextureData> gli = new GliTextureData;
    if (gli->load(filename)) {
      Logger::warn(str::format("The GLI library was used to load image file '", filename,
                               "'. Image data will reside in CPU memory!"));
      return gli;
    }

    return nullptr;
  }

} // namespace dxvk
