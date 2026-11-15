// SPDX-License-Identifier: MIT
/*
* Copyright (c) 2026, the GMod native loader project. MIT licence, as the runtime this file belongs to.
*/
// The poster's PNG writer (ADR 0226 of the GMod native loader project): Windows Imaging Component's PNG encoder.
// COM and WIC are reached through ole32.dll at run time, so d3d9.dll links nothing new; the GUIDs are spelled out
// here for the same reason.
#include "rtx_poster_png.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <algorithm>
#include <cstdio>

namespace dxvk::poster {
  namespace {
    // CLSID_WICImagingFactory1, GUID_ContainerFormatPng and GUID_WICPixelFormat24bppBGR (wincodec.h).
    const GUID kImagingFactory = { 0xcacaf262, 0x9370, 0x4615, { 0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a } };
    const GUID kPngContainer = { 0x1b7cfaf4, 0x713f, 0x473c, { 0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf } };
    const GUID kBgr24 = { 0x6fddc324, 0x4e03, 0x4bfe, { 0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0c } };

    template<typename T> struct Released {
      T* p = nullptr;
      ~Released() { if (p) { p->Release(); } }
      T** operator&() { return &p; }
      T* operator->() const { return p; }
    };

    std::string failed(const char* what, HRESULT result) {
      char text[96];
      std::snprintf(text, sizeof(text), "%s failed (0x%08lX)", what, static_cast<unsigned long>(result));
      return text;
    }
  }

  bool writePng(const std::wstring& path, uint32_t width, uint32_t height, const uint8_t* pixels, size_t stride,
                std::string& why) {
    using CoInitializeExFn = HRESULT(WINAPI*)(LPVOID, DWORD);
    using CoUninitializeFn = void(WINAPI*)();
    using CoCreateInstanceFn = HRESULT(WINAPI*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    if (!ole) { why = "ole32.dll could not be loaded"; return false; }
    const auto coInitialize = reinterpret_cast<CoInitializeExFn>(GetProcAddress(ole, "CoInitializeEx"));
    const auto coUninitialize = reinterpret_cast<CoUninitializeFn>(GetProcAddress(ole, "CoUninitialize"));
    const auto coCreate = reinterpret_cast<CoCreateInstanceFn>(GetProcAddress(ole, "CoCreateInstance"));
    if (!coInitialize || !coUninitialize || !coCreate) { FreeLibrary(ole); why = "COM is not available"; return false; }
    // This thread is the poster's own; another apartment already set on it (RPC_E_CHANGED_MODE) still serves WIC.
    const HRESULT apartment = coInitialize(nullptr, COINIT_MULTITHREADED);
    bool written = false;
    {
      Released<IWICImagingFactory> factory;
      Released<IWICStream> stream;
      Released<IWICBitmapEncoder> encoder;
      Released<IWICBitmapFrameEncode> frame;
      Released<IPropertyBag2> options;
      HRESULT result = coCreate(kImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory),
                                reinterpret_cast<void**>(&factory));
      if (FAILED(result)) { why = failed("creating the imaging factory", result); }
      else if (FAILED(result = factory->CreateStream(&stream))) { why = failed("creating a stream", result); }
      else if (FAILED(result = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
        why = failed("opening the file", result);
      }
      else if (FAILED(result = factory->CreateEncoder(kPngContainer, nullptr, &encoder))) { why = failed("creating the PNG encoder", result); }
      else if (FAILED(result = encoder->Initialize(stream.p, WICBitmapEncoderNoCache))) { why = failed("starting the PNG", result); }
      else if (FAILED(result = encoder->CreateNewFrame(&frame, &options))) { why = failed("adding the picture", result); }
      else if (FAILED(result = frame->Initialize(options.p))) { why = failed("setting up the picture", result); }
      else if (FAILED(result = frame->SetSize(width, height))) { why = failed("setting the size", result); }
      else {
        WICPixelFormatGUID format = kBgr24;
        result = frame->SetPixelFormat(&format);
        if (FAILED(result) || format != kBgr24) {
          why = FAILED(result) ? failed("setting the pixel format", result) : "the PNG encoder does not take 24-bit BGR";
        } else {
          // At most 64 MiB a call, whole rows.
          const uint32_t block = uint32_t(std::max<size_t>(1, (size_t(64) << 20) / std::max<size_t>(stride, 1)));
          bool rows = true;
          for (uint32_t y = 0; y < height && rows; y += block) {
            const uint32_t count = std::min(block, height - y);
            result = frame->WritePixels(count, UINT(stride), UINT(stride * count),
                                        const_cast<BYTE*>(pixels + size_t(y) * stride));
            if (FAILED(result)) { why = failed("writing rows", result); rows = false; }
          }
          if (rows) {
            if (FAILED(result = frame->Commit())) { why = failed("finishing the picture", result); }
            else if (FAILED(result = encoder->Commit())) { why = failed("finishing the PNG", result); }
            else if (FAILED(result = stream->Commit(STGC_DEFAULT))) { why = failed("writing the file", result); }
            else { written = true; }
          }
        }
      }
    }
    if (SUCCEEDED(apartment)) { coUninitialize(); }
    FreeLibrary(ole);
    return written;
  }
}
