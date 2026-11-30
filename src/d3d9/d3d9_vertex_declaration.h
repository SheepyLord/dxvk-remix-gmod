#pragma once

#include "d3d9_device_child.h"
#include "d3d9_util.h"

#include <vector>

namespace dxvk {

  enum class D3D9VertexDeclFlag {
    HasColor0,
    HasColor1,
    HasPositionT,
    HasPointSize,
    HasFog,
    HasBlendWeight,
    HasBlendIndices,
  };
  using D3D9VertexDeclFlags = Flags<D3D9VertexDeclFlag>;

  using D3D9VertexDeclBase = D3D9DeviceChild<IDirect3DVertexDeclaration9>;
  class D3D9VertexDecl final : public D3D9VertexDeclBase {

  public:

    D3D9VertexDecl(
            D3D9DeviceEx*      pDevice,
            DWORD              FVF);

    D3D9VertexDecl(
            D3D9DeviceEx*      pDevice,
      const D3DVERTEXELEMENT9* pVertexElements,
            uint32_t           DeclCount);

    HRESULT STDMETHODCALLTYPE QueryInterface(
            REFIID  riid,
            void** ppvObject);

    HRESULT STDMETHODCALLTYPE GetDeclaration(
            D3DVERTEXELEMENT9* pElement,
            UINT*              pNumElements);

    inline DWORD GetFVF() {
      return m_fvf;
    }

    void SetFVF(DWORD FVF);

    const D3D9VertexElements& GetElements() const {
      return m_elements;
    }

    // NV-DXVK start: Only scoped draw tracking needs the declared stream mask.
    uint32_t GetStreamMask() {
      if (m_streamMask == UINT32_MAX) {
        m_streamMask = 0;
        for (const auto& element : m_elements) {
          if (element.Stream < caps::MaxStreams && element.Type != D3DDECLTYPE_UNUSED) {
            m_streamMask |= 1u << element.Stream;
          }
        }
      }
      return m_streamMask;
    }
    // NV-DXVK end

    UINT GetSize() const {
      return m_size;
    }

    bool TestFlag(D3D9VertexDeclFlag flag) const {
      return m_flags.test(flag);
    }

    D3D9VertexDeclFlags GetFlags() const {
      return m_flags;
    }

    uint32_t GetTexcoordMask() const {
      return m_texcoordMask;
    }

  private:

    void Classify();

    D3D9VertexDeclFlags            m_flags;

    D3D9VertexElements             m_elements;

    DWORD                          m_fvf;

    uint32_t                       m_texcoordMask = 0;
    // NV-DXVK start: Computed on the first tracked draw, including declarations created with tracking off.
    uint32_t                       m_streamMask = UINT32_MAX;
    // NV-DXVK end

    // The size of Stream 0. That's all we care about.
    uint32_t                       m_size = 0;

  };

}