/*
* Copyright (c) 2021-2023, NVIDIA CORPORATION. All rights reserved.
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

#include "rtx_asset_replacer.h"

#include <algorithm>

#include "dxvk_device.h"
#include "dxvk_context.h"
#include "rtx_context.h"
#include "rtx_initializer.h"
#include "rtx_options.h"
#include "rtx_utils.h"
#include "rtx_asset_data_manager.h"
#include "rtx_geometry_initializer.h"
#include "rtx_mod_usd.h"

namespace dxvk {

std::shared_ptr<const ReplacementBucket> AssetReplacer::getReplacementsForMesh(XXH64_hash_t hash) {
  if (!RtxOptions::getEnableReplacementMeshes())
    return nullptr;

  auto variantInfo = m_variantInfos.find(hash);

  if (variantInfo != m_variantInfos.end()) {
    hash += variantInfo->second.selectedVariant;
  }

  for (auto& mod : m_modManager.mods()) {
    if (auto replacement = mod->replacements().get<AssetReplacement::eMesh>(hash)) {
      return replacement;
    }
  }

  return nullptr;
}

std::shared_ptr<const ReplacementBucket> AssetReplacer::getReplacementsForMeshByGeometryHash(
    XXH64_hash_t geometryHash,
    XXH64_hash_t& resolvedMeshHash) {
  resolvedMeshHash = kEmptyHash;

  if (!RtxOptions::getEnableReplacementMeshes()
   || !RtxOptions::getEnableReplacementMaterials()
   || !areAllReplacementsLoaded()) {
    return nullptr;
  }

  const auto cached = m_geometryHashReplacementCache.find(geometryHash);
  if (cached != m_geometryHashReplacementCache.end()) {
    if (cached->second == kEmptyHash) {
      return nullptr;
    }
    resolvedMeshHash = cached->second;
    return getReplacementsForMesh(resolvedMeshHash);
  }

  std::vector<XXH64_hash_t> matchingMeshHashes;
  for (const auto& mod : m_modManager.mods()) {
    mod->replacements().appendMeshReplacementHashesForGeometryHash(
      geometryHash, matchingMeshHashes);
  }

  // Multiple replacements for the same geometry generally represent skins or
  // material variants.  Without a unique source-material match, choosing one
  // automatically would be unsafe; leave those cases for an explicit alias.
  const XXH64_hash_t match = matchingMeshHashes.size() == 1
    ? matchingMeshHashes.front()
    : kEmptyHash;
  m_geometryHashReplacementCache[geometryHash] = match;

  if (match == kEmptyHash) {
    return nullptr;
  }

  resolvedMeshHash = match;
  return getReplacementsForMesh(resolvedMeshHash);
}

std::shared_ptr<const ReplacementBucket> AssetReplacer::getReplacementsForLight(XXH64_hash_t hash) {
  if (!RtxOptions::getEnableReplacementLights())
    return nullptr;

  for (auto& mod : m_modManager.mods()) {
    if (auto replacement = mod->replacements().get<AssetReplacement::eLight>(hash)) {
      return replacement;
    }
  }

  return nullptr;
}

std::shared_ptr<MaterialData> AssetReplacer::getReplacementMaterial(XXH64_hash_t hash) {
  if (!RtxOptions::getEnableReplacementMaterials())
    return nullptr;

  for (auto& mod : m_modManager.mods()) {
    std::shared_ptr<MaterialData> material;
    if (mod->replacements().getMaterial(hash, material)) {
      return material;
    }
  }

  return nullptr;
}

void AssetReplacer::initialize(const Rc<DxvkContext>& context) {
  // NV-DXVK start: [RTX Mod Load] the whole load, from the first mod's stage to the last mod's walk
  const auto started = std::chrono::steady_clock::now();
  // NV-DXVK end
  for (auto& mod : m_modManager.mods()) {
    // Each mod cancels internally too; this stops us starting the next one. Returning
    // rather than breaking skips the secret-replacement pass, which has nothing to do
    // over a mod set we deliberately stopped populating.
    if (m_modManager.isLoadingCancelled()) {
      return;
    }
    mod->load(context);
  }
  updateSecretReplacements();
  // NV-DXVK start: [RTX Mod Load]
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  Logger::info(str::format("[RTX Mod Load] all mods=", m_modManager.mods().size(), " ms=", uint64_t(ms + 0.5)));
  // NV-DXVK end
}

void AssetReplacer::garbageCollect(uint32_t frame) {
  for (auto& mod : m_modManager.mods()) {
    mod->replacements().garbageCollect(frame);
  }
}

bool AssetReplacer::checkForChanges(const Rc<DxvkContext>& context) {
  ScopedCpuProfileZone();

  bool changed = false;
  for (auto& mod : m_modManager.mods()) {
    changed |= mod->checkForChanges(context);
  }
  if (changed) {
    m_geometryHashReplacementCache.clear();
    updateSecretReplacements();
  }
  return changed;
}

bool AssetReplacer::applyPendingRebuilds(const Rc<DxvkContext>& context, AssetChanges& changes) {
  ScopedCpuProfileZone();

  bool applied = false;
  for (auto& mod : m_modManager.mods()) {
    applied |= mod->applyPendingRebuild(context, changes);
  }
  if (applied) {
    // Rebuilt tables can add or drop the mesh a geometry hash used to resolve to.
    m_geometryHashReplacementCache.clear();
    updateSecretReplacements();
  }
  return applied;
}

void AssetReplacer::onDestroy() {
  for (auto& mod : m_modManager.mods()) {
    mod->onDestroy();
  }
}

bool AssetReplacer::hasAnyMods() const {
  return !m_modManager.mods().empty();
}

bool AssetReplacer::areAllReplacementsLoaded() const {
  for (auto& mod : m_modManager.mods()) {
    if (mod->state().progressState != Mod::ProgressState::Loaded) {
      return false;
    }
  }

  return true;
}

std::vector<Mod::State> AssetReplacer::getReplacementStates() const {
  const auto& mods = m_modManager.mods();
  std::vector<Mod::State> modStates;
  modStates.reserve(mods.size());

  for (auto& mod : mods) {
    modStates.emplace_back(mod->state());
  }

  return modStates;
}

void AssetReplacer::requestReload() {
  for (auto& mod : m_modManager.mods()) {
    mod->requestReload();
  }
}

bool AssetReplacer::isReloadPending() const {
  for (auto& mod : m_modManager.mods()) {
    const auto p = mod->state();
    if (mod->isReloadRequested() || (p.progressState != Mod::ProgressState::Unloaded && p.progressState != Mod::ProgressState::Loaded)) {
      return true;
    }
  }

  return false;
}

void AssetReplacer::updateSecretReplacements() {
  bool updated = false;

  // NV-DXVK start: built here, then published whole: the About tab reads the published map on the present thread (GMod)
  SecretReplacements secretReplacements;
  // NV-DXVK end

  for (auto& mod : m_modManager.mods()) {
    if (mod->state().progressState != Mod::ProgressState::Loaded) {
      continue;
    }

    // Pull secret replacement info
    for (auto& secrets : mod->replacements().secretReplacements()) {
      for (auto& secret : secrets.second) {
        secretReplacements[secrets.first].emplace_back(
          SecretReplacement{secret.header,
                            secret.name,
                            secret.description,
                            secret.unlockHash,
                            secret.assetHash,
                            secret.replacementPath,
                            secret.bDisplayBeforeUnlocked,
                            secret.bExclusiveReplacement,
                            secret.variantId
          }
        );

        updated = true;
      }
    }
  }

  // Selected variants are user state keyed by asset hash, not data derived from the mod
  // tables, so they outlive a reload. Drop only selections whose variant is gone.
  m_variantInfos.erase_if([&secretReplacements](const auto& it) {
    if (it->second.selectedVariant == VariantInfo::kDefaultVariant) {
      return false;
    }
    const auto secrets = secretReplacements.find(it->first);
    if (secrets == secretReplacements.end()) {
      return true;
    }
    for (const auto& secret : secrets->second) {
      if (secret.variantId == it->second.selectedVariant) {
        return false;
      }
    }
    return true;
  });

  // NV-DXVK start
  m_secretHandoff.publish(std::move(secretReplacements), updated);
  // NV-DXVK end
}

namespace {
  std::string tostr(const remixapi_MaterialHandle& h) {
    static_assert(sizeof(h) == sizeof(uint64_t));
    return std::to_string(reinterpret_cast<uint64_t>(h));
  }
  std::string tostr(const remixapi_MeshHandle& h) {
    static_assert(sizeof(h) == sizeof(uint64_t));
    return std::to_string(reinterpret_cast<uint64_t>(h));
  }
}

void AssetReplacer::makeMaterialWithTexturePreload(DxvkContext& ctx, remixapi_MaterialHandle handle, MaterialData&& data) {
  auto [iter, isNew] = m_extMaterials.emplace(handle, std::move(data));

  if (!isNew) {
    Logger::info("Ignoring repeated material registration (handle=" + tostr(handle) + ") ");
    return;
  }
}

const MaterialData* AssetReplacer::accessExternalMaterial(remixapi_MaterialHandle handle) const {
  auto found = m_extMaterials.find(handle);
  if (found == m_extMaterials.end()) {
    return nullptr;
  }
  return found->second ? &found->second.value() : nullptr;
}

void AssetReplacer::destroyExternalMaterial(remixapi_MaterialHandle handle) {
  m_extMaterials.erase(handle);
}

void AssetReplacer::registerExternalMesh(remixapi_MeshHandle handle, std::vector<RasterGeometry>&& submeshes) {
  if (m_extMeshes.count(handle) > 0) {
    //Logger::info("Ignoring repeated mesh registration (handle=" + tostr(handle) + ") ");
    return;
  }

  // Tag each submesh with the external mesh handle so capture + runtime
  // use the same identity for replacement-lookup parity.
  for (auto& submesh : submeshes) {
    submesh.externalMesh = handle;
  }

  m_extMeshes.emplace(handle, std::make_shared<std::vector<RasterGeometry>>(std::move(submeshes)));
}

std::shared_ptr<const std::vector<RasterGeometry>> AssetReplacer::accessExternalMesh(remixapi_MeshHandle handle) const {
  auto found = m_extMeshes.find(handle);
  if (found == m_extMeshes.end()) {
    static const auto s_empty = std::make_shared<const std::vector<RasterGeometry>>();
    return s_empty;
  }
  return found->second;
}

void AssetReplacer::destroyExternalMesh(remixapi_MeshHandle handle) {
  m_extMeshes.erase(handle);
}

void AssetReplacer::registerExternalTexture(remixapi_TextureHandle handle, TextureRef&& texture, std::optional<remixapi_TexturePurpose> purpose) {
  ExternalTextureInfo& entry = m_extTextures[handle];
  ++entry.refCount;
  if (texture.isValid()) {
    entry.texture = std::move(texture);
    entry.purpose = purpose;
  }
}

std::optional<remixapi_TexturePurpose> AssetReplacer::accessExternalTexturePurpose(remixapi_TextureHandle handle) const {
  auto found = m_extTextures.find(handle);
  return found == m_extTextures.end() ? std::nullopt : found->second.purpose;
}

TextureRef AssetReplacer::accessExternalTexture(remixapi_TextureHandle handle) const {
  auto found = m_extTextures.find(handle);
  if (found == m_extTextures.end()) {
    return {};
  }
  return found->second.texture;
}

void AssetReplacer::destroyExternalTexture(remixapi_TextureHandle handle) {
  auto found = m_extTextures.find(handle);
  if (found != m_extTextures.end() && --found->second.refCount == 0) {
    m_extTextures.erase(found);
  }
}

void AssetReplacements::garbageCollect(uint32_t frame) {
  ScopedCpuProfileZone();

  // Visiting the whole table every frame might be expensive in large mods.
  // Instead we visit only a number of buckets per frame.
  static constexpr size_t kBucketsPerGarbageCollect = 256;

  std::vector<std::shared_ptr<MeshReplacement>> doomed;
  {
    std::lock_guard<sync::Spinlock> lock(m_spinlock);

    const size_t bucketCount = m_geometries.bucket_count();
    if (bucketCount == 0) {
      return;
    }

    if (m_garbageCollectBucket >= bucketCount) {
      m_garbageCollectBucket = 0;
    }

    const size_t lastBucket = std::min(m_garbageCollectBucket + kBucketsPerGarbageCollect, bucketCount);
    const uint32_t framesToKeepGeometry = numFramesToKeepGeometry();
    const uint32_t framesToKeepDeviceLocalGeometry = numFramesToKeepDeviceLocalGeometry();

    const auto collect = [&](const std::shared_ptr<MeshReplacement>& geometry) {
      if (geometry == nullptr || geometry->lastFrameUsed == std::numeric_limits<uint32_t>::max()) {
        return;
      }

      // releaseData() demotes a promoted geometry back to host memory first instead of releasing it.
      if (GeometryInitializer::isPromoted(geometry)) {
        if (frame - geometry->lastFrameUsed > framesToKeepDeviceLocalGeometry) {
          doomed.push_back(geometry);
        }
        return;
      }

      if (frame - geometry->lastFrameUsed <= framesToKeepGeometry) {
        return;
      }

      if (geometry->asset == nullptr || !GeometryInitializer::isReady(geometry)) {
        return;
      }

      doomed.push_back(geometry);
    };

    for (size_t bucket = m_garbageCollectBucket; bucket < lastBucket; ++bucket) {
      for (auto it = m_geometries.begin(bucket); it != m_geometries.end(bucket); ++it) {
        const auto& geometry = it->second;
        collect(geometry);

        // Parts are not stored in the replacements table, so they are visited through their submesh.
        if (geometry != nullptr) {
          for (const auto& part : geometry->parts) {
            collect(part);
          }
        }
      }
    }

    m_garbageCollectBucket = lastBucket;
  }

  // Wipe stale geometry data
  for (const auto& geometry : doomed) {
    GeometryInitializer::releaseData(geometry);
  }
}

std::vector<std::pair<std::string, std::vector<std::string>>> AssetReplacer::getTrackedUsdFiles() const {
  std::vector<std::pair<std::string, std::vector<std::string>>> result;

  for (const auto& mod : m_modManager.mods()) {
    std::string modPath = mod->path().string();
    std::vector<std::string> trackedFiles = mod->getTrackedFiles();

    if (!trackedFiles.empty()) {
      result.emplace_back(modPath, std::move(trackedFiles));
    }
  }

  return result;
}

std::vector<std::pair<std::string, std::vector<std::string>>> AssetReplacer::getAvailableUsdLayers() const {
  std::vector<std::pair<std::string, std::vector<std::string>>> result;

  for (const auto& mod : m_modManager.mods()) {
    std::string modPath = mod->path().string();

    // Check if this is a USD mod
    if (auto usdMod = dynamic_cast<UsdMod*>(mod.get())) {
      std::vector<std::string> availableLayers = usdMod->getAvailableLayers();

      if (!availableLayers.empty()) {
        result.emplace_back(modPath, std::move(availableLayers));
      }
    }
  }

  return result;
}

std::vector<std::pair<std::string, std::vector<std::string>>> AssetReplacer::getEnabledUsdLayers() const {
  std::vector<std::pair<std::string, std::vector<std::string>>> result;

  for (const auto& mod : m_modManager.mods()) {
    std::string modPath = mod->path().string();

    // Check if this is a USD mod
    if (auto usdMod = dynamic_cast<UsdMod*>(mod.get())) {
      std::vector<std::string> enabledLayers = usdMod->getEnabledLayers();

      if (!enabledLayers.empty()) {
        result.emplace_back(modPath, std::move(enabledLayers));
      }
    }
  }

  return result;
}

void AssetReplacer::setUsdLayerEnabled(const std::string& modPath, const std::string& layerPath, bool enabled) {
  for (const auto& mod : m_modManager.mods()) {
    if (mod->path().string() == modPath) {
      // Check if this is a USD mod
      if (auto usdMod = dynamic_cast<UsdMod*>(mod.get())) {
        usdMod->setLayerEnabled(layerPath, enabled);
        return;
      }
    }
  }

  Logger::warn(str::format("Could not find USD mod for path: ", modPath));
}

void AssetReplacer::refreshModsAndReloadStage(const Rc<DxvkContext>& context) {
  Logger::info("Starting full mods refresh and USD stage reload...");

  // Step 1: Force completion of any pending GPU operations
  Logger::info("Flushing GPU command list and waiting for device idle...");
  if (context.ptr()) {
    context->flushCommandList();
  }
  context->getDevice()->waitForIdle();

  // Step 2: Unload all current mods (this now properly waits for async operations)
  Logger::info("Unloading all current mods...");
  for (auto& mod : m_modManager.mods()) {
    mod->unload();
  }

  // Step 3: Clear all replacements
  Logger::info("Clearing all replacement data...");
  for (auto& mod : m_modManager.mods()) {
    mod->replacements().clear();
  }

  // Step 4: Refresh the mods directory to discover new/removed mods
  Logger::info("Refreshing mods directory...");
  m_modManager.refreshMods();
  Logger::info("Mods directory refreshed - rescanned for new/removed mods");

  // Step 5: Reload all mods (including any newly discovered ones)
  Logger::info("Reloading all mods...");
  for (auto& mod : m_modManager.mods()) {
    mod->load(context);
  }

  // Step 6: Update secret replacements
  Logger::info("Updating secret replacements...");
  updateSecretReplacements();

  Logger::info("Full mods refresh and USD stage reload completed successfully");
}

std::vector<std::pair<std::string, std::vector<UsdModTypes::LayerInfo>>> AssetReplacer::getUsdLayerHierarchy() const {
  std::vector<std::pair<std::string, std::vector<UsdModTypes::LayerInfo>>> result;

  for (const auto& mod : m_modManager.mods()) {
    std::string modPath = mod->path().string();

    // Check if this is a USD mod
    if (auto usdMod = dynamic_cast<UsdMod*>(mod.get())) {
      std::vector<UsdMod::LayerInfo> hierarchy = usdMod->getLayerHierarchy();

      if (!hierarchy.empty()) {
        std::vector<UsdModTypes::LayerInfo> convertedHierarchy;
        for (const auto& usdLayerInfo : hierarchy) {
          UsdModTypes::LayerInfo layerInfo;
          layerInfo.fullPath = usdLayerInfo.fullPath;
          layerInfo.parentPath = usdLayerInfo.parentPath;
          layerInfo.displayName = usdLayerInfo.displayName;
          layerInfo.depth = usdLayerInfo.depth;
          convertedHierarchy.push_back(layerInfo);
        }
        result.emplace_back(modPath, std::move(convertedHierarchy));
      }
    }
  }

  return result;
}

} // namespace dxvk
