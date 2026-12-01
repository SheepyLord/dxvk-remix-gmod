/* SPDX-License-Identifier: MIT */
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <thread>

#include "../../../src/d3d9/d3d9_rtx.h"
#include "../../../src/dxvk/rtx_render/rtx_option_manager.h"

namespace dxvk {
  Logger Logger::s_instance("test_d3d9_draw_submission.log", LogLevel::None);
}

namespace {
  using namespace dxvk;
  using dxvk::RtxOptionManager;

  void check(bool condition, const char* expression, int line) {
    if (!condition) {
      std::fprintf(stderr, "Line %d failed: %s\n", line, expression);
      std::exit(1);
    }
  }
#define CHECK(expression) check((expression), #expression, __LINE__)

  void checkClassification() {
    RtxOptionLayer::initializeSystemLayers();
    RtxOptionImpl::setInitialized(true);
    CHECK(D3D9Rtx::memoizeDrawTextureCategories() && D3D9Rtx::moveDrawCallState() && D3D9Rtx::streamlineGeometryJobSubmission());
    CHECK(!D3D9Rtx::logDrawPreparation());
    TextureCategorySets sets;
    DrawCallState draw;
    const auto classify = [&](uint64_t hash, bool camera, TextureCategoryPath expected) {
      sets.refresh();
      draw.isUsingRaytracedRenderTarget = camera;
      draw.modifyCategoryFlags() = 0;
      CHECK(draw.setupCategoriesForTexture(sets, hash, true) == expected);
      const auto cached = draw.getCategoryFlags();
      draw.modifyCategoryFlags() = 0;
      CHECK(draw.setupCategoriesForTexture(sets, hash, false) == TextureCategoryPath::Direct);
      CHECK(draw.getCategoryFlags() == cached);
      return cached;
    };
    const auto miss = TextureCategoryPath::Miss;
    const auto hit = TextureCategoryPath::Hit;
    CHECK(!classify(1, false, miss).test(InstanceCategories::IgnoreOpacityMicromap));
    classify(1, false, hit);
    CHECK(classify(1, true, miss).test(InstanceCategories::IgnoreOpacityMicromap));
    classify(1, true, hit);

    Config setting;
    auto& sky = RtxOptions::skyBoxTexturesObject();
    const auto* layer = RtxOptionLayer::getUserLayer();
    setting.setOption(sky.getFullName(), std::string("0x1"));
    CHECK(sky.readOption(setting, layer));
    CHECK(!classify(1, false, hit).test(InstanceCategories::Sky));
    RtxOptionManager::applyPendingValues(nullptr, false);
    CHECK(classify(1, false, miss).test(InstanceCategories::Sky));
    classify(1, false, hit);

    RtxGmodEffects::particleTexturesForSessionObject().addHash(2);
    RtxOptionManager::applyPendingValues(nullptr, false);
    CHECK(classify(2, false, miss).test(InstanceCategories::Particle));
    RtxModelLayers::eyeWhiteAliasesObject().setImmediately("0x0000000000000001=0x0000000000000002");
    const auto proxy = classify(1, false, hit);
    CHECK(proxy.test(InstanceCategories::Particle) && !proxy.test(InstanceCategories::Sky));
    RtxGmodEffects::particleTexturesForSessionObject().removeHash(2);
    RtxOptionManager::applyPendingValues(nullptr, false);
    CHECK(!classify(1, false, miss).test(InstanceCategories::Particle));
    RtxModelLayers::eyeWhiteAliasesObject().setImmediately("");
    CHECK(classify(1, false, miss).test(InstanceCategories::Sky));

    D3D9Rtx::memoizeDrawTextureCategories.setImmediately(false);
    sky.removeHash(1, layer);
    RtxOptionManager::applyPendingValues(nullptr, false);
    sets.refresh();
    draw.modifyCategoryFlags() = 0;
    CHECK(draw.setupCategoriesForTexture(sets, 1, D3D9Rtx::memoizeDrawTextureCategories()) == TextureCategoryPath::Direct);
    D3D9Rtx::memoizeDrawTextureCategories.setImmediately(true);
    CHECK(!classify(1, false, miss).test(InstanceCategories::Sky));
    {
      RTX_OPTION_INVALIDATION_SCOPE(RtxOptionFlags::InvalidatesDrawcallTranslation);
      classify(1, false, TextureCategoryPath::Direct);
    }
    draw.modifyCategoryFlags().set(InstanceCategories::AlphaBlendToCutout);
    CHECK(draw.setupCategoriesForTexture(sets, 1, true) == TextureCategoryPath::Direct);
    CHECK(draw.getCategoryFlags().test(InstanceCategories::AlphaBlendToCutout));
    CHECK(!classify(1, false, hit).test(InstanceCategories::AlphaBlendToCutout));

    Config config;
    config.setOption(RtxOptions::beamTexturesObject().getFullName(), std::string("0x7"));
    const RtxOptionLayerKey key { 10000, "draw-category-test" };
    const auto* pLayer = RtxOptionManager::acquireLayer("", key, 1.0f, 0.1f, false, &config);
    CHECK(pLayer);
    RtxOptionManager::applyPendingValues(nullptr, false);
    CHECK(classify(7, false, miss).test(InstanceCategories::Beam));
    RtxOptionManager::releaseLayer(pLayer);
    RtxOptionManager::applyPendingValues(nullptr, false);
    CHECK(!classify(7, false, miss).test(InstanceCategories::Beam));

    std::mt19937_64 random(0xce17);
    std::array<uint64_t, 80> hashes;
    for (auto& hash : hashes) {
      hash = random();
    }
    for (uint32_t round = 0; round < 8; ++round) {
      for (auto* pOption : { &RtxOptions::skyBoxTexturesObject(), &RtxOptions::ignoreTexturesObject(),
             &RtxOptions::decalTexturesObject(), &RtxOptions::ignoreAlphaOnTexturesObject(),
             &RtxModelLayers::importedModelSmoothNormalTexturesObject(), &RtxGmodEffects::particleTexturesForSessionObject() }) {
        for (auto hash : hashes) {
          if (random() & 1) {
            pOption->addHash(hash);
          } else {
            pOption->removeHash(hash);
          }
        }
      }
      RtxOptionManager::applyPendingValues(nullptr, false);
      sets.refresh();
      for (uint32_t i = 0; i < 1024; ++i) {
        const auto hash = hashes[random() % hashes.size()];
        draw.isUsingRaytracedRenderTarget = (random() & 1) != 0;
        draw.modifyCategoryFlags() = 0;
        draw.setupCategoriesForTexture(sets, hash, false);
        const auto expected = draw.getCategoryFlags();
        draw.modifyCategoryFlags() = 0;
        draw.setupCategoriesForTexture(sets, hash, true);
        CHECK(draw.getCategoryFlags() == expected);
      }
    }
  }

