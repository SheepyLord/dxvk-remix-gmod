/*
* Copyright (c) 2021-2022, NVIDIA CORPORATION. All rights reserved.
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
#include "../dx.hpp"
#include "file.hpp"
#include <cstdio>
#include <cassert>
// NV-DXVK start: dds_check_layout (R19)
#include <algorithm>
#include <climits>
#include <cstdint>
// NV-DXVK end

namespace gli{
namespace detail
{
	static char const FOURCC_DDS[] = {'D', 'D', 'S', ' '};

	enum dds_cubemap_flag
	{
		DDSCAPS2_CUBEMAP				= 0x00000200,
		DDSCAPS2_CUBEMAP_POSITIVEX		= 0x00000400,
		DDSCAPS2_CUBEMAP_NEGATIVEX		= 0x00000800,
		DDSCAPS2_CUBEMAP_POSITIVEY		= 0x00001000,
		DDSCAPS2_CUBEMAP_NEGATIVEY		= 0x00002000,
		DDSCAPS2_CUBEMAP_POSITIVEZ		= 0x00004000,
		DDSCAPS2_CUBEMAP_NEGATIVEZ		= 0x00008000,
		DDSCAPS2_VOLUME					= 0x00200000
	};

	enum
	{
		DDSCAPS2_CUBEMAP_ALLFACES = DDSCAPS2_CUBEMAP_POSITIVEX | DDSCAPS2_CUBEMAP_NEGATIVEX | DDSCAPS2_CUBEMAP_POSITIVEY | DDSCAPS2_CUBEMAP_NEGATIVEY | DDSCAPS2_CUBEMAP_POSITIVEZ | DDSCAPS2_CUBEMAP_NEGATIVEZ
	};

	enum dds_flag
	{
		DDSD_CAPS			= 0x00000001,
		DDSD_HEIGHT			= 0x00000002,
		DDSD_WIDTH			= 0x00000004,
		DDSD_PITCH			= 0x00000008,
		DDSD_PIXELFORMAT	= 0x00001000,
		DDSD_MIPMAPCOUNT	= 0x00020000,
		DDSD_LINEARSIZE		= 0x00080000,
		DDSD_DEPTH			= 0x00800000
	};

	enum dds_surface_flag
	{
		DDSCAPS_COMPLEX				= 0x00000008,
		DDSCAPS_MIPMAP				= 0x00400000,
		DDSCAPS_TEXTURE				= 0x00001000
	};

	struct dds_pixel_format
	{
		std::uint32_t size; // 32
		dx::ddpf flags;
		dx::d3dfmt fourCC;
		std::uint32_t bpp;
		glm::u32vec4 Mask;
	};

	struct dds_header
	{
		std::uint32_t Size;
		std::uint32_t Flags;
		std::uint32_t Height;
		std::uint32_t Width;
		std::uint32_t Pitch;
		std::uint32_t Depth;
		std::uint32_t MipMapLevels;
		std::uint32_t Reserved1[11];
		dds_pixel_format Format;
		std::uint32_t SurfaceFlags;
		std::uint32_t CubemapFlags;
		std::uint32_t Reserved2[3];
	};

	static_assert(sizeof(dds_header) == 124, "DDS Header size mismatch");

	enum d3d10_resource_dimension
	{
		D3D10_RESOURCE_DIMENSION_UNKNOWN     = 0,
		D3D10_RESOURCE_DIMENSION_BUFFER      = 1,
		D3D10_RESOURCE_DIMENSION_TEXTURE1D   = 2,
		D3D10_RESOURCE_DIMENSION_TEXTURE2D   = 3,
		D3D10_RESOURCE_DIMENSION_TEXTURE3D   = 4 
	};

	enum d3d10_resource_misc_flag
	{
		D3D10_RESOURCE_MISC_GENERATE_MIPS		= 0x01,
		D3D10_RESOURCE_MISC_SHARED				= 0x02,
		D3D10_RESOURCE_MISC_TEXTURECUBE			= 0x04,
		D3D10_RESOURCE_MISC_SHARED_KEYEDMUTEX	= 0x10,
		D3D10_RESOURCE_MISC_GDI_COMPATIBLE		= 0x20,
	};

	enum dds_alpha_mode
	{
		DDS_ALPHA_MODE_UNKNOWN					= 0x0,
		DDS_ALPHA_MODE_STRAIGHT					= 0x1,
		DDS_ALPHA_MODE_PREMULTIPLIED			= 0x2,
		DDS_ALPHA_MODE_OPAQUE					= 0x3,
		DDS_ALPHA_MODE_CUSTOM					= 0x4
	};

	struct dds_header10
	{
		dds_header10() :
			Format(dx::DXGI_FORMAT_UNKNOWN),
			ResourceDimension(D3D10_RESOURCE_DIMENSION_UNKNOWN),
			MiscFlag(0),
			ArraySize(0),
			AlphaFlags(DDS_ALPHA_MODE_UNKNOWN)
		{}

		dx::dxgiFormat				Format;
		d3d10_resource_dimension	ResourceDimension;
		std::uint32_t				MiscFlag; // D3D10_RESOURCE_MISC_GENERATE_MIPS
		std::uint32_t				ArraySize;
		dds_alpha_mode				AlphaFlags; // Should be 0 whenever possible to avoid D3D utility library to fail
	};

	static_assert(sizeof(dds_header10) == 20, "DDS DX10 Extended Header size mismatch");

	inline target get_target(dds_header const& Header, dds_header10 const& Header10)
	{
		if(Header.CubemapFlags & detail::DDSCAPS2_CUBEMAP)
		{
			if(Header10.ArraySize > 1)
				return TARGET_CUBE_ARRAY;
			else
				return TARGET_CUBE;
		}
		else if(Header10.ArraySize > 1)
		{
			if(Header.Flags & detail::DDSD_HEIGHT)
				return TARGET_2D_ARRAY;
			else
				return TARGET_1D_ARRAY;
		}
		else if(Header10.ResourceDimension == D3D10_RESOURCE_DIMENSION_TEXTURE1D)
			return TARGET_1D;
		else if(Header10.ResourceDimension == D3D10_RESOURCE_DIMENSION_TEXTURE3D || Header.Flags & detail::DDSD_DEPTH || Header.CubemapFlags & detail::DDSCAPS2_VOLUME)
			return TARGET_3D;
		else
			return TARGET_2D;
	}

	// Some formats have multiple fourcc values. This function allows remapping to the default fourcc value of a format
	inline dx::d3dfmt remap_four_cc(dx::d3dfmt FourCC)
	{
		switch(FourCC)
		{
		default:
			return FourCC;
		case dx::D3DFMT_BC4U:
			return dx::D3DFMT_ATI1;
		case dx::D3DFMT_BC4S:
			return dx::D3DFMT_AT1N;
		case dx::D3DFMT_BC5U:
			return dx::D3DFMT_ATI2;
		case dx::D3DFMT_BC5S:
			return dx::D3DFMT_AT2N;
		}
	}

  inline gli::format get_dds_format(const dds_header& Header, const dds_header10& Header10)
	{
		dx DX;
		gli::format Format(static_cast<gli::format>(gli::FORMAT_INVALID));
		if((Header.Format.flags & (dx::DDPF_RGB | dx::DDPF_ALPHAPIXELS | dx::DDPF_ALPHA | dx::DDPF_YUV | dx::DDPF_LUMINANCE)) && Format == static_cast<format>(gli::FORMAT_INVALID) && Header.Format.bpp != 0)
		{
			switch(Header.Format.bpp)
			{
				default:
					GLI_ASSERT(0);
					break;
				case 8:
				{
					if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RG4_UNORM_PACK8).Mask)))
						Format = FORMAT_RG4_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_L8_UNORM_PACK8).Mask)))
						Format = FORMAT_L8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_A8_UNORM_PACK8).Mask)))
						Format = FORMAT_A8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_R8_UNORM_PACK8).Mask)))
						Format = FORMAT_R8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RG3B2_UNORM_PACK8).Mask)))
						Format = FORMAT_RG3B2_UNORM_PACK8;
					else
						GLI_ASSERT(0);
					break;
				}
				case 16:
				{
					if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RGBA4_UNORM_PACK16).Mask)))
						Format = FORMAT_RGBA4_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_BGRA4_UNORM_PACK16).Mask)))
						Format = FORMAT_BGRA4_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_R5G6B5_UNORM_PACK16).Mask)))
						Format = FORMAT_R5G6B5_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_B5G6R5_UNORM_PACK16).Mask)))
						Format = FORMAT_B5G6R5_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RGB5A1_UNORM_PACK16).Mask)))
						Format = FORMAT_RGB5A1_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_BGR5A1_UNORM_PACK16).Mask)))
						Format = FORMAT_BGR5A1_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_LA8_UNORM_PACK8).Mask)))
						Format = FORMAT_LA8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RG8_UNORM_PACK8).Mask)))
						Format = FORMAT_RG8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_L16_UNORM_PACK16).Mask)))
						Format = FORMAT_L16_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_A16_UNORM_PACK16).Mask)))
						Format = FORMAT_A16_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_R16_UNORM_PACK16).Mask)))
						Format = FORMAT_R16_UNORM_PACK16;
					else
						GLI_ASSERT(0);
					break;
				}
				case 24:
				{
					if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RGB8_UNORM_PACK8).Mask)))
						Format = FORMAT_RGB8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_BGR8_UNORM_PACK8).Mask)))
						Format = FORMAT_BGR8_UNORM_PACK8;
					else
						GLI_ASSERT(0);
					break;
				}
				case 32:
				{
					if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_BGR8_UNORM_PACK32).Mask)))
						Format = FORMAT_BGR8_UNORM_PACK32;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_BGRA8_UNORM_PACK8).Mask)))
						Format = FORMAT_BGRA8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RGBA8_UNORM_PACK8).Mask)))
						Format = FORMAT_RGBA8_UNORM_PACK8;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RGB10A2_UNORM_PACK32).Mask)))
						Format = FORMAT_RGB10A2_UNORM_PACK32;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_LA16_UNORM_PACK16).Mask)))
						Format = FORMAT_LA16_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_RG16_UNORM_PACK16).Mask)))
						Format = FORMAT_RG16_UNORM_PACK16;
					else if(glm::all(glm::equal(Header.Format.Mask, DX.translate(FORMAT_R32_SFLOAT_PACK32).Mask)))
						Format = FORMAT_R32_SFLOAT_PACK32;
					else
						GLI_ASSERT(0);
					break;
				}
			}
		}
		else if((Header.Format.flags & dx::DDPF_FOURCC) && (Header.Format.fourCC != dx::D3DFMT_DX10) && (Header.Format.fourCC != dx::D3DFMT_GLI1) && (Format == static_cast<format>(gli::FORMAT_INVALID)))
		{
			dx::d3dfmt const FourCC = detail::remap_four_cc(Header.Format.fourCC);
			Format = DX.find(FourCC);
		}
		else if(Header.Format.fourCC == dx::D3DFMT_DX10 || Header.Format.fourCC == dx::D3DFMT_GLI1)
			Format = DX.find(Header.Format.fourCC, Header10.Format);

		GLI_ASSERT(Format != static_cast<format>(gli::FORMAT_INVALID));
		return Format;
	}

	// NV-DXVK start: never read or copy past a DDS file's end (R19)
	// GLI_ASSERT is empty in release builds, so nothing below may rely on it. A DDS file comes from any
	// mod the runtime loads; its header decides how much is read and written. Both DDS readers (this
	// one and the runtime's partial loader, rtx_dds_file_parser.h) check the header with
	// dds_check_layout before they read a byte of the data.

	// The most mip levels a reader takes: 16 make a 32768 texel side, the largest image a GPU creates.
	// The partial loader's table of level sizes and GLI's texture cache (texture.hpp) both hold 16.
	static std::uint32_t const dds_max_levels = 16;
	// The most array layers: D3D11's and the usual Vulkan limit.
	static std::uint32_t const dds_max_layers = 2048;
	// The longest side: twice the largest a GPU creates. It keeps every size GLI computes in int.
	static std::uint32_t const dds_max_side = 65536;

	// What a DDS file's data holds, from its headers.
	struct dds_layout
	{
		std::uint32_t Width;
		std::uint32_t Height;
		std::uint32_t Depth;	// a volume's depth, else 1
		std::uint32_t Levels;	// 1 to dds_max_levels
		std::uint32_t Layers;	// the DX10 header's array size, at least 1
		std::uint32_t Faces;	// a cube map's faces (1 to 6), else 1
		std::uint64_t LevelSize[dds_max_levels];	// bytes of each level of one face
		std::uint64_t FaceSize;	// bytes of every level of one face
		std::uint64_t Size;		// bytes of the data: FaceSize * Faces * Layers
	};

	inline bool dds_mul(std::uint64_t A, std::uint64_t B, std::uint64_t & Result)
	{
		if(A != 0 && B > UINT64_MAX / A)
			return false;
		Result = A * B;
		return true;
	}

	inline bool dds_add(std::uint64_t A, std::uint64_t B, std::uint64_t & Result)
	{
		if(B > UINT64_MAX - A)
			return false;
		Result = A + B;
		return true;
	}

	// Fills Layout from the headers. False for a format GLI does not know, a side of 0 or longer than
	// dds_max_side, more mip levels than dds_max_levels or than the sides allow (floor(log2(longest
	// side)) + 1), no cube face, more than dds_max_layers layers, or data larger than DataSize, the
	// bytes after the headers. A mip count of 0 reads as 1, as Microsoft's DDS loaders read it. Sizes
	// are summed in 64 bits with overflow checks; nothing is written past Layout.
	inline bool dds_check_layout(dds_header const & Header, dds_header10 const & Header10, gli::format Format, std::uint64_t DataSize, dds_layout & Layout)
	{
		Layout = dds_layout();
		if(!is_valid(Format))
			return false;
		std::uint64_t const BlockSize = block_size(Format);
		ivec3 const BlockExtent = block_extent(Format);
		if(BlockSize == 0 || BlockExtent.x < 1 || BlockExtent.y < 1 || BlockExtent.z < 1)
			return false;

		std::uint32_t const Width = Header.Width;
		std::uint32_t const Height = Header.Height;
		std::uint32_t const Depth = (Header.CubemapFlags & DDSCAPS2_VOLUME) ? Header.Depth : 1;
		if(Width < 1 || Height < 1 || Depth < 1 || Width > dds_max_side || Height > dds_max_side || Depth > dds_max_side)
			return false;

		std::uint32_t const Levels = (Header.Flags & DDSD_MIPMAPCOUNT) ? std::max<std::uint32_t>(Header.MipMapLevels, 1) : 1;
		std::uint32_t const Longest = std::max<std::uint32_t>(Width, std::max<std::uint32_t>(Height, Depth));
		std::uint32_t LevelsAllowed = 1;
		while((Longest >> LevelsAllowed) != 0)
			++LevelsAllowed;
		if(Levels > LevelsAllowed || Levels > dds_max_levels)
			return false;

		std::uint32_t Faces = 1;
		if(Header.CubemapFlags & DDSCAPS2_CUBEMAP)
			Faces = static_cast<std::uint32_t>(glm::bitCount(Header.CubemapFlags & DDSCAPS2_CUBEMAP_ALLFACES));
		std::uint32_t const Layers = std::max<std::uint32_t>(Header10.ArraySize, 1);
		if(Faces < 1 || Layers > dds_max_layers)
			return false;

		std::uint64_t FaceSize = 0;
		for(std::uint32_t Level = 0; Level < Levels; ++Level)
		{
			std::uint64_t const BlocksX = (std::max<std::uint64_t>(Width >> Level, 1) + BlockExtent.x - 1) / BlockExtent.x;
			std::uint64_t const BlocksY = (std::max<std::uint64_t>(Height >> Level, 1) + BlockExtent.y - 1) / BlockExtent.y;
			std::uint64_t const BlocksZ = (std::max<std::uint64_t>(Depth >> Level, 1) + BlockExtent.z - 1) / BlockExtent.z;
			std::uint64_t Blocks = 0;
			std::uint64_t LevelSize = 0;
			if(!dds_mul(BlocksX, BlocksY, Blocks) || !dds_mul(Blocks, BlocksZ, Blocks))
				return false;
			// GLI's storage multiplies a level's block counts in int.
			if(Blocks > static_cast<std::uint64_t>(INT_MAX))
				return false;
			if(!dds_mul(Blocks, BlockSize, LevelSize) || !dds_add(FaceSize, LevelSize, FaceSize))
				return false;
			Layout.LevelSize[Level] = LevelSize;
		}

		std::uint64_t Size = 0;
		if(!dds_mul(FaceSize, Faces, Size) || !dds_mul(Size, Layers, Size) || Size > DataSize)
			return false;

		Layout.Width = Width;
		Layout.Height = Height;
		Layout.Depth = Depth;
		Layout.Levels = Levels;
		Layout.Layers = Layers;
		Layout.Faces = Faces;
		Layout.FaceSize = FaceSize;
		Layout.Size = Size;
		return true;
	}
	// NV-DXVK end
}//namespace detail

	inline texture load_dds(char const * Data, std::size_t Size)
	{
		// NV-DXVK start: never read or copy past Size (R19). Each header is read only when Size holds
		// it, and the data only when the headers' layout fits in what follows them.
		if(Data == nullptr || Size < sizeof(detail::FOURCC_DDS) + sizeof(detail::dds_header))
			return texture();

		if(strncmp(Data, detail::FOURCC_DDS, 4) != 0)
			return texture();
		std::size_t Offset = sizeof(detail::FOURCC_DDS);

		detail::dds_header Header;
		std::memcpy(&Header, Data + Offset, sizeof(Header));
		Offset += sizeof(detail::dds_header);

		detail::dds_header10 Header10;
		if((Header.Format.flags & dx::DDPF_FOURCC) && (Header.Format.fourCC == dx::D3DFMT_DX10 || Header.Format.fourCC == dx::D3DFMT_GLI1))
		{
			if(Size - Offset < sizeof(Header10))
				return texture();
			std::memcpy(&Header10, Data + Offset, sizeof(Header10));
			Offset += sizeof(detail::dds_header10);
		}

		gli::format Format = detail::get_dds_format(Header, Header10);
		detail::dds_layout Layout;
		if(!detail::dds_check_layout(Header, Header10, Format, Size - Offset, Layout))
			return texture();

		texture Texture(
			get_target(Header, Header10), Format,
			texture::extent_type(Layout.Width, Layout.Height, Layout.Depth),
			Layout.Layers, Layout.Faces, Layout.Levels);

		if(Texture.empty() || Texture.size() > Size - Offset)
			return texture();

		std::memcpy(Texture.data(), Data + Offset, Texture.size());

		return Texture;
		// NV-DXVK end
	}

	inline texture load_dds(char const * Filename)
	{
		FILE* File = detail::open_file(Filename, "rb");
		if(!File)
			return texture();

		// NV-DXVK start: a file ftell cannot measure (2 GB and more), an empty one or a short read loads
		// nothing (R19)
		long const Beg = std::ftell(File);
		long const End = std::fseek(File, 0, SEEK_END) == 0 ? std::ftell(File) : -1L;
		if(Beg < 0 || End <= Beg || std::fseek(File, Beg, SEEK_SET) != 0)
		{
			std::fclose(File);
			return texture();
		}

		std::vector<char> Data(static_cast<std::size_t>(End - Beg));

		std::size_t const Read = std::fread(Data.data(), 1, Data.size(), File);
		std::fclose(File);
		if(Read != Data.size())
			return texture();

		return load_dds(Data.data(), Data.size());
		// NV-DXVK end
	}

	inline texture load_dds(std::string const & Filename)
	{
		return load_dds(Filename.c_str());
	}
}//namespace gli
