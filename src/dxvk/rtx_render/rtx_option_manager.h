/*
* Copyright (c) 2026, NVIDIA CORPORATION. All rights reserved.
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

#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <algorithm>
#include <vector>

#include "../util/xxHash/xxhash.h"
#include "../util/util_export_macros.h"
#include "../util/util_fast_cache.h"
#include "rtx_option.h"  // For RtxOptionImpl static methods
#include "rtx_option_dynamic.h"

namespace dxvk {

  // Forward declarations
  class DxvkDevice;
  class Config;

  // Helper function to convert and clamp RtxOptionLayer priority value for components
  inline uint32_t clampComponentLayerPriority(float priorityValue) {
    uint32_t priority = static_cast<uint32_t>(std::round(priorityValue));
    return std::clamp(priority, kMinDynamicRtxOptionLayerPriority, kMaxDynamicRtxOptionLayerPriority);
  }

  // Non-templated helper class for global RtxOption operations
  // Use this for static operations that don't depend on a specific option type
  // This is the central hub for:
  // - Global option registry management
  // - Dirty option tracking
  // - Bulk operations on all options
  // - Serialization (save/load)
  class RtxOptionManager {
  public:
    using RtxOptionMap = std::map<XXH64_hash_t, RtxOptionImpl*>;
    using RtxOptionLayerMap = std::map<RtxOptionLayerKey, std::unique_ptr<RtxOptionLayer>>;

    // ============================================================================
    // Global registry access
    // ============================================================================
    
    // Map of options that have pending value changes
    static fast_unordered_cache<RtxOptionImpl*>& getDirtyOptionMap();
    
    // Global registry of all option layers. Layers join and leave it under the layer mutex and then the update
    // mutex; hold either to walk it (the render thread's graph acquires and releases layers).
    static RtxOptionLayerMap& getLayerRegistry();
    static std::mutex& getLayerMutex() { return s_layerMutex; }
    
    // Lookup a layer by its key
    static RtxOptionLayer* getLayer(const RtxOptionLayerKey& layerKey);

    // ============================================================================
    // Layer management
    // ============================================================================
    
    // Acquire a layer by config path and priority. Creates the layer if it doesn't exist.
    // Increments reference count. Each acquire must be matched with a release (for dynamic layers).
    // System layers (isSystemLayer=true) use reserved priorities and are never released.
    // Parameters:
    //   - configPath: Path to config file, or empty for programmatic layers
    //   - layerKey: Priority and name for the layer
    //   - blendStrength/blendThreshold: Blending parameters (default 1.0/0.1)
    //   - isSystemLayer: If true, validates priority is in system range; if false, clamps to dynamic range
    //   - config: Optional pre-loaded config (if null and configPath is set, loads from file)
    //   - modLayer: NV-DXVK (GMod): the layer applies only what a mod may set; see acquireModLayer
    static RtxOptionLayer* acquireLayer(
      const std::string& configPath, const RtxOptionLayerKey& layerKey,
      float blendStrength = 1.0f, float blendThreshold = 0.1f,
      bool isSystemLayer = false, const Config* config = nullptr, bool modLayer = false);

    // NV-DXVK start: the layer a mod's Remix Logic graph acquires (GMod: Remix mods come from any subscribed Workshop item)
    // A dynamic layer, as acquireLayer makes one, but only from a config file in a mod's folder below rtx-remix/mods
    // (rtx_mod_layer_policy.h), and it applies only the rendering options a mod may set and creates no dynamic options.
    // nullptr when the path is refused, or when the key is a layer of another kind. Release it with releaseLayer.
    static RtxOptionLayer* acquireModLayer(
      const std::string& configPath, const RtxOptionLayerKey& layerKey,
      float blendStrength, float blendThreshold);
    // NV-DXVK end
    
    // Release a previously acquired layer. Decrements the reference count.
    // When the count reaches zero, the layer is removed from the system.
    // Safe to call with nullptr (no-op).
    static void releaseLayer(const RtxOptionLayer* layer);

    // ============================================================================
    // Serialization
    // ============================================================================
    
    // Write all option values to config
    static void writeOptions(Config& options, const RtxOptionLayer* layer, bool changedOptionsOnly);
    
    // Generate markdown documentation for all options
    static bool writeMarkdownDocumentation(const char* outputMarkdownFilePath);
    
    // Load environment variable overrides for all options
    static void loadAllEnvironmentVariables();

    // ============================================================================
    // Bulk operations on all options
    // ============================================================================

    // Apply all pending set() calls, synchronize dirty option layers, and invoke onChange callbacks
    // Call at end of frame in dxvk-cs thread
    // forceOnChange causes callbacks for all dirty options, even if the resolved value is unchanged
    // Must not be called while holding s_layerMutex or the update mutex.
    static void applyPendingValues(DxvkDevice* device, bool forceOnChange);

    // Log all effective (resolved) RtxOption values
    static void logEffectiveValues();

    // Mark all options with onChange callbacks as dirty
    // Call once during initialization after all option layers are loaded
    static void markOptionsWithCallbacksDirty();

    // Remove all redundant values from a layer
    // A value is redundant if lower priority layers would resolve to the same value
    static size_t removeRedundantLayerValues(const RtxOptionLayer* layer);

    // When an RtxOption that is used during draw call translation is changed, this flag is set to true.
    // This flag is cleared at the start of SceneManager::onFrameEnd before processing any dirty options.
    // Call this only from the dxvk-cs thread.
    static bool isDrawcallTranslationInvalid();
    // Call this only from the dxvk-cs thread.
    static void clearDrawcallTranslationInvalid();

    // ============================================================================
    // Dynamic options (see documentation/RemixConfig.md, "Dynamic Option Namespaces")
    // ============================================================================

    // Registers a namespace and synchronously creates and resolves options for its keys in enabled layers.
    // Any thread, any time. Must not be called while holding s_layerMutex or the update mutex.
    static bool registerDynamicNamespace(const DynamicOptionNamespace& ns);

    // Validates a user layer value for a key in a registered namespace and queues it for the next applyPendingValues.
    // Requests are dropped if their layer is reloaded, cleared, disabled or replaced before they apply.
    // Must not be called while holding s_layerMutex or the update mutex.
    static DynamicOptionResult queueDynamicValue(const std::string& key, const std::string& value);

    // Validates and queues a value or removal for the next applyPendingValues. Without an explicit layer, the
    // target follows the namespace flags and the calling thread's RtxOptionLayerTarget, like RtxOption setters.
    // Requests are dropped if their layer is reloaded, cleared, disabled or replaced before they apply.
    // Must not be called while holding s_layerMutex or the update mutex.
    static DynamicOptionResult setDynamicValue(const std::string& key, const std::string& value, const RtxOptionLayer* layer = nullptr);
    static DynamicOptionResult clearDynamicValue(const std::string& key, const RtxOptionLayer* layer = nullptr);

    // Copies the resolved value of a dynamic option.
    // withOpinionsOnly: return nullopt unless some layer other than the default layer has a value.
    static std::optional<DynamicOptionValue> getDynamicValue(const std::string& key, bool withOpinionsOnly = false);

    // Copies all dynamic options whose full name starts with prefix, sorted by full name.
    // withOpinionsOnly: skip options that have no value outside the default layer.
    static std::vector<DynamicOptionEntry> enumerateDynamicOptions(const std::string& prefix, bool withOpinionsOnly);

    // Creates options for keys of registered namespaces present in the layer's config.
    // Takes only leaf locks, so it is safe under whichever lock the layer's caller holds.
    static void discoverDynamicOptions(const RtxOptionLayer& layer);

  private:
    static std::mutex s_layerMutex;
    static bool s_drawcallTranslationInvalid;
    
    // Remove a layer from the registry and all options (internal use only). Caller holds the layer and update mutexes.
    static bool unregisterLayer(const RtxOptionLayer* layer);

    // Applies queued dynamic value requests. Caller holds the update mutex.
    static void applyDynamicValueRequests();

    static DynamicOptionResult queueDynamicRequest(const std::string& key, const std::string* value, const RtxOptionLayer* layer);

    // True if any layer other than the default layer has a value. Caller holds the update mutex.
    static bool hasOpinion(const RtxOptionImpl& option);

    // Returns the option for key, creating an unpublished one in created if needed; nullptr on an
    // invalid suffix or hash collision. Caller holds the registry write mutex.
    static RtxOptionImpl* findOrCreateDynamicOptionLocked(const DynamicOptionNamespace& ns, const std::string& key,
                                                          std::vector<RtxOptionImpl*>& created);
  };

}  // namespace dxvk

// Export function for unit testing
extern "C" REMIXAPI bool writeMarkdownDocumentation(const char* outputMarkdownFilePath);
