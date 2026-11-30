#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include <d3d9.h>
#include <remix/remix_c.h>
#include "../../../src/util/com/com_pointer.h"

namespace {
  namespace fs = std::filesystem;
  using dxvk::Com;
  constexpr UINT kSize = 64;
  constexpr D3DCOLOR kBase = 0xff193055;
  constexpr D3DCOLOR kOverlay = 0xffca3712;

  void require(bool ok, const char* message) {
    if (!ok) {
      throw std::runtime_error(message);
    }
  }

  void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) {
      std::fprintf(stderr, "%s returned 0x%08lx\n", operation, hr);
      throw std::runtime_error(operation);
    }
  }

  struct Runtime {
    remixapi_Interface api = {};
    IDirect3D9Ex* pD3D = nullptr;
    IDirect3DDevice9Ex* pDevice = nullptr;
    HWND window = nullptr;
    bool registered = false;

    ~Runtime() {
      if (registered) {
        api.Shutdown();
      } else {
        if (pDevice) { pDevice->Release(); }
        if (pD3D) { pD3D->Release(); }
      }
      if (window) { DestroyWindow(window); }
    }

    void open(const fs::path& dll) {
      const auto module = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
      require(module != nullptr, "load test runtime");
      const auto init = reinterpret_cast<PFN_remixapi_InitializeLibrary>(GetProcAddress(module, "remixapi_InitializeLibrary"));
      require(init != nullptr, "find Remix API");
      remixapi_InitializeLibraryInfo info = {};
      info.sType = REMIXAPI_STRUCT_TYPE_INITIALIZE_LIBRARY_INFO;
      info.version = REMIXAPI_VERSION_MAKE(REMIXAPI_VERSION_MAJOR, REMIXAPI_VERSION_MINOR, REMIXAPI_VERSION_PATCH);
      require(init(&info, &api) == REMIXAPI_ERROR_CODE_SUCCESS, "initialize Remix API");
      require(api.dxvk_CreateD3D9(false, &pD3D) == REMIXAPI_ERROR_CODE_SUCCESS, "create D3D9");
      window = CreateWindowExW(0, L"STATIC", L"Clear test", WS_POPUP, 0, 0, kSize, kSize,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
      require(window != nullptr, "create hidden device window");
      D3DPRESENT_PARAMETERS pp = {};
      pp.Windowed = TRUE;
      pp.hDeviceWindow = window;
      pp.BackBufferWidth = pp.BackBufferHeight = kSize;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_A8R8G8B8;
      pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
      pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
      check(pD3D->CreateDeviceEx(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED,
        &pp, nullptr, &pDevice), "create device");
      require(api.dxvk_RegisterD3D9Device(pDevice) == REMIXAPI_ERROR_CODE_SUCCESS, "register device");
      registered = true;
    }

    uint64_t textureBytes() const {
      remixapi_VramStats stats = {};
      require(api.GetVramStats(&stats) == REMIXAPI_ERROR_CODE_SUCCESS, "read application texture bytes");
      return stats.usedAppTextureBytes;
    }
  };

  void draw(IDirect3DDevice9Ex* pDevice, DWORD color, float z) {
    struct Vertex { float x, y, z, rhw; DWORD color; float u, v; };
    constexpr float lo = -0.5f, hi = kSize - 0.5f;
    const Vertex vertices[] = {
      { lo, lo, z, 1, color, 0, 0 }, { hi, lo, z, 1, color, 1, 0 },
      { lo, hi, z, 1, color, 0, 1 }, { hi, hi, z, 1, color, 1, 1 },
    };
    check(pDevice->BeginScene(), "begin scene");
    check(pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex)), "draw quad");
    check(pDevice->EndScene(), "end scene");
  }

  template<typename Expected>
  void checkPixels(IDirect3DDevice9Ex* pDevice, IDirect3DSurface9* pOutput, IDirect3DSurface9* pReadback,
                   std::ofstream& bytes, const char* test, Expected expected) {
    check(pDevice->GetRenderTargetData(pOutput, pReadback), "read draw output");
    D3DLOCKED_RECT lock = {};
    check(pReadback->LockRect(&lock, nullptr, D3DLOCK_READONLY), "lock readback");
    for (UINT y = 0; y < kSize; ++y) {
      const auto* pRow = reinterpret_cast<const DWORD*>(static_cast<const char*>(lock.pBits) + y * lock.Pitch);
      bytes.write(reinterpret_cast<const char*>(pRow), kSize * sizeof(DWORD));
      for (UINT x = 0; x < kSize; ++x) {
        const DWORD want = expected(x, y);
        if (pRow[x] != want) {
          std::fprintf(stderr, "%s (%u,%u): got %08lx, expected %08lx\n", test, x, y, pRow[x], want);
          pReadback->UnlockRect();
          throw std::runtime_error(test);
        }
      }
    }
    check(pReadback->UnlockRect(), "unlock readback");
  }

  void testClears(Runtime& runtime, bool deferred) {
    auto* pDevice = runtime.pDevice;
    const auto baseline = runtime.textureBytes();
    Com<IDirect3DSurface9> unusedColor, unusedDepth, depth, source, output, filled, readback;
    Com<IDirect3DTexture9> texture;
    Com<IDirect3DTexture9> solidTexture;
    Com<IDirect3DSurface9> solid;
    check(pDevice->CreateRenderTarget(1920, 1080, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &unusedColor, nullptr), "create unused colour");
    check(pDevice->CreateDepthStencilSurface(1920, 1080, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &unusedDepth, nullptr), "create unused depth");
    check(pDevice->CreateTexture(kSize, kSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texture, nullptr), "create sampled target");
    check(texture->GetSurfaceLevel(0, &source), "get sampled surface");
    check(pDevice->CreateTexture(kSize, kSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &solidTexture, nullptr), "create solid target");
    check(solidTexture->GetSurfaceLevel(0, &solid), "get solid target surface");
    check(pDevice->CreateDepthStencilSurface(kSize, kSize, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &depth, nullptr), "create depth");
    check(pDevice->CreateRenderTarget(kSize, kSize, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &output, nullptr), "create draw output");
    check(pDevice->CreateRenderTarget(kSize, kSize, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &filled, nullptr), "create unbound fill target");
    check(pDevice->CreateOffscreenPlainSurface(kSize, kSize, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, nullptr), "create readback");

    check(pDevice->SetRenderTarget(0, unusedColor.ptr()), "bind unused colour");
    check(pDevice->SetDepthStencilSurface(unusedDepth.ptr()), "bind unused depth");
    check(pDevice->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, kBase, 0.5f, 3), "clear unused attachments");
    const RECT fillRect = { 7, 9, 21, 23 };
    check(pDevice->ColorFill(filled.ptr(), &fillRect, kOverlay), "partial fill on an unbound fresh target");
    check(pDevice->Present(nullptr, nullptr, nullptr, nullptr), "present with clear-only attachments bound");
    Com<IDirect3DQuery9> fence;
    check(pDevice->CreateQuery(D3DQUERYTYPE_EVENT, &fence), "create event");
    check(fence->Issue(D3DISSUE_END), "issue event");
    HRESULT status;
    while ((status = fence->GetData(nullptr, 0, D3DGETDATA_FLUSH)) == S_FALSE) {
      Sleep(1);
    }
    check(status, "finish present before checking residency");
    check(pDevice->SetRenderTarget(0, solid.ptr()), "bind solid target");
    check(pDevice->Clear(0, nullptr, D3DCLEAR_TARGET, kOverlay, 0, 0), "whole colour clear without a following rectangle");
    check(pDevice->SetRenderTarget(0, source.ptr()), "bind source");
    check(pDevice->SetDepthStencilSurface(depth.ptr()), "bind depth");
    check(pDevice->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, kBase, 0.75f, 7), "whole clear");
    check(pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, TRUE), "use sRGB clear view");
    D3DRECT rects[] = { { 2, 4, 32, 28 }, { 48, 10, 60, 24 } };
    check(pDevice->Clear(2, rects, D3DCLEAR_TARGET, 0xff008000, 0, 0), "first rectangle list");
    check(pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE), "use linear clear view");
    const RECT scissor = { 12, 8, 47, 57 };
    check(pDevice->SetScissorRect(&scissor), "set scissor");
    check(pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE), "enable scissor");
    D3DRECT overlap = { 8, 17, 55, 48 };
    check(pDevice->Clear(1, &overlap, D3DCLEAR_TARGET, kOverlay, 0, 0), "overlapping clipped clear");
    check(pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE), "disable scissor");
    D3DRECT left = { 0, 0, 32, 64 }, top = { 0, 0, 64, 32 };
    check(pDevice->Clear(1, &left, D3DCLEAR_ZBUFFER, 0, 0.25f, 0), "depth-only rectangle");
    check(pDevice->Clear(0, nullptr, D3DCLEAR_STENCIL, 0, 0, 1), "whole stencil only");
    check(pDevice->Clear(1, &top, D3DCLEAR_STENCIL, 0, 0, 3), "stencil-only rectangle");
    check(pDevice->SetDepthStencilSurface(nullptr), "unbind depth");
    check(pDevice->SetRenderTarget(0, unusedColor.ptr()), "rebind without drawing");
    check(pDevice->SetRenderTarget(0, output.ptr()), "bind draw output");
    const auto afterClears = runtime.textureBytes();
    std::printf("Application texture bytes added by creation, attachment binds and clears: %llu\n",
      static_cast<unsigned long long>(afterClears - baseline));
    require(deferred ? afterClears == baseline : afterClears > baseline, "bind and clear residency");

    check(pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE), "disable culling");
    check(pDevice->SetRenderState(D3DRS_LIGHTING, FALSE), "disable lighting");
    check(pDevice->SetRenderState(D3DRS_ZENABLE, FALSE), "disable depth test");
    check(pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1), "set vertex format");
    check(pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1), "select first colour argument");
    check(pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE), "sample source colour");
    check(pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1), "select first alpha argument");
    check(pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE), "sample source alpha");
    check(pDevice->SetTexture(0, texture.ptr()), "first use as sampler");
    require(!deferred || runtime.textureBytes() > afterClears, "sampler obtained backing");
    draw(pDevice, 0xffffffff, 0.5f);
    std::ofstream bytes("pixels.argb", std::ios::binary | std::ios::trunc);
    checkPixels(pDevice, output.ptr(), readback.ptr(), bytes, "sampled colour", [](UINT x, UINT y) {
      if (x >= 12 && x < 47 && y >= 17 && y < 48) { return kOverlay; }
      if ((x >= 2 && x < 32 && y >= 4 && y < 28) || (x >= 48 && x < 60 && y >= 10 && y < 24)) {
        return D3DCOLOR(0xff00bc00);
      }
      return kBase;
    });

    // The output is already resident, so allocating another attachment cannot incidentally flush this clear.
    check(pDevice->SetTexture(0, solidTexture.ptr()), "sample a target with only one whole clear");
    draw(pDevice, 0xffffffff, 0.5f);
    checkPixels(pDevice, output.ptr(), readback.ptr(), bytes, "whole clear at handoff", [](UINT, UINT) { return kOverlay; });

    check(pDevice->SetTexture(0, nullptr), "unbind sampler");
    check(pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE), "use vertex colour");
    check(pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE), "use vertex alpha");
    const auto beforeDepth = runtime.textureBytes();
    check(pDevice->SetDepthStencilSurface(depth.ptr()), "rebind cleared depth");
    check(pDevice->Clear(0, nullptr, D3DCLEAR_TARGET, kBase, 0, 0), "clear only colour");
    require(runtime.textureBytes() == beforeDepth, "depth rebind retained only the clears");
    check(pDevice->SetRenderState(D3DRS_ZENABLE, TRUE), "enable depth test");
    check(pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE), "preserve cleared depth");
    check(pDevice->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESS), "compare depth");
    check(pDevice->SetRenderState(D3DRS_STENCILENABLE, TRUE), "enable stencil test");
    check(pDevice->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL), "compare stencil");
    check(pDevice->SetRenderState(D3DRS_STENCILREF, 1), "test bottom stencil");
    draw(pDevice, kOverlay, 0.5f);
    require(!deferred || runtime.textureBytes() > beforeDepth, "first depth draw obtained backing");
    checkPixels(pDevice, output.ptr(), readback.ptr(), bytes, "depth and stencil", [](UINT x, UINT y) {
      return x >= 32 && y >= 32 ? kOverlay : kBase;
    });
    check(pDevice->SetRenderState(D3DRS_STENCILREF, 3), "test top stencil");
    draw(pDevice, 0xff2713ed, 0.5f);
    checkPixels(pDevice, output.ptr(), readback.ptr(), bytes, "second stencil reference", [](UINT x, UINT y) {
      if (x < 32) { return kBase; }
      return y < 32 ? D3DCOLOR(0xff2713ed) : kOverlay;
    });
    checkPixels(pDevice, filled.ptr(), readback.ptr(), bytes, "partial ColorFill on zero", [](UINT x, UINT y) {
      return x >= 7 && x < 21 && y >= 9 && y < 23 ? kOverlay : D3DCOLOR(0);
    });
    Com<IDirect3DCubeTexture9> cube;
    Com<IDirect3DSurface9> face, adjacent;
    check(pDevice->CreateCubeTexture(64, 3, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &cube, nullptr), "create cube");
    check(cube->GetCubeMapSurface(D3DCUBEMAP_FACE_NEGATIVE_Z, 2, &face), "get cube face and mip");
    check(cube->GetCubeMapSurface(D3DCUBEMAP_FACE_POSITIVE_Z, 2, &adjacent), "get adjacent face");
    cube->SetLOD(2);
    const auto beforeFill = runtime.textureBytes();
    check(pDevice->ColorFill(face.ptr(), nullptr, kOverlay), "whole cube face fill");
    require(runtime.textureBytes() == beforeFill, "cube face fill allocated backing");
    for (auto* pFace : { face.ptr(), adjacent.ptr() }) {
      D3DLOCKED_RECT lock = {};
      check(pFace->LockRect(&lock, nullptr, D3DLOCK_READONLY), "lock cube mip");
      const DWORD expected = pFace == face.ptr() ? kOverlay : 0;
      for (UINT y = 0; y < 16; ++y) {
        const auto* pRow = reinterpret_cast<const DWORD*>(static_cast<const char*>(lock.pBits) + y * lock.Pitch);
        bytes.write(reinterpret_cast<const char*>(pRow), 16 * sizeof(DWORD));
        for (UINT x = 0; x < 16; ++x) {
          require(pRow[x] == expected, "cube mip clear crossed faces or missed first lock");
        }
      }
      check(pFace->UnlockRect(), "unlock cube mip");
    }
    require(bytes.good(), "write A/B pixel readbacks");
  }
}

int main(int argc, char** argv) {
  try {
    require(argc == 4, "expected runtime DLL, fixture directory and eager/deferred mode");
    const auto dll = fs::absolute(argv[1]);
    const auto dir = fs::absolute(argv[2]);
    const std::string mode = argv[3];
    require(mode == "eager" || mode == "deferred", "unknown test mode");
    fs::create_directories(dir / "profile");
    fs::current_path(dir);
    SetEnvironmentVariableW(L"LOCALAPPDATA", (dir / "profile").c_str());
    SetEnvironmentVariableW(L"DXVK_CONFIG_FILE", (dir / "dxvk.conf").c_str());
    SetEnvironmentVariableW(L"DXVK_RTX_CONFIG_FILE", (dir / "rtx.conf").c_str());
    SetEnvironmentVariableW(L"DXVK_LOG_PATH", dir.c_str());
    SetEnvironmentVariableW(L"DXVK_STATE_CACHE_PATH", dir.c_str());
    SetEnvironmentVariableW(L"RTX_ASYNC_SHADER_PREWARMING", L"0");
    std::ofstream("dxvk.conf") << "dxvk.numCompilerThreads = 1\n";
    std::ofstream("rtx.conf") << "rtx.enableRaytracing = False\nrtx.asyncAssetLoading = False\n"
      "rtx.logGameRenderTargetUse = True\nrtx.deferGameRenderTargetMemory = " << (mode == "deferred" ? "True" : "False") << '\n';
    Runtime runtime;
    runtime.open(dll);
    testClears(runtime, mode == "deferred");
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
