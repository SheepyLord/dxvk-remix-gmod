// SPDX-License-Identifier: MIT
#pragma once

#include <cstring>
#include <vector>

#include "rtx_repeated_mesh_blas.h"

namespace dxvk {

  struct MergedBlasBucketKey {
    uint32_t instanceShaderBindingTableRecordOffset = 0;
    uint32_t customIndexFlags = 0;
    VkGeometryInstanceFlagsKHR instanceFlags = 0;
    uint8_t instanceMask = 0;
    bool usesUnorderedApproximations = false;
    bool isSubsurface = false;
    bool changing = false;

    bool operator==(const MergedBlasBucketKey& other) const {
      return instanceShaderBindingTableRecordOffset == other.instanceShaderBindingTableRecordOffset &&
        customIndexFlags == other.customIndexFlags && instanceFlags == other.instanceFlags &&
        instanceMask == other.instanceMask && usesUnorderedApproximations == other.usesUnorderedApproximations &&
        isSubsurface == other.isSubsurface && changing == other.changing;
    }
  };

  struct MergedBlasGeometry {
    RepeatedMeshBuildRecord mesh;
    VkTransformMatrixKHR transform {};
    uint64_t instance = 0;
    const void* positionBuffer = nullptr;
    const void* indexBuffer = nullptr;
    VkPrimitiveTopology generatedTopology = VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
    uint32_t billboard = 0;
    uint32_t indexOffset = 0;

    bool matches(const MergedBlasGeometry& current) const {
      return instance == current.instance && positionBuffer == current.positionBuffer &&
        indexBuffer == current.indexBuffer && generatedTopology == current.generatedTopology &&
        billboard == current.billboard && indexOffset == current.indexOffset &&
        std::memcmp(&transform, &current.transform, sizeof(transform)) == 0 &&
        mesh.matches(current.mesh.owner, current.mesh.inputs, generatedTopology != VK_PRIMITIVE_TOPOLOGY_MAX_ENUM);
    }
  };

  inline bool matchesMergedBlas(const std::vector<MergedBlasGeometry>& built, const std::vector<MergedBlasGeometry>& current) {
    if (built.empty() || built.size() != current.size()) {
      return false;
    }
    for (size_t i = 0; i < built.size(); ++i) {
      if (!built[i].matches(current[i])) {
        return false;
      }
    }
    return true;
  }

}
