// SPDX-License-Identifier: MIT
/*
* Copyright (c) 2026, the GMod native loader project. MIT licence, as the runtime this file belongs to.
*/
// The poster's PNG writer (ADR 0226 of the GMod native loader project): Windows' own PNG encoder (WIC), fed rows of
// 8-bit BGR a block at a time, so a poster of hundreds of megapixels is compressed as it goes.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace dxvk::poster {
  // Writes `pixels` (8-bit BGR, rows top-down, `stride` bytes apart) as a PNG at `path`. False with `why` set when
  // it could not; the file may then be incomplete, and the caller removes it.
  bool writePng(const std::wstring& path, uint32_t width, uint32_t height, const uint8_t* pixels, size_t stride,
                std::string& why);
}
