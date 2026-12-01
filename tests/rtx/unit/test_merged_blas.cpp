// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "../../../src/dxvk/rtx_render/rtx_merged_blas.h"

using namespace dxvk;

static void check(bool passed, const char* name) {
  if (!passed) {
    std::fprintf(stderr, "Failed merged BLAS case: %s\n", name);
    std::exit(1);
  }
}

int main() {
  int owner, replacement, positions, indices, micromap, descriptor;
  MergedBlasGeometry geometry {};
  geometry.instance = 1;
  geometry.mesh.owner = &owner;
  geometry.positionBuffer = &positions;
  geometry.indexBuffer = &indices;
  auto& inputs = geometry.mesh.inputs;
  inputs.positions = 1;
  inputs.indices = 2;
  inputs.triangles.indexType = VK_INDEX_TYPE_UINT32;
  inputs.range.primitiveCount = 573;
  inputs.micromapSource = 3;
  inputs.micromapObject = &micromap;
  inputs.triangles.pNext = &descriptor;
  check(geometry.matches(geometry), "rigid geometry with its pinned micromap");

  auto changed = [&](const char* name, auto mutate) {
    auto other = geometry;
    mutate(other);
    check(!geometry.matches(other), name);
  };
  changed("recycled instance address", [](auto& g) { ++g.instance; });
  changed("replacement mesh", [&](auto& g) { g.mesh.owner = &replacement; });
  changed("unsupported geometry chain", [](auto& g) { g.mesh.owner = nullptr; });
  changed("renamed position buffer", [&](auto& g) { g.positionBuffer = &replacement; });
  changed("renamed index buffer", [&](auto& g) { g.indexBuffer = &replacement; });
  changed("billboard slice", [](auto& g) { ++g.billboard; });
  changed("surface index offset", [](auto& g) { ++g.indexOffset; });
  for (size_t row = 0; row < 3; ++row) {
    for (size_t column = 0; column < 4; ++column) {
      changed("world or corrected view-model transform", [&](auto& g) { g.transform.matrix[row][column] = 0.000001f; });
    }
  }
  changed("vertex revision", [](auto& g) { ++g.mesh.inputs.vertexRevision; });
  changed("position content", [](auto& g) { ++g.mesh.inputs.positions; });
  changed("index content", [](auto& g) { ++g.mesh.inputs.indices; });
  changed("skinning", [](auto& g) { ++g.mesh.inputs.bones; });
  changed("vertex shader", [](auto& g) { ++g.mesh.inputs.vertexShader; });
  changed("build policy", [](auto& g) { ++g.mesh.inputs.buildFlags; });
  changed("geometry opacity", [](auto& g) { ++g.mesh.inputs.geometryFlags; });
  changed("micromap source", [](auto& g) { ++g.mesh.inputs.micromapSource; });
  changed("new micromap for the same source", [&](auto& g) { g.mesh.inputs.micromapObject = &replacement; });
  changed("detached micromap descriptor", [](auto& g) { g.mesh.inputs.triangles.pNext = nullptr; });
  changed("vertex format", [](auto& g) { g.mesh.inputs.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT; });
  changed("position slice", [](auto& g) { ++g.mesh.inputs.triangles.vertexData.deviceAddress; });
  changed("vertex stride", [](auto& g) { ++g.mesh.inputs.triangles.vertexStride; });
  changed("last vertex", [](auto& g) { ++g.mesh.inputs.triangles.maxVertex; });
  changed("index type", [](auto& g) { g.mesh.inputs.triangles.indexType = VK_INDEX_TYPE_UINT16; });
  changed("index slice", [](auto& g) { ++g.mesh.inputs.triangles.indexData.deviceAddress; });
  changed("primitive count", [](auto& g) { ++g.mesh.inputs.range.primitiveCount; });
  changed("primitive offset", [](auto& g) { ++g.mesh.inputs.range.primitiveOffset; });
  changed("first vertex", [](auto& g) { ++g.mesh.inputs.range.firstVertex; });
  changed("transform offset", [](auto& g) { ++g.mesh.inputs.range.transformOffset; });
  auto unbound = geometry;
  unbound.mesh.inputs.micromapSource = 0;
  unbound.mesh.inputs.micromapObject = nullptr;
  unbound.mesh.inputs.triangles.pNext = nullptr;
  check(!unbound.matches(geometry) && !geometry.matches(unbound), "late binding and eviction");

  std::vector<MergedBlasGeometry> built { geometry, geometry };
  built.back().instance++;
  auto next = built;
  check(matchesMergedBlas(built, next), "same ordered surfaces on a second submission");
  std::swap(next.front(), next.back());
  check(!matchesMergedBlas(built, next), "geometry index to surface mapping");
  next.pop_back();
  check(!matchesMergedBlas(built, next) && !matchesMergedBlas(next, built), "removal and spawn");
  check(!matchesMergedBlas({}, {}), "empty bucket");

  inputs.indices = 0;
  check(!geometry.matches(geometry), "unknown source indices");
  geometry.generatedTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  check(geometry.matches(geometry), "known triangle list generated from a non-indexed strip");
  changed("different generated topology", [](auto& g) { g.generatedTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN; });
  geometry.generatedTopology = VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
  inputs.triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
  check(geometry.matches(geometry), "non-indexed build input");
  inputs.positions = 0;
  check(!geometry.matches(geometry), "unknown position content");

  const MergedBlasBucketKey key {};
  auto reclassified = [&](const char* name, auto mutate) {
    auto other = key;
    mutate(other);
    check(!(key == other), name);
  };
  check(key == MergedBlasBucketKey {}, "identical routing");
  reclassified("ray mask", [](auto& k) { ++k.instanceMask; });
  reclassified("view-model or material custom index", [](auto& k) { ++k.customIndexFlags; });
  reclassified("instance flags", [](auto& k) { ++k.instanceFlags; });
  reclassified("shader binding table", [](auto& k) { ++k.instanceShaderBindingTableRecordOffset; });
  reclassified("unordered geometry", [](auto& k) { k.usesUnorderedApproximations = true; });
  reclassified("subsurface geometry", [](auto& k) { k.isSubsurface = true; });
  reclassified("changing world geometry", [](auto& k) { k.changing = true; });
  return 0;
}