  void checkPackets() {
    AtomicQueue<D3D9DrawPacket, 3> queue;
    D3D9DrawPacket active;
    D3D9DrawPacket received;
    active.modifyTransformData().enableClipPlane = true;
    active.modifyTransformData().clipPlane = Vector4(1, 2, 3, 4);
    for (uint32_t draw = 0; draw < 48; draw += 3) {
      std::array<std::shared_ptr<const GeometryHashDebugData>, 3> owners;
      for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t id = draw + i;
        active.transferResources = (id & 1) == 0;
        active.drawCallID = id;
        active.modifyGeometryData().vertexCount = id + 5;
        owners[i] = std::make_shared<GeometryHashDebugData>();
        active.modifyGeometryData().hashes.debugData = owners[i];
        active.modifyMaterialData().setHashOverride(id + 103);
        active.modifyCategoryFlags() = id;
        if (i == 2) {
          CHECK(!queue.push(std::move(active)));
          CHECK(active.getGeometryData().hashes.debugData == owners[i]);
          CHECK(queue.pop(received));
          CHECK(received.drawCallID == draw && received.getGeometryData().hashes.debugData == owners[0]);
        }
        CHECK(queue.push(std::move(active)));
        CHECK(bool(active.getGeometryData().hashes.debugData) == !active.transferResources);
        CHECK(active.getTransformData().enableClipPlane && active.getTransformData().clipPlane.w == 4);
      }
      for (uint32_t i = 1; i < 3; ++i) {
        const uint32_t id = draw + i;
        CHECK(queue.pop(received));
        CHECK(received.transferResources == ((id & 1) == 0));
        CHECK(received.drawCallID == id && received.getCategoryFlags().raw() == id);
        CHECK(received.getMaterialData().getHash() == id + 103 && received.getGeometryData().vertexCount == id + 5);
        CHECK(received.getGeometryData().hashes.debugData == owners[i]);
        CHECK(received.getTransformData().enableClipPlane && received.getTransformData().clipPlane.w == 4);
      }
      CHECK(!queue.pop(received));
    }
  }

  void checkWorkerPublication() {
    WorkerThreadPool<8> workers(1, "draw-test");
    std::atomic<bool> running { false };
    std::atomic<bool> resume { false };
    auto first = workers.Schedule<0xFFFF, true>([&] {
      running.store(true);
      while (!resume.load()) {
        std::this_thread::yield();
      }
      return 42u;
    });
    while (!running.load()) {
      std::this_thread::yield();
    }
    std::array<Future<uint32_t>, 7> pending;
    const auto enqueue = [&](uint32_t id) {
      auto job = [id] { return id * 17; };
      return (id & 1) ? workers.Schedule(std::move(job)) : workers.Schedule<0xFFFF, true>(std::move(job));
    };
    for (uint32_t i = 0; i < pending.size(); ++i) {
      pending[i] = enqueue(i);
      CHECK(pending[i].valid());
    }
    CHECK(!enqueue(7).valid() && !enqueue(8).valid());
    resume.store(true);
    CHECK(first.get() == 42);
    for (uint32_t i = 0; i < pending.size(); ++i) {
      CHECK(pending[i].get() == i * 17);
    }
    WorkerThreadPool<32> stealing(3, "draw-steal-test");
    std::array<Future<uint32_t>, 24> batch;
    for (uint32_t round = 0; round < 128; ++round) {
      for (uint32_t i = 0; i < batch.size(); ++i) {
        auto job = [round, i] { return (round << 16) | i; };
        batch[i] = (i & 1) ? stealing.Schedule(std::move(job)) : stealing.Schedule<0xFFFF, true>(std::move(job));
      }
      for (uint32_t i = 0; i < batch.size(); ++i) {
        CHECK(batch[i].valid() && batch[i].get() == ((round << 16) | i));
      }
    }
  }
}

int main() {
  checkClassification();
  checkPackets();
  checkWorkerPublication();
  return 0;
}
