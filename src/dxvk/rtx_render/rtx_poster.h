// SPDX-License-Identifier: MIT
/*
* Copyright (c) 2026, the GMod native loader project. MIT licence, as the runtime this file belongs to.
*/
// The poster (ADR 0226 of the GMod native loader project): GMod's `poster` command under RTX. The game's own poster
// renders tiles through sheared projections, which Remix's camera manager rejects, and reads back the raster image.
// Here the runtime renders the poster itself: the game keeps drawing its ordinary view, and while a poster is made
// the main, view model and sky cameras' projections are narrowed to one tile's window of that view (a tile has the
// window's size, so no upscaler, denoiser or render target changes size). Each tile is traced for a number of
// frames with its history reset at its first, its last frame is read back, and the tiles are blended over their
// overlaps into one picture, written as a PNG on a thread of its own. Meanwhile the runtime's clock stands still,
// exposure keeps its value and the lens effects and motion blur are left out, so neighbouring tiles match.
#pragma once
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "rtx_common_object.h"
#include "rtx_poster_api.h"
#include "rtx_poster_exports.h"
#include "rtx_poster_math.h"
#include "../dxvk_buffer.h"
#include "../dxvk_image.h"
#include "../../util/util_matrix.h"
#include "../../util/util_vector.h"

namespace dxvk {
  class RtxContext;

  class RtxPoster : public CommonDeviceObject {
  public:
    explicit RtxPoster(DxvkDevice* device);
    ~RtxPoster();
    void onDestroy() override;

    // Any thread: d3d9.dll's rtxposter_* exports.
    int start(const rtxposter_Request* request);
    void cancel();
    int status(rtxposter_Status* out);

    // The render thread.
    // True while this frame's views belong to a tile: the camera manager narrows the main, view model and sky
    // cameras' projections to the tile's window. Their field of view and the culling frustum stay the game's.
    bool active() const { return m_narrowing; }
    void narrow(Matrix4& viewToProjection) const { poster::narrowProjection(viewToProjection, m_window); }
    // The tile's window, for the passes that build their own screen-aligned directions (the physical sky's
    // clouds and aerial perspective).
    bool window(poster::Window& out) const {
      if (!m_narrowing) { return false; }
      out = m_window;
      return true;
    }
    // How many poster pixels a window pixel spans, so textures and the sky are sampled for the poster's size.
    float pixelScale() const { return m_narrowing ? m_pixelScale : 1.0f; }
    // While a poster renders, exposure adaptation, motion blur and the lens effects hold: every tile is lit and
    // finished like its neighbours, and a vignette belongs to a whole picture, not to each of its tiles.
    bool holdsEffects() const { return m_narrowing; }
    // A ray traced frame begins (before its frame setup): starts a requested poster, checks that the view and the
    // window stay as they were. True when this frame begins a tile, whose history must start afresh.
    bool beginFrame(RtxContext& ctx, VkExtent3D outputExtent);
    // The traced frame's picture before its UI (what is blitted to the game's target): a tile's last frame is kept.
    void endFrame(RtxContext& ctx, const Rc<DxvkImage>& picture);

  private:
    struct Job;
    struct Request { uint32_t multiplier = 0, framesPerTile = RTXPOSTER_DEFAULT_FRAMES, flags = 0; std::wstring path; };

    void startJob(RtxContext& ctx, VkExtent3D extent);
    void capture(RtxContext& ctx, const Rc<DxvkImage>& picture, uint32_t tile);
    void fail(int error, const std::string& why);
    void stopNarrowing();
    bool jobFailed();
    static void onReadback(const std::shared_ptr<Job>& job, uint32_t tile, const Rc<DxvkBuffer>& buffer);
    static void writePoster(std::shared_ptr<Job> job);

    std::mutex m_mutex;                     // the request, the status fields and m_job's pointer
    bool m_requested = false;
    Request m_request;
    std::atomic<bool> m_cancel { false };
    uint32_t m_generation = 0;
    int32_t m_lastError = RTXPOSTER_OK;     // a poster that failed before it had a job (its size, its memory)
    std::string m_lastErrorText;
    std::wstring m_path;
    // The poster rendering or being written, or the last one. Only the render thread replaces it (under m_mutex);
    // its readbacks and its writer hold their own references.
    std::shared_ptr<Job> m_job;

    // The render thread only.
    bool m_narrowing = false;
    poster::Window m_window;
    float m_pixelScale = 1.0f;
    uint32_t m_tile = 0, m_frame = 0, m_framesPerTile = RTXPOSTER_DEFAULT_FRAMES;
    std::atomic<uint32_t> m_statusTile { 0 }, m_statusFrame { 0 };
    Vector3 m_startPosition, m_startDirection;
    Rc<DxvkImage> m_captureImage;
  };
}
