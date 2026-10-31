/*
* Copyright (c) 2025-2026, NVIDIA CORPORATION. All rights reserved.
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

#include "../../../src/dxvk/rtx_render/rtx_option.h"
#include "../../../src/dxvk/rtx_render/rtx_option_layer.h"
#include "../../../src/dxvk/rtx_render/rtx_option_manager.h"
#include "../../../src/util/config/config.h"
#include "../../../src/util/util_hash_set_layer.h"
#include "../../../src/util/util_welcome_policy.h"

#include "../../test_utils.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <filesystem>
#include <thread>

namespace dxvk {
  // Logger needed by some shared code used in this Unit Test.
  Logger Logger::s_instance("test_option_layer_export.log");

namespace option_layer_export_test {

  // ============================================================================
  // Test Configuration and Helpers
  // ============================================================================
  
  // Test layer keys for unit tests (using dynamic priority range)
  static constexpr RtxOptionLayerKey kTestLayerKey = { 1000, "TestExportLayer" };
  
  // Helper macro for test assertions
  #define TEST_ASSERT(condition, message) \
    do { \
      if (!(condition)) { \
        std::ostringstream oss; \
        oss << "FAILED: " << __FUNCTION__ << " line " << __LINE__ << ": " << message; \
        throw DxvkError(oss.str()); \
      } \
    } while(0)

  // Helper to clean up test files
  void cleanupTestFile(const std::string& path) {
    if (std::filesystem::exists(path)) {
      std::filesystem::remove(path);
    }
  }

  // Helper to read a config file and verify option values
  std::string readOptionFromFile(const std::string& filePath, const std::string& optionName) {
    Config config = Config::getOptionLayerConfig(filePath);
    if (!config.findOption(optionName.c_str())) {
      return "";
    }
    return config.getOption<std::string>(optionName.c_str(), "");
  }

  // ============================================================================
  // Test Options (created as test globals)
  // ============================================================================
  
  // Define test options to use in the tests - must be in a class for RTX_OPTION macro
  class TestExportOptions {
  public:
    RTX_OPTION("rtx.test.export", int32_t, testIntOption, 42, "Test integer option for export");
    RTX_OPTION("rtx.test.export", float, testFloatOption, 3.14f, "Test float option for export");
    RTX_OPTION("rtx.test.export", std::string, testStringOption, "default", "Test string option for export");
    RTX_OPTION("rtx.test.export", fast_unordered_set, testHashSetOption, {}, "Test hash set option for export");
  };

  // ============================================================================
  // Test: Export Added Options (New File)
  // ============================================================================
  
  void testExportAddedOptionsNewFile() {
    std::cout << "Testing: Export added options to new file..." << std::endl;
    
    const std::string testFile = "test_export_added_new.conf";
    const std::string layerFile = "test_layer_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create a layer with an empty config (simulates rtx.conf with no options)
      Config emptyConfig;
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &emptyConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Set values on the layer (these will be "added" since the saved config is empty)
      TestExportOptions::testIntOption.setImmediately(100, layer);
      TestExportOptions::testFloatOption.setImmediately(2.71f, layer);
      TestExportOptions::testStringOption.setImmediately(std::string("test_value"), layer);
      
      // Export unsaved changes
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Verify the exported file contains the correct values
      TEST_ASSERT(std::filesystem::exists(testFile), "Export file should exist");
      
      std::string intValue = readOptionFromFile(testFile, "rtx.test.export.testIntOption");
      TEST_ASSERT(intValue == "100", "Int option should be exported correctly");
      
      std::string floatValue = readOptionFromFile(testFile, "rtx.test.export.testFloatOption");
      TEST_ASSERT(std::stof(floatValue) == 2.71f, "Float option should be exported correctly");
      
      std::string stringValue = readOptionFromFile(testFile, "rtx.test.export.testStringOption");
      TEST_ASSERT(stringValue == "test_value", "String option should be exported correctly");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export Modified Options
  // ============================================================================
  
  void testExportModifiedOptions() {
    std::cout << "Testing: Export modified options..." << std::endl;
    
    const std::string testFile = "test_export_modified.conf";
    const std::string layerFile = "test_layer_modified_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create a config with initial values
      Config initialConfig;
      initialConfig.setOption("rtx.test.export.testIntOption", 42);
      initialConfig.setOption("rtx.test.export.testFloatOption", 3.14f);
      
      // Create a layer with the initial config
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Modify the values
      TestExportOptions::testIntOption.setImmediately(200, layer);
      TestExportOptions::testFloatOption.setImmediately(6.28f, layer);
      
      // Export unsaved changes
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Verify the exported file contains the modified values
      std::string intValue = readOptionFromFile(testFile, "rtx.test.export.testIntOption");
      TEST_ASSERT(intValue == "200", "Modified int option should be exported");
      
      std::string floatValue = readOptionFromFile(testFile, "rtx.test.export.testFloatOption");
      TEST_ASSERT(std::stof(floatValue) == 6.28f, "Modified float option should be exported");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export HashSet - Add New Hashes
  // ============================================================================
  
  void testExportHashSetAddNew() {
    std::cout << "Testing: Export hash set with new hashes..." << std::endl;
    
    const std::string testFile = "test_export_hashset_add.conf";
    const std::string layerFile = "test_layer_hashset_add_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create a config with initial hashes
      Config initialConfig;
      initialConfig.setOption("rtx.test.export.testHashSetOption", std::string("0x1111111111111111, 0x2222222222222222"));
      
      // Create a layer with the initial config
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Add new hashes to the set
      fast_unordered_set newHashes;
      newHashes.insert(0x1111111111111111);  // Already in saved config
      newHashes.insert(0x2222222222222222);  // Already in saved config  
      newHashes.insert(0x3333333333333333);  // New hash
      newHashes.insert(0x4444444444444444);  // New hash
      TestExportOptions::testHashSetOption.setImmediately(newHashes, layer);
      
      // Export unsaved changes
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Verify the exported file contains only the new hashes
      Config exportedConfig = Config::getOptionLayerConfig(testFile);
      std::vector<std::string> exportedHashes = exportedConfig.getOption<std::vector<std::string>>("rtx.test.export.testHashSetOption");
      HashSetLayer parsedHashes;
      parsedHashes.parseFromStrings(exportedHashes);
      
      // Should contain only the two new hashes (delta export)
      TEST_ASSERT(parsedHashes.hasPositive(0x3333333333333333), "Should contain new hash 0x3333");
      TEST_ASSERT(parsedHashes.hasPositive(0x4444444444444444), "Should contain new hash 0x4444");
      TEST_ASSERT(!parsedHashes.hasPositive(0x1111111111111111), "Should NOT contain old hash 0x1111 (already in saved config)");
      TEST_ASSERT(!parsedHashes.hasPositive(0x2222222222222222), "Should NOT contain old hash 0x2222 (already in saved config)");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export HashSet - Add then Remove Creates Negative Opinion
  // ============================================================================
  
  void testExportHashSetAddThenRemove() {
    std::cout << "Testing: Add hash then remove hash creates negative opinion..." << std::endl;
    
    const std::string testFile = "test_export_hashset_add_remove.conf";
    const std::string layerFile = "test_layer_hashset_add_remove_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create initial config with NO hashes
      Config initialConfig;
      
      // Create layer with empty hash set
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Add a hash
      TestExportOptions::testHashSetOption.addHash(0x1111111111111111, layer);
      
      // Then remove the same hash - this should create a negative opinion
      TestExportOptions::testHashSetOption.removeHash(0x1111111111111111, layer);
      
      // Export changes
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Parse the exported file
      Config exportedConfig = Config::getOptionLayerConfig(testFile);
      std::vector<std::string> exportedHashStrings = exportedConfig.getOption<std::vector<std::string>>("rtx.test.export.testHashSetOption");
      HashSetLayer exportedHashes;
      exportedHashes.parseFromStrings(exportedHashStrings);
      
      // The exported file should contain a negative opinion (the user explicitly removed this hash)
      TEST_ASSERT(exportedHashes.hasNegative(0x1111111111111111), "Should have negative opinion after add→remove");
      TEST_ASSERT(!exportedHashes.hasPositive(0x1111111111111111), "Should NOT have positive opinion after add→remove");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export HashSet - Conflicting Opinions (Positive vs Negative)
  // ============================================================================
  
  void testExportHashSetConflictingOpinions() {
    std::cout << "Testing: Export hash set - removing hash to create negative opinion..." << std::endl;
    
    const std::string testFile = "test_export_hashset_negative.conf";
    const std::string layerFile = "test_layer_hashset_negative_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create initial config with two hashes
      Config initialConfig;
      initialConfig.setOption("rtx.test.export.testHashSetOption", std::string("0x1111111111111111, 0x2222222222222222"));
      
      // Create layer with initial hashes
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Verify initial state has both hashes
      const Config& savedConfig = layer->getConfig();
      std::vector<std::string> savedHashStrings = savedConfig.getOption<std::vector<std::string>>("rtx.test.export.testHashSetOption");
      HashSetLayer savedHashes;
      savedHashes.parseFromStrings(savedHashStrings);
      TEST_ASSERT(savedHashes.hasPositive(0x1111111111111111), "Should have positive opinion for hash 0x1111 initially");
      TEST_ASSERT(savedHashes.hasPositive(0x2222222222222222), "Should have positive opinion for hash 0x2222 initially");
      
      // Use the proper API to remove hash 0x1111 - this creates a negative opinion
      TestExportOptions::testHashSetOption.removeHash(0x1111111111111111, layer);
      
      // Export to a new file
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Parse the exported file
      Config exportedConfig = Config::getOptionLayerConfig(testFile);
      std::vector<std::string> exportedHashStrings = exportedConfig.getOption<std::vector<std::string>>("rtx.test.export.testHashSetOption");
      HashSetLayer exportedHashes;
      exportedHashes.parseFromStrings(exportedHashStrings);
      
      // The exported file should contain a negative opinion for the removed hash
      TEST_ASSERT(exportedHashes.hasNegative(0x1111111111111111), "Should have negative opinion for removed hash 0x1111");
      TEST_ASSERT(!exportedHashes.hasPositive(0x1111111111111111), "Should NOT have positive opinion for removed hash 0x1111");
      TEST_ASSERT(!exportedHashes.hasPositive(0x2222222222222222), "Should NOT have positive opinion for unchanged hash 0x2222 (delta export)");
      TEST_ASSERT(!exportedHashes.hasNegative(0x2222222222222222), "Should NOT have negative opinion for kept hash 0x2222");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export HashSet - Merge with Existing File
  // ============================================================================
  
  void testExportHashSetMergeWithExistingFile() {
    std::cout << "Testing: Export hash set merge with existing file..." << std::endl;
    
    const std::string testFile = "test_export_hashset_merge.conf";
    const std::string layerFile = "test_layer_hashset_merge_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create an existing export file with some hashes
      Config existingConfig;
      existingConfig.setOption("rtx.test.export.testHashSetOption", std::string("0x5555555555555555, 0x6666666666666666"));
      Config::serializeCustomConfig(existingConfig, testFile, "rtx.");
      
      // Create a layer with initial config (different from existing file)
      Config initialConfig;
      initialConfig.setOption("rtx.test.export.testHashSetOption", std::string("0x1111111111111111"));
      
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Add new hashes (delta from initial config)
      fast_unordered_set newHashes;
      newHashes.insert(0x1111111111111111);  // Already in initial config
      newHashes.insert(0x7777777777777777);  // New hash (delta)
      TestExportOptions::testHashSetOption.setImmediately(newHashes, layer);
      
      // Export unsaved changes (should merge with existing file)
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Verify the exported file contains merged hashes
      Config exportedConfig = Config::getOptionLayerConfig(testFile);
      std::vector<std::string> exportedHashes = exportedConfig.getOption<std::vector<std::string>>("rtx.test.export.testHashSetOption");
      HashSetLayer parsedHashes;
      parsedHashes.parseFromStrings(exportedHashes);
      
      // Should contain: existing file hashes + new delta
      TEST_ASSERT(parsedHashes.hasPositive(0x5555555555555555), "Should keep existing hash 0x5555");
      TEST_ASSERT(parsedHashes.hasPositive(0x6666666666666666), "Should keep existing hash 0x6666");
      TEST_ASSERT(parsedHashes.hasPositive(0x7777777777777777), "Should add new delta hash 0x7777");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export HashSet - Conflicting Opinions in Merge
  // ============================================================================
  
  void testExportHashSetConflictInMerge() {
    std::cout << "Testing: Export hash set with conflicting opinions during merge..." << std::endl;
    
    const std::string testFile = "test_export_hashset_conflict_merge.conf";
    const std::string layerFile = "test_layer_hashset_conflict_merge_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Test Case 1: Existing file has positive, layer adds negative (should override to negative)
      // Create an existing export file with positive opinions for two hashes
      Config existingConfig;
      existingConfig.setOption("rtx.test.export.testHashSetOption", std::string("0x1111111111111111, 0x2222222222222222"));
      Config::serializeCustomConfig(existingConfig, testFile, "rtx.");
      
      // Create a layer with empty initial config
      Config initialConfig;
      
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Add hash 0x2222 (positive opinion)
      TestExportOptions::testHashSetOption.addHash(0x2222222222222222, layer);
      
      // Add negative opinion for 0x1111 (conflicts with existing file's positive)
      TestExportOptions::testHashSetOption.removeHash(0x1111111111111111, layer);
      
      // Export unsaved changes (negative should override file's positive)
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Verify the exported file has negative opinion for 0x1111, but still has 0x2222
      Config exportedConfig = Config::getOptionLayerConfig(testFile);
      std::vector<std::string> exportedHashes = exportedConfig.getOption<std::vector<std::string>>("rtx.test.export.testHashSetOption");
      HashSetLayer parsedHashes;
      parsedHashes.parseFromStrings(exportedHashes);
      
      TEST_ASSERT(parsedHashes.hasNegative(0x1111111111111111), "Should have negative opinion for 0x1111 (overriding file's positive)");
      TEST_ASSERT(!parsedHashes.hasPositive(0x1111111111111111), "Should NOT have positive opinion for 0x1111");
      TEST_ASSERT(parsedHashes.hasPositive(0x2222222222222222), "Should still have positive opinion for 0x2222");
      TEST_ASSERT(!parsedHashes.hasNegative(0x2222222222222222), "Should NOT have negative opinion for 0x2222");
      
      // Test Case 2: Existing file has negative, layer adds positive (should override to positive)
      // Update the file to have a negative opinion for 0x3333 and positive for 0x4444
      existingConfig.setOption("rtx.test.export.testHashSetOption", std::string("-0x3333333333333333, 0x4444444444444444"));
      Config::serializeCustomConfig(existingConfig, testFile, "rtx.");
      
      // Re-acquire layer with empty config
      RtxOptionManager::releaseLayer(layer);
      layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to re-acquire layer");
      
      // Add positive opinion for 0x3333 (conflicts with file's negative)
      TestExportOptions::testHashSetOption.addHash(0x3333333333333333, layer);
      
      // Add positive opinion for 0x4444 (matches file's positive - redundant but should work)
      TestExportOptions::testHashSetOption.addHash(0x4444444444444444, layer);
      
      // Export unsaved changes (positive should override file's negative)
      result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Verify the exported file has positive opinion for 0x3333 (overriding negative) and 0x4444
      exportedConfig = Config::getOptionLayerConfig(testFile);
      exportedHashes = exportedConfig.getOption<std::vector<std::string>>("rtx.test.export.testHashSetOption");
      parsedHashes.clearAll();
      parsedHashes.parseFromStrings(exportedHashes);
      
      TEST_ASSERT(parsedHashes.hasPositive(0x3333333333333333), "Should have positive opinion for 0x3333 (overriding file's negative)");
      TEST_ASSERT(!parsedHashes.hasNegative(0x3333333333333333), "Should NOT have negative opinion for 0x3333");
      TEST_ASSERT(parsedHashes.hasPositive(0x4444444444444444), "Should have positive opinion for 0x4444");
      TEST_ASSERT(!parsedHashes.hasNegative(0x4444444444444444), "Should NOT have negative opinion for 0x4444");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export Non-HashSet Options - Overwrite in Merge
  // ============================================================================
  
  void testExportNonHashSetMergeOverwrite() {
    std::cout << "Testing: Export non-hash set options overwrite in merge..." << std::endl;
    
    const std::string testFile = "test_export_merge_overwrite.conf";
    const std::string layerFile = "test_layer_merge_overwrite_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create an existing export file
      Config existingConfig;
      existingConfig.setOption("rtx.test.export.testIntOption", 999);
      existingConfig.setOption("rtx.test.export.testStringOption", std::string("old_value"));
      Config::serializeCustomConfig(existingConfig, testFile, "rtx.");
      
      // Create a layer with initial config
      Config initialConfig;
      initialConfig.setOption("rtx.test.export.testIntOption", 42);
      
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Modify the value
      TestExportOptions::testIntOption.setImmediately(300, layer);
      
      // Export unsaved changes (should overwrite existing value)
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(result, "Export should succeed");
      
      // Verify the exported file has the new value (not merged, overwritten)
      std::string intValue = readOptionFromFile(testFile, "rtx.test.export.testIntOption");
      TEST_ASSERT(intValue == "300", "Should overwrite with new value, not merge");
      
      // Verify other option from existing file is preserved
      std::string stringValue = readOptionFromFile(testFile, "rtx.test.export.testStringOption");
      TEST_ASSERT(stringValue == "old_value", "Should preserve unrelated options from existing file");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Test: Export with No Unsaved Changes
  // ============================================================================
  
  void testExportNoUnsavedChanges() {
    std::cout << "Testing: Export with no unsaved changes..." << std::endl;
    
    const std::string testFile = "test_export_no_changes.conf";
    const std::string layerFile = "test_layer_no_changes_source.conf";
    cleanupTestFile(testFile);
    cleanupTestFile(layerFile);
    
    try {
      // Create a layer with initial config
      Config initialConfig;
      initialConfig.setOption("rtx.test.export.testIntOption", 42);
      
      const RtxOptionLayer* layer = RtxOptionManager::acquireLayer(layerFile, kTestLayerKey, 1.0f, 0.1f, false, &initialConfig);
      TEST_ASSERT(layer != nullptr, "Failed to acquire layer");
      
      // Don't modify anything - no unsaved changes
      
      // Try to export (should fail or return false)
      bool result = layer->exportUnsavedChanges(testFile);
      TEST_ASSERT(!result, "Export should fail when there are no unsaved changes");
      
      // Verify no file was created
      TEST_ASSERT(!std::filesystem::exists(testFile), "No file should be created when there are no changes");
      
      // Cleanup
      RtxOptionManager::releaseLayer(layer);
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      
      std::cout << "  PASSED" << std::endl;
    } catch (const DxvkError& e) {
      cleanupTestFile(testFile);
      cleanupTestFile(layerFile);
      throw;
    }
  }

  // ============================================================================
  // Failed disk operations must not replace either the saved baseline or live values.
  void testSaveFailureAndReload() {
    const std::string path = "test_persistent_settings.conf";
    cleanupTestFile(path);
    Config original;
    original.setOption("rtx.test.export.testFloatOption", 1.25f);
    original.setOption("rtx.unregistered.keep", std::string("authored"));
    TEST_ASSERT(Config::serializeCustomConfig(original, path), "Initial save failed");
    auto* layer = const_cast<RtxOptionLayer*>(RtxOptionManager::acquireLayer(path, kTestLayerKey));
    TEST_ASSERT(layer, "Layer missing");
    TestExportOptions::testFloatOption.setImmediately(0.f, layer);
    TEST_ASSERT(layer->hasUnsavedChanges(), "An intentional zero should be unsaved");

    const HANDLE locked = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    TEST_ASSERT(locked != INVALID_HANDLE_VALUE, "Could not lock original");
    const bool savedWhileLocked = layer->save();
    const bool stillUnsaved = layer->hasUnsavedChanges();
    CloseHandle(locked);
    TEST_ASSERT(!savedWhileLocked && stillUnsaved, "Failed save was reported as saved");
    TEST_ASSERT(readOptionFromFile(path, "rtx.test.export.testFloatOption") == "1.25", "Failed save damaged original");
    TEST_ASSERT(layer->save() && !layer->hasUnsavedChanges(), "Retry did not save");
    TEST_ASSERT(readOptionFromFile(path, "rtx.test.export.testFloatOption") == "0", "Saved zero lost");
    TEST_ASSERT(readOptionFromFile(path, "rtx.unregistered.keep") == "authored", "Unknown setting lost");

    TestExportOptions::testFloatOption.setImmediately(2.5f, layer);
    const HANDLE unreadable = CreateFileA(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    TEST_ASSERT(unreadable != INVALID_HANDLE_VALUE, "Could not lock reads");
    const bool loadedWhileLocked = layer->reload();
    CloseHandle(unreadable);
    TEST_ASSERT(!loadedWhileLocked, "Unreadable file was reported as loaded");
    TEST_ASSERT(layer->hasUnsavedChanges(), "Failed reload lost live changes");
    TEST_ASSERT(layer->save(), "Save after failed reload failed");
    TEST_ASSERT(readOptionFromFile(path, "rtx.test.export.testFloatOption") == "2.5", "Failed reload changed live value");
    TestExportOptions::testFloatOption.setImmediately(0.f, layer);
    TEST_ASSERT(layer->reload() && !layer->hasUnsavedChanges(), "Successful reload failed");

    Config absentDirectory;
    absentDirectory.setOption("rtx.test", 1);
    TEST_ASSERT(!Config::serializeCustomConfig(absentDirectory, "absent-settings-dir/test.conf"), "Missing directory save succeeded");
    RtxOptionManager::releaseLayer(layer);
    cleanupTestFile(path);
    for (const auto& entry : std::filesystem::directory_iterator(".")) {
      TEST_ASSERT(entry.path().filename().string().find(path + ".tmp-") != 0, "Staged file leaked");
    }
  }

  void testWelcomePolicy() {
    namespace fs = std::filesystem;
    const fs::path root = "test_welcome_policy";
    fs::create_directories(root / "sdk");
    const auto preferences = root / "preferences.conf";
    const auto consent = root / "sdk/user-consent";
    Config legacy;
    legacy.setOption(diagnostics::kCrashKey, true);
    legacy.setOption(diagnostics::kUsageKey, true);
    legacy.setOption(diagnostics::kNeverShowKey, true);
    legacy.setOption("unrelated", std::string("kept"));
    TEST_ASSERT(Config::serializeCustomConfig(legacy, preferences.string()), "Fixture save failed");
    { std::ofstream stream(consent); stream << "1"; }
    LocalData::Scope scope([&] { return preferences.string(); });
    TEST_ASSERT(!diagnostics::allowCrash(scope) && !diagnostics::allowUsage(scope), "Legacy defaults counted as consent");
    TEST_ASSERT(diagnostics::initializePolicy(scope, root / "sdk"), "Consent migration failed");
    TEST_ASSERT(!diagnostics::allowCrash(scope) && !diagnostics::allowUsage(scope), "Migration opted in");
    TEST_ASSERT(!fs::exists(root / "sdk") && fs::exists(root / "sdk.before-default-decline.0/user-consent"), "Legacy SDK data was not archived");
    TEST_ASSERT(scope.get<bool>(diagnostics::kNeverShowKey, false), "Permanent dismissal lost");
    TEST_ASSERT(scope.get<std::string>("unrelated", "") == "kept", "Unrelated preference lost");

    TEST_ASSERT(diagnostics::saveChoices(scope, true, false, true), "Explicit choice failed");
    LocalData::Scope restart([&] { return preferences.string(); });
    TEST_ASSERT(diagnostics::allowCrash(restart) && !diagnostics::allowUsage(restart), "Explicit choice did not persist");
    TEST_ASSERT(diagnostics::initializePolicy(restart, root / "sdk"), "Confirmed consent was reset");
    TEST_ASSERT(diagnostics::saveChoices(restart, false, false, true), "Explicit opt-out failed");

    const HANDLE lock = CreateFileA(preferences.string().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    TEST_ASSERT(lock != INVALID_HANDLE_VALUE, "Could not lock preferences");
    const bool changed = diagnostics::saveChoices(restart, true, true, false);
    CloseHandle(lock);
    TEST_ASSERT(!changed && !diagnostics::allowCrash(restart) && !diagnostics::allowUsage(restart), "Failed save granted consent");
    TEST_ASSERT(restart.get<bool>(diagnostics::kNeverShowKey, false), "Failed save lost dismissal");

    fs::create_directories(root / "sdk");
    { std::ofstream stream(consent); stream << "1"; }
    TEST_ASSERT(diagnostics::initializePolicy(restart, root / "sdk"), "Stale SDK grant was not revoked");
    TEST_ASSERT(!fs::exists(consent) && fs::exists(root / "sdk/user-consent.before-default-decline.0"), "Stale grant was not archived");
    TEST_ASSERT(diagnostics::initializePolicy(restart, root / "sdk"), "Repeated startup failed");

    diagnostics::WelcomeDismissal timer;
    TEST_ASSERT(!timer.update(0.0, false) && timer.secondsLeft(0.0) == 12, "Countdown did not start on display");
    TEST_ASSERT(!timer.update(11.999, false) && timer.update(12.0, false), "12-second dismissal incorrect");
    timer.reset();
    TEST_ASSERT(!timer.update(100.0, false), "Reopen reused previous deadline");
    TEST_ASSERT(!timer.update(111.99, true) && !timer.update(1000.0, false), "Interaction did not cancel dismissal");
    timer.reset();
    TEST_ASSERT(!timer.update(2000.0, true) && !timer.update(2012.0, false), "First-frame explicit interaction was lost");
    fs::remove_all(root);
  }

  // A file that does not exist is a complete, empty configuration: Discard Changes and Revert All must
  // discard edits on a fresh profile, where user.conf (or rtx.conf) does not exist yet.
  void testReloadWithoutFile() {
    std::cout << "Testing: Reload of a layer whose file does not exist..." << std::endl;
    const std::string path = "test_absent_settings.conf";
    cleanupTestFile(path);
    bool loaded = false;
    TEST_ASSERT(Config::getOptionLayerConfig(path, &loaded).getOptions().empty() && loaded, "A missing file was not read as empty");
    loaded = false;
    Config::getOptionLayerConfig("absent-settings-dir/user.conf", &loaded);
    TEST_ASSERT(loaded, "A file in a missing folder was not read as empty");

    auto* layer = const_cast<RtxOptionLayer*>(RtxOptionManager::acquireLayer(path, kTestLayerKey));
    TEST_ASSERT(layer && !layer->readFailed(), "A missing file blocked its layer");
    TestExportOptions::testFloatOption.setImmediately(0.5f, layer);
    TEST_ASSERT(layer->hasUnsavedChanges(), "An edit was not unsaved");
    TEST_ASSERT(layer->reload(), "Reloading a missing file failed");
    TEST_ASSERT(!layer->hasUnsavedChanges() && !layer->hasValues(), "Reloading a missing file kept the edit");
    TEST_ASSERT(!std::filesystem::exists(path), "Reloading created the file");
    RtxOptionManager::releaseLayer(layer);
    std::cout << "  PASSED" << std::endl;
  }

  // A file that exists but cannot be read when its layer is created (held by a sync or backup tool)
  // must not be replaced by a save or an export of this session's values until a reload reads it.
  void testUnreadableLayerFile() {
    std::cout << "Testing: Save and export are blocked while the layer's file could not be read..." << std::endl;
    const std::string path = "test_unreadable_settings.conf";
    const std::string exportPath = "test_unreadable_export.conf";
    cleanupTestFile(path);
    cleanupTestFile(exportPath);
    Config original;
    original.setOption("rtx.test.export.testIntOption", 7);
    original.setOption("rtx.unregistered.keep", std::string("authored"));
    TEST_ASSERT(Config::serializeCustomConfig(original, path), "Fixture save failed");

    HANDLE exclusive = CreateFileA(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    TEST_ASSERT(exclusive != INVALID_HANDLE_VALUE, "Could not hold the file");
    bool loaded = true;
    Config::getOptionLayerConfig(path, &loaded);
    auto* layer = const_cast<RtxOptionLayer*>(RtxOptionManager::acquireLayer(path, kTestLayerKey));
    CloseHandle(exclusive);
    TEST_ASSERT(!loaded, "An unreadable file was read as complete");
    TEST_ASSERT(layer && layer->readFailed(), "An unreadable file did not block its layer");

    TestExportOptions::testFloatOption.setImmediately(0.25f, layer);
    TEST_ASSERT(layer->hasUnsavedChanges(), "An edit was not unsaved");
    TEST_ASSERT(!layer->save() && layer->hasUnsavedChanges(), "Save replaced a file it never read");
    TEST_ASSERT(!layer->exportUnsavedChanges(exportPath) && !std::filesystem::exists(exportPath), "Export ran without the saved settings");
    TEST_ASSERT(readOptionFromFile(path, "rtx.test.export.testIntOption") == "7" &&
                readOptionFromFile(path, "rtx.unregistered.keep") == "authored" &&
                readOptionFromFile(path, "rtx.test.export.testFloatOption").empty(), "The unread file changed");

    TEST_ASSERT(layer->reload() && !layer->readFailed() && !layer->hasUnsavedChanges(), "Reload did not read the file");
    TestExportOptions::testFloatOption.setImmediately(0.75f, layer);
    TEST_ASSERT(layer->save(), "Save after a successful reload failed");
    TEST_ASSERT(readOptionFromFile(path, "rtx.test.export.testIntOption") == "7" &&
                readOptionFromFile(path, "rtx.unregistered.keep") == "authored" &&
                readOptionFromFile(path, "rtx.test.export.testFloatOption") == "0.75", "Saved settings were lost");

    // An export target that exists but cannot be read is not replaced with only these changes either.
    TestExportOptions::testFloatOption.setImmediately(1.5f, layer);
    Config exported;
    exported.setOption("rtx.test.export.testStringOption", std::string("kept"));
    TEST_ASSERT(Config::serializeCustomConfig(exported, exportPath), "Export fixture failed");
    exclusive = CreateFileA(exportPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    TEST_ASSERT(exclusive != INVALID_HANDLE_VALUE, "Could not hold the export file");
    const bool exportedWhileHeld = layer->exportUnsavedChanges(exportPath);
    CloseHandle(exclusive);
    TEST_ASSERT(!exportedWhileHeld && readOptionFromFile(exportPath, "rtx.test.export.testStringOption") == "kept" &&
                readOptionFromFile(exportPath, "rtx.test.export.testFloatOption").empty(), "Export replaced an unread file");
    TEST_ASSERT(layer->exportUnsavedChanges(exportPath) && readOptionFromFile(exportPath, "rtx.test.export.testStringOption") == "kept" &&
                readOptionFromFile(exportPath, "rtx.test.export.testFloatOption") == "1.5", "Export did not merge");

    RtxOptionManager::releaseLayer(layer);
    cleanupTestFile(path);
    cleanupTestFile(exportPath);
    std::cout << "  PASSED" << std::endl;
  }

  // Preferences that exist but cannot be read hold choices this session does not know: the policy
  // must neither archive the SDK database nor save over them.
  void testUnreadablePreferences() {
    std::cout << "Testing: Unreadable preferences are not replaced..." << std::endl;
    namespace fs = std::filesystem;
    const fs::path root = "test_unreadable_preferences";
    fs::remove_all(root);
    fs::create_directories(root / "sdk");
    const auto preferences = root / "preferences.conf";
    const auto consent = root / "sdk/user-consent";
    Config saved;
    saved.setOption(diagnostics::kPolicyKey, diagnostics::kPolicyVersion);
    saved.setOption(diagnostics::kCrashKey, false);
    saved.setOption(diagnostics::kUsageKey, true);
    saved.setOption(diagnostics::kNeverShowKey, true);
    saved.setOption("unrelated", std::string("kept"));
    TEST_ASSERT(Config::serializeCustomConfig(saved, preferences.string()), "Fixture save failed");
    { std::ofstream stream(consent); stream << "1"; }

    const HANDLE exclusive = CreateFileA(preferences.string().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    TEST_ASSERT(exclusive != INVALID_HANDLE_VALUE, "Could not hold preferences");
    LocalData::Scope scope([&] { return preferences.string(); });
    const bool readFailed = scope.readFailed();
    CloseHandle(exclusive);
    TEST_ASSERT(readFailed, "Unreadable preferences were read as empty");
    TEST_ASSERT(!diagnostics::allowCrash(scope) && !diagnostics::allowUsage(scope), "Unknown choices granted reporting");
    TEST_ASSERT(!diagnostics::initializePolicy(scope, root / "sdk"), "The policy ran on unknown choices");
    TEST_ASSERT(fs::exists(consent) && !fs::exists(root / "sdk.before-default-decline.0") &&
                !fs::exists(root / "sdk/user-consent.before-default-decline.0"), "SDK data was archived");
    TEST_ASSERT(!diagnostics::saveChoices(scope, false, false, false) && !scope.save(), "Unread preferences were saved over");

    LocalData::Scope restart([&] { return preferences.string(); });
    TEST_ASSERT(!restart.readFailed() && restart.get<int>(diagnostics::kPolicyKey, 0) == diagnostics::kPolicyVersion &&
                restart.get<bool>(diagnostics::kUsageKey, false) && restart.get<bool>(diagnostics::kNeverShowKey, false) &&
                restart.get<std::string>("unrelated", "") == "kept", "Unread preferences changed");

    LocalData::Scope fresh([&] { return (root / "absent.conf").string(); });
    TEST_ASSERT(!fresh.readFailed() && diagnostics::saveChoices(fresh, false, true, false) && fs::exists(root / "absent.conf"),
                "Missing preferences could not be created");
    fs::remove_all(root);
    std::cout << "  PASSED" << std::endl;
  }

  // Saves wait out a brief handle on the file (antivirus, indexer, sync client), and a file reached through
  // a hard or symbolic link is rewritten in place, so every name keeps seeing the saved settings.
  void testSaveRetriesAndLinks() {
    std::cout << "Testing: Saves retry briefly held files and keep links..." << std::endl;
    const std::string path = "test_link_settings.conf";
    const std::string hardLink = "test_link_settings_hard.conf";
    const std::string symbolicLink = "test_link_settings_symbolic.conf";
    for (const auto& file : { path, hardLink }) {
      cleanupTestFile(file);
    }
    DeleteFileA(symbolicLink.c_str());
    Config first;
    first.setOption("rtx.test.value", 1);
    first.setOption("rtx.test.other", std::string("a longer value than the next save writes"));
    TEST_ASSERT(Config::serializeCustomConfig(first, path), "Fixture save failed");

    const HANDLE transient = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    TEST_ASSERT(transient != INVALID_HANDLE_VALUE, "Could not hold the file");
    std::thread release([transient] { Sleep(100); CloseHandle(transient); });
    Config second;
    second.setOption("rtx.test.value", 2);
    const bool savedAfterWait = Config::serializeCustomConfig(second, path);
    release.join();
    TEST_ASSERT(savedAfterWait && readOptionFromFile(path, "rtx.test.value") == "2", "A briefly held file was not saved");

    TEST_ASSERT(Config::serializeCustomConfig(first, path), "Fixture save failed");
    TEST_ASSERT(CreateHardLinkA(hardLink.c_str(), path.c_str(), nullptr), "Could not create a hard link");
    TEST_ASSERT(Config::serializeCustomConfig(second, hardLink), "Save through a hard link failed");
    TEST_ASSERT(readOptionFromFile(path, "rtx.test.value") == "2" && readOptionFromFile(path, "rtx.test.other").empty(),
                "The other name of a hard link went stale or kept old text");
    const HANDLE linked = CreateFileA(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
    BY_HANDLE_FILE_INFORMATION information {};
    const bool stillLinked = linked != INVALID_HANDLE_VALUE && GetFileInformationByHandle(linked, &information) &&
                             information.nNumberOfLinks == 2;
    if (linked != INVALID_HANDLE_VALUE) {
      CloseHandle(linked);
    }
    TEST_ASSERT(stillLinked, "The hard link was broken");

    if (CreateSymbolicLinkA(symbolicLink.c_str(), path.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
      Config third;
      third.setOption("rtx.test.value", 3);
      TEST_ASSERT(Config::serializeCustomConfig(third, symbolicLink), "Save through a symbolic link failed");
      const DWORD attributes = GetFileAttributesA(symbolicLink.c_str());
      TEST_ASSERT(attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                  readOptionFromFile(path, "rtx.test.value") == "3", "The symbolic link was replaced by a plain file");
      DeleteFileA(symbolicLink.c_str());
    } else {
      std::cout << "  (symbolic link case skipped: Windows error " << GetLastError() << ")" << std::endl;
    }

    for (const auto& file : { path, hardLink }) {
      cleanupTestFile(file);
    }
    for (const auto& entry : std::filesystem::directory_iterator(".")) {
      TEST_ASSERT(entry.path().filename().string().find("test_link_settings") != 0, "A staged file leaked");
    }
    std::cout << "  PASSED" << std::endl;
  }

  // Test Runner
  // ============================================================================
  
  void runAllTests() {
    std::cout << "\n=== Running Option Layer Export Tests ===" << std::endl;
    
    try {
      testExportAddedOptionsNewFile();
      testExportModifiedOptions();
      testExportHashSetAddNew();
      testExportHashSetAddThenRemove();
      testExportHashSetConflictingOpinions();
      testExportHashSetMergeWithExistingFile();
      testExportHashSetConflictInMerge();
      testExportNonHashSetMergeOverwrite();
      testExportNoUnsavedChanges();
      testSaveFailureAndReload();
      testWelcomePolicy();
      testReloadWithoutFile();
      testUnreadableLayerFile();
      testUnreadablePreferences();
      testSaveRetriesAndLinks();
      
      std::cout << "\n=== All Option Layer Export Tests PASSED ===" << std::endl;
    } catch (const DxvkError& e) {
      std::cerr << "\n=== TEST SUITE FAILED ===" << std::endl;
      std::cerr << e.message() << std::endl;
      throw;
    }
  }

} // namespace option_layer_export_test

} // namespace dxvk

int main(int argc, char** argv) {
  try {
    dxvk::option_layer_export_test::runAllTests();
    return 0;
  } catch (const dxvk::DxvkError& e) {
    std::cerr << "Test failed with error: " << e.message() << std::endl;
    return -1;
  } catch (const std::exception& e) {
    std::cerr << "Test failed with exception: " << e.what() << std::endl;
    return -1;
  }
}
