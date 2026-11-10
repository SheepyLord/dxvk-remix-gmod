// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

namespace dxvk::vrpng {
  inline void word(std::vector<uint8_t>& out, uint32_t v) {
    for (int i=24; i>=0; i-=8) { out.push_back(uint8_t(v>>i)); }
  }
  inline void chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    word(out,uint32_t(data.size()));
    const size_t begin=out.size();
    out.insert(out.end(),type,type+4); out.insert(out.end(),data.begin(),data.end());
    uint32_t crc=~0u;
    for (size_t i=begin; i<out.size(); ++i) {
      crc^=out[i];
      for (int b=0; b<8; ++b) { crc=(crc>>1)^((0u-(crc&1))&0xedb88320u); }
    }
    word(out,~crc);
  }
  inline bool save(const std::filesystem::path& path, uint32_t w, uint32_t h, const uint8_t* rgba) {
    std::vector<uint8_t> raw; raw.reserve((size_t(w)*4+1)*h);
    uint32_t a=1,b=0;
    for (uint32_t y=0; y<h; ++y) {
      raw.push_back(0);
      raw.insert(raw.end(),rgba+size_t(y)*w*4,rgba+size_t(y+1)*w*4);
    }
    for (auto v:raw) { a=(a+v)%65521; b=(b+a)%65521; }
    std::vector<uint8_t> z {0x78,0x01};
    for (size_t start=0; start<raw.size();) {
      const uint16_t len=uint16_t(std::min(size_t(65535),raw.size()-start));
      z.push_back(start+len==raw.size()?1:0);
      z.push_back(uint8_t(len)); z.push_back(uint8_t(len>>8));
      z.push_back(uint8_t(~len)); z.push_back(uint8_t((~len)>>8));
      z.insert(z.end(),raw.begin()+start,raw.begin()+start+len); start+=len;
    }
    word(z,(b<<16)|a);
    std::vector<uint8_t> png {137,80,78,71,13,10,26,10}, header;
    word(header,w); word(header,h); header.insert(header.end(),{8,6,0,0,0});
    chunk(png,"IHDR",header); chunk(png,"IDAT",z); chunk(png,"IEND",{});
    std::ofstream file(path,std::ios::binary); file.write(reinterpret_cast<const char*>(png.data()),png.size());
    return bool(file);
  }
}
