/*
* Copyright (c) 2026 native-loader contributors. All rights reserved.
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

// NV-DXVK (ADR 0340): the textures a mod keeps in .usdz archives beside its layers. A .usdz is a zip
// archive whose members are stored, not compressed (the USDZ specification), so a stored DDS member can
// be read where it lies, as a loose file is: the partial DDS loader parses it at its offset and maps
// only its bytes. A Workshop content package lists every file it deploys, and released native loaders
// read at most 1 MiB of that list (about 8,000 files); a large map's thousands of textures fit in a
// few archives instead, and every loader already deploys .usdz files into a Remix mod folder.
//
// Only a plain archive is read: one disk, no ZIP64 (USD's own zip reader has none either), at most
// 64 MiB of directory. A member that is compressed, encrypted, a folder, a second copy of a name, or
// whose bytes would run past the directory is left out and counted. This file depends on the
// standard library alone, so the repository's gate compiles its test without the rest of the runtime.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace dxvk {

  class UsdzArchive {
  public:
    struct Member {
      // Where the member's local header starts, and its bytes (stored: as many as it holds).
      uint64_t headerOffset = 0;
      uint64_t size = 0;
    };

    // The name a member is found by: lower case (ASCII), '/' between folders, without a leading "./"
    // or '/', and without "./" segments inside.
    static std::string key(const std::string& path) {
      std::string out;
      out.reserve(path.size());
      for (const char c : path) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (c == '\\') {
          out.push_back('/');
        } else if (u >= 'A' && u <= 'Z') {
          out.push_back(static_cast<char>(u - 'A' + 'a'));
        } else {
          out.push_back(c);
        }
      }
      for (size_t at = out.find("/./"); at != std::string::npos; at = out.find("/./", at)) {
        out.erase(at, 2);
      }
      size_t start = 0;
      while (start < out.size()) {
        if (out.compare(start, 2, "./") == 0) {
          start += 2;
        } else if (out[start] == '/') {
          start += 1;
        } else {
          break;
        }
      }
      return out.substr(start);
    }

    // Reads the archive's central directory. False, with the reason in error() and no member kept, for
    // a file that is not a plain zip archive.
    bool open(const std::string& filename) {
      m_filename = filename;
      m_members.clear();
      m_skipped = 0;
      m_error.clear();
      std::FILE* file = nullptr;
      if (fopen_s(&file, filename.c_str(), "rb") != 0 || file == nullptr) {
        return fail("it cannot be opened");
      }
      const bool read = readDirectory(file);
      std::fclose(file);
      return read;
    }

    // The stored member with this path, relative to the folder the archive lies in; nullptr when the
    // archive has none.
    const Member* find(const std::string& relativePath) const {
      const auto it = m_members.find(key(relativePath));
      return it == m_members.end() ? nullptr : &it->second;
    }

    // Where a member's bytes start: after its local header, its name and its local extra field (which
    // a usdz writer pads so the data starts on 64 bytes). False for a local header that is not a stored
    // member's, or bytes that would run past the directory.
    bool dataOffset(const Member& member, uint64_t& offset) const {
      std::FILE* file = nullptr;
      if (fopen_s(&file, m_filename.c_str(), "rb") != 0 || file == nullptr) {
        return false;
      }
      uint8_t header[kLocalHeader];
      const bool read = readAt(file, member.headerOffset, header, sizeof(header));
      std::fclose(file);
      if (!read || u32(header) != kLocalSignature || u16(header + 8) != 0) {
        return false;
      }
      offset = member.headerOffset + kLocalHeader + u16(header + 26) + u16(header + 28);
      return offset <= m_dataEnd && member.size <= m_dataEnd - offset;
    }

    const std::string& filename() const { return m_filename; }
    // Stored members it serves, and members it left out.
    size_t size() const { return m_members.size(); }
    size_t skipped() const { return m_skipped; }
    const std::string& error() const { return m_error; }

  private:
    static constexpr size_t kEndRecord = 22;
    static constexpr uint32_t kEndSignature = 0x06054b50u;
    static constexpr size_t kZip64Locator = 20;
    static constexpr uint32_t kZip64LocatorSignature = 0x07064b50u;
    static constexpr size_t kDirectoryEntry = 46;
    static constexpr uint32_t kDirectorySignature = 0x02014b50u;
    static constexpr size_t kLocalHeader = 30;
    static constexpr uint32_t kLocalSignature = 0x04034b50u;
    static constexpr uint64_t kMaxDirectoryBytes = uint64_t(64) << 20;

    static uint16_t u16(const uint8_t* p) {
      return static_cast<uint16_t>(p[0] | (p[1] << 8));
    }

    static uint32_t u32(const uint8_t* p) {
      return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    }

    static bool readAt(std::FILE* file, uint64_t offset, void* out, size_t bytes) {
      return _fseeki64(file, static_cast<int64_t>(offset), SEEK_SET) == 0 && std::fread(out, 1, bytes, file) == bytes;
    }

    bool fail(const char* reason) {
      m_error = reason;
      m_members.clear();
      return false;
    }

    bool readDirectory(std::FILE* file) {
      if (_fseeki64(file, 0, SEEK_END) != 0) {
        return fail("its size cannot be read");
      }
      const int64_t end = _ftelli64(file);
      if (end < static_cast<int64_t>(kEndRecord)) {
        return fail("it is too short for a zip archive");
      }
      const uint64_t fileSize = static_cast<uint64_t>(end);
      const uint64_t tailSize = std::min<uint64_t>(fileSize, kEndRecord + 0xFFFF);
      std::vector<uint8_t> tail(static_cast<size_t>(tailSize));
      if (!readAt(file, fileSize - tailSize, tail.data(), tail.size())) {
        return fail("its end cannot be read");
      }

      // The end of central directory record: the last one whose comment ends the file.
      size_t record = SIZE_MAX;
      for (size_t at = tail.size() - kEndRecord + 1; at-- > 0;) {
        if (u32(&tail[at]) == kEndSignature && at + kEndRecord + u16(&tail[at + 20]) == tail.size()) {
          record = at;
          break;
        }
      }
      if (record == SIZE_MAX) {
        return fail("it has no zip directory");
      }
      const uint8_t* end_ = &tail[record];
      const uint64_t recordOffset = fileSize - tailSize + record;
      const uint16_t entries = u16(end_ + 10);
      const uint32_t directorySize = u32(end_ + 12);
      const uint32_t directoryOffset = u32(end_ + 16);
      if (u16(end_ + 4) != 0 || u16(end_ + 6) != 0 || u16(end_ + 8) != entries) {
        return fail("it spans several disks");
      }
      if (entries == 0xFFFF || directorySize == 0xFFFFFFFFu || directoryOffset == 0xFFFFFFFFu ||
          (record >= kZip64Locator && u32(&tail[record - kZip64Locator]) == kZip64LocatorSignature)) {
        return fail("it is a ZIP64 archive");
      }
      if (uint64_t(directoryOffset) + directorySize > recordOffset) {
        return fail("its directory runs past its end");
      }
      if (directorySize > kMaxDirectoryBytes) {
        return fail("its directory is larger than 64 MiB");
      }
      std::vector<uint8_t> directory(directorySize);
      if (directorySize != 0 && !readAt(file, directoryOffset, directory.data(), directory.size())) {
        return fail("its directory cannot be read");
      }
      m_dataEnd = directoryOffset;

      size_t at = 0;
      for (uint32_t index = 0; index < entries; ++index) {
        if (directory.size() - at < kDirectoryEntry || u32(&directory[at]) != kDirectorySignature) {
          return fail("its directory is damaged");
        }
        const uint8_t* entry = &directory[at];
        const uint16_t flags = u16(entry + 8);
        const uint16_t method = u16(entry + 10);
        const uint32_t packed = u32(entry + 20);
        const uint32_t size = u32(entry + 24);
        const size_t nameLength = u16(entry + 28);
        const size_t extraLength = u16(entry + 30);
        const size_t commentLength = u16(entry + 32);
        const uint32_t headerOffset = u32(entry + 42);
        const size_t entryBytes = kDirectoryEntry + nameLength + extraLength + commentLength;
        if (directory.size() - at < entryBytes) {
          return fail("its directory is damaged");
        }
        const std::string name(reinterpret_cast<const char*>(entry + kDirectoryEntry), nameLength);
        at += entryBytes;
        if (name.empty() || name.back() == '/') {
          continue;  // a folder
        }
        const std::string memberKey = key(name);
        const bool stored = (flags & 1u) == 0 && method == 0 && packed == size;
        const bool inside = headerOffset != 0xFFFFFFFFu && size != 0xFFFFFFFFu &&
                            uint64_t(headerOffset) + kLocalHeader + nameLength + size <= m_dataEnd;
        if (!stored || !inside || memberKey.empty() || m_members.count(memberKey) != 0) {
          ++m_skipped;
          continue;
        }
        m_members.emplace(memberKey, Member { headerOffset, size });
      }
      return true;
    }

    std::string m_filename;
    std::unordered_map<std::string, Member> m_members;
    size_t m_skipped = 0;
    std::string m_error;
    // Where the directory starts: no member's bytes go past it.
    uint64_t m_dataEnd = 0;
  };

} // namespace dxvk
