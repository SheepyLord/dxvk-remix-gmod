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

// ADR 0340: the textures a mod keeps in .usdz archives. The archive's directory on crafted files: stored
// members are found by the path a mod references them by and read where they lie; compressed, encrypted,
// duplicate and out-of-bounds members are left out; ZIP64, damaged and foreign files are refused.
// Standalone (the standard library only), so the native loader repository's gate compiles it too.

#include "../../../src/dxvk/rtx_render/rtx_usdz_archive.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

  using dxvk::UsdzArchive;

  int g_checks = 0;

  void check(bool passed, const std::string& message) {
    ++g_checks;
    if (!passed) {
      std::cerr << "FAILED: " << message << '\n';
      std::exit(1);
    }
  }

  void put16(std::vector<char>& out, uint32_t value) {
    out.push_back(char(value & 0xFF));
    out.push_back(char((value >> 8) & 0xFF));
  }

  void put32(std::vector<char>& out, uint32_t value) {
    put16(out, value & 0xFFFF);
    put16(out, value >> 16);
  }

  void set32(std::vector<char>& out, size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
      out[at + size_t(i)] = char((value >> (8 * i)) & 0xFF);
    }
  }

  std::vector<char> pattern(size_t bytes, int seed) {
    std::vector<char> out;
    for (size_t i = 0; i < bytes; ++i) {
      out.push_back(char(i * 7 + size_t(seed)));
    }
    return out;
  }

  struct Entry {
    std::string name;
    std::vector<char> data;
    uint16_t method = 0;
    uint16_t flags = 0;
    // The directory's sizes, when they differ from the data's.
    uint32_t packed = UINT32_MAX;
    uint32_t size = UINT32_MAX;
    // The local header's compression method, when it differs from the directory's.
    uint16_t localMethod = UINT16_MAX;
  };

  struct Built {
    std::vector<char> bytes;
    std::vector<size_t> headers;    // each entry's local header
    std::vector<size_t> data;       // each entry's data
    std::vector<size_t> directory;  // each entry's directory record
    size_t end = 0;                 // the end of central directory record
  };

  // A zip archive as a usdz writer makes one: stored members whose data starts on 64 bytes (the local
  // extra field pads it), then the central directory and its end record.
  Built archive(const std::vector<Entry>& entries, const std::string& comment = std::string()) {
    Built built;
    std::vector<char>& out = built.bytes;
    for (const Entry& entry : entries) {
      built.headers.push_back(out.size());
      const size_t unpadded = out.size() + 30 + entry.name.size();
      size_t extra = (64 - unpadded % 64) % 64;
      if (extra != 0 && extra < 4) {
        extra += 64;  // an extra field holds at least its own 4 byte header
      }
      put32(out, 0x04034b50u);
      put16(out, 20);
      put16(out, entry.flags);
      put16(out, entry.localMethod != UINT16_MAX ? entry.localMethod : entry.method);
      put16(out, 0);
      put16(out, 0);
      put32(out, 0);
      put32(out, uint32_t(entry.data.size()));
      put32(out, uint32_t(entry.data.size()));
      put16(out, uint32_t(entry.name.size()));
      put16(out, uint32_t(extra));
      out.insert(out.end(), entry.name.begin(), entry.name.end());
      if (extra != 0) {
        put16(out, 0x1986);
        put16(out, uint32_t(extra - 4));
        out.insert(out.end(), extra - 4, '\0');
      }
      built.data.push_back(out.size());
      out.insert(out.end(), entry.data.begin(), entry.data.end());
    }
    const size_t directory = out.size();
    for (size_t index = 0; index < entries.size(); ++index) {
      const Entry& entry = entries[index];
      built.directory.push_back(out.size());
      put32(out, 0x02014b50u);
      put16(out, 20);
      put16(out, 20);
      put16(out, entry.flags);
      put16(out, entry.method);
      put16(out, 0);
      put16(out, 0);
      put32(out, 0);
      put32(out, entry.packed != UINT32_MAX ? entry.packed : uint32_t(entry.data.size()));
      put32(out, entry.size != UINT32_MAX ? entry.size : uint32_t(entry.data.size()));
      put16(out, uint32_t(entry.name.size()));
      put16(out, 0);
      put16(out, 0);
      put16(out, 0);
      put16(out, 0);
      put32(out, 0);
      put32(out, uint32_t(built.headers[index]));
      out.insert(out.end(), entry.name.begin(), entry.name.end());
    }
    const size_t directorySize = out.size() - directory;
    built.end = out.size();
    put32(out, 0x06054b50u);
    put16(out, 0);
    put16(out, 0);
    put16(out, uint32_t(entries.size()));
    put16(out, uint32_t(entries.size()));
    put32(out, uint32_t(directorySize));
    put32(out, uint32_t(directory));
    put16(out, uint32_t(comment.size()));
    out.insert(out.end(), comment.begin(), comment.end());
    return built;
  }

  struct Fixture {
    std::filesystem::path directory;
    int count = 0;

    std::string write(const std::vector<char>& bytes) {
      const std::filesystem::path path = directory / ("case" + std::to_string(count++) + ".usdz");
      std::ofstream stream(path, std::ios::binary | std::ios::trunc);
      stream.write(bytes.data(), std::streamsize(bytes.size()));
      return path.string();
    }
  };

  // The member's bytes, read at the offset the archive gives for it.
  std::vector<char> readMember(const UsdzArchive& zip, const UsdzArchive::Member& member, uint64_t& offset) {
    check(zip.dataOffset(member, offset), "no data offset for a stored member");
    std::ifstream stream(zip.filename(), std::ios::binary);
    stream.seekg(std::streamoff(offset));
    std::vector<char> bytes(size_t(member.size));
    stream.read(bytes.data(), std::streamsize(bytes.size()));
    return bytes;
  }

}

int main(int argc, char** argv) {
  Fixture fixture { std::filesystem::path(argc > 1 ? argv[1] : "usdz-fixture") };
  std::filesystem::remove_all(fixture.directory);
  std::filesystem::create_directories(fixture.directory);

  // The key a member is found by.
  check(UsdzArchive::key("Textures\\Wall_A.DDS") == "textures/wall_a.dds", "key: case and separators");
  check(UsdzArchive::key("./textures/./a.dds") == "textures/a.dds", "key: dot segments");
  check(UsdzArchive::key("/a.dds") == "a.dds", "key: a leading separator");
  check(UsdzArchive::key("../a.dds") == "../a.dds", "key: a parent folder is kept");

  // A usdz as the packer writes one: a USD layer first, a folder, textures in and out of a folder.
  {
    const std::vector<char> a = pattern(100, 1);
    const std::vector<char> b = pattern(200, 2);
    const Built built = archive({ { "mod.usda", pattern(40, 3) }, { "textures/", {} }, { "textures/Wall_A.dds", a },
                                  { "1xp.dds", b } });
    UsdzArchive zip;
    check(zip.open(fixture.write(built.bytes)), "a usdz: refused (" + zip.error() + ")");
    check(zip.size() == 3 && zip.skipped() == 0, "a usdz: three stored files, the folder not counted");
    for (const char* name : { "textures/Wall_A.dds", "TEXTURES\\wall_a.DDS", "./textures/wall_a.dds", "textures/./wall_a.dds" }) {
      const UsdzArchive::Member* member = zip.find(name);
      check(member != nullptr, std::string("a usdz: ") + name + " not found");
      uint64_t offset = 0;
      check(readMember(zip, *member, offset) == a, std::string("a usdz: ") + name + " read other bytes");
      check(offset % 64 == 0 && offset == built.data[2], std::string("a usdz: ") + name + " at another offset");
    }
    uint64_t offset = 0;
    check(zip.find("1xp.dds") != nullptr && readMember(zip, *zip.find("1xp.dds"), offset) == b, "a usdz: 1xp.dds");
    check(zip.find("textures/") == nullptr && zip.find("textures") == nullptr, "a usdz: the folder was found");
    check(zip.find("missing.dds") == nullptr && zip.find("wall_a.dds") == nullptr, "a usdz: a missing file was found");
  }

  // An archive with a comment after its end record, and an empty one.
  {
    UsdzArchive zip;
    check(zip.open(fixture.write(archive({ { "a.dds", pattern(10, 4) } }, std::string(300, 'c')).bytes)) &&
          zip.find("a.dds") != nullptr, "a comment: the end record was not found");
    UsdzArchive empty;
    check(empty.open(fixture.write(archive({}).bytes)) && empty.size() == 0, "an empty archive: refused");
  }

  // Members it leaves out, counted: compressed, encrypted, sizes that differ, bytes past the directory,
  // a second copy of a name (the first is kept).
  {
    Entry deflated { "deflated.dds", pattern(50, 5) };
    deflated.method = 8;
    Entry encrypted { "encrypted.dds", pattern(50, 6) };
    encrypted.flags = 1;
    Entry differ { "differ.dds", pattern(50, 7) };
    differ.size = 60;
    Entry past { "past.dds", pattern(50, 8) };
    past.packed = past.size = 100000;
    const std::vector<char> first = pattern(30, 9);
    const Built built = archive({ deflated, encrypted, differ, past, { "dup.dds", first }, { "DUP.dds", pattern(30, 10) },
                                  { "kept.dds", pattern(20, 11) } });
    UsdzArchive zip;
    check(zip.open(fixture.write(built.bytes)), "left out: refused (" + zip.error() + ")");
    check(zip.size() == 2 && zip.skipped() == 5, "left out: " + std::to_string(zip.size()) + " kept, " +
                                                  std::to_string(zip.skipped()) + " left out");
    for (const char* name : { "deflated.dds", "encrypted.dds", "differ.dds", "past.dds" }) {
      check(zip.find(name) == nullptr, std::string("left out: ") + name + " was found");
    }
    uint64_t offset = 0;
    check(readMember(zip, *zip.find("dup.dds"), offset) == first, "left out: the second copy of a name won");
    check(zip.find("kept.dds") != nullptr, "left out: kept.dds was lost");
  }

  // A local header that is not its directory record's: no data offset.
  {
    Entry local { "local.dds", pattern(40, 12) };
    local.localMethod = 8;
    Built built = archive({ { "signature.dds", pattern(40, 13) }, local });
    set32(built.bytes, built.headers[0], 0x12345678u);
    UsdzArchive zip;
    check(zip.open(fixture.write(built.bytes)) && zip.size() == 2, "local headers: refused");
    uint64_t offset = 0;
    check(!zip.dataOffset(*zip.find("signature.dds"), offset), "local headers: a wrong signature was read");
    check(!zip.dataOffset(*zip.find("local.dds"), offset), "local headers: a compressed local member was read");
  }

  // Archives it refuses.
  {
    const Built good = archive({ { "a.dds", pattern(64, 14) }, { "b.dds", pattern(64, 15) } });
    UsdzArchive zip;

    Built zip64 = good;
    for (size_t at = good.end + 8; at < good.end + 12; ++at) {
      zip64.bytes[at] = '\xFF';  // both entry counts 0xFFFF
    }
    check(!zip.open(fixture.write(zip64.bytes)) && zip.error().find("ZIP64") != std::string::npos && zip.size() == 0,
          "ZIP64 entries: accepted");
    Built offset64 = good;
    set32(offset64.bytes, good.end + 16, 0xFFFFFFFFu);
    check(!zip.open(fixture.write(offset64.bytes)) && zip.error().find("ZIP64") != std::string::npos, "a ZIP64 offset: accepted");
    // A ZIP64 end locator before the end record.
    std::vector<char> locator(good.bytes.begin(), good.bytes.begin() + std::ptrdiff_t(good.end));
    put32(locator, 0x07064b50u);
    locator.insert(locator.end(), 16, '\0');
    locator.insert(locator.end(), good.bytes.begin() + std::ptrdiff_t(good.end), good.bytes.end());
    check(!zip.open(fixture.write(locator)) && zip.error().find("ZIP64") != std::string::npos, "a ZIP64 locator: accepted");

    Built disks = good;
    disks.bytes[good.end + 4] = 1;
    check(!zip.open(fixture.write(disks.bytes)), "several disks: accepted");

    Built damaged = good;
    set32(damaged.bytes, good.directory[1], 0x02014b51u);
    check(!zip.open(fixture.write(damaged.bytes)) && zip.size() == 0, "a damaged directory record: accepted");

    Built runs = good;
    set32(runs.bytes, good.end + 12, uint32_t(good.end));  // a directory as large as the file before it
    check(!zip.open(fixture.write(runs.bytes)), "a directory past the end record: accepted");

    std::vector<char> cut(good.bytes.begin(), good.bytes.begin() + std::ptrdiff_t(good.directory[1] + 10));
    check(!zip.open(fixture.write(cut)), "a file cut in its directory: accepted");
    check(!zip.open(fixture.write(pattern(4096, 16))), "a file of other bytes: accepted");
    check(!zip.open(fixture.write(std::vector<char>(10, 'x'))), "10 bytes: accepted");
    check(!zip.open(fixture.write(std::vector<char>())), "an empty file: accepted");
    check(!zip.open((fixture.directory / "missing.usdz").string()), "a missing file: accepted");
    check(zip.find("a.dds") == nullptr, "a refused archive kept a member");
  }

  std::filesystem::remove_all(fixture.directory);
  std::cout << "usdz archive tests: all checks passed (" << g_checks << " checks, " << fixture.count << " files)\n";
  return 0;
}
