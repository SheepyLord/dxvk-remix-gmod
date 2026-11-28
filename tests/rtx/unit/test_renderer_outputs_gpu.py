# SPDX-License-Identifier: MIT
"""Exercise the production sRGB output and lower-cloud coverage shaders on Vulkan."""
from pathlib import Path
import re
import sys

def main():
    try:
        import numpy as np
        import slangpy as spy
    except ImportError:
        print('The Vulkan renderer-output tests require slangpy and numpy.')
        return 77
    root = Path(__file__).resolve().parents[3]
    build = Path(sys.argv[1]).resolve()
    shaders = root / 'src/dxvk/shaders'
    includes = [shaders, shaders/'rtx', shaders/'numos_shim', build/'src/dxvk/numos_host', root/'submodules',
                root/'submodules/rtxdi/rtxdi-sdk/include', root/'submodules/rtxdi/rtxdi-sdk/include/volumetrics',
                root/'submodules/rtxcr/shaders/include', root/'submodules/numos/shaders']
    gpu = spy.Device(type=spy.DeviceType.vulkan, compiler_options={
        'include_paths': [str(p) for p in includes], 'defines': {'__SLANG__': '1'}})
    usage = spy.TextureUsage.shader_resource | spy.TextureUsage.unordered_access
    def texture(fmt, data):
        tex = gpu.create_texture(format=fmt, width=data.shape[1], height=data.shape[0], usage=usage)
        tex.copy_from_numpy(data)
        return tex
    def kernel(name):
        path = shaders / name
        if name.endswith('srgb_dither.comp.slang'):
            # SlangPy owns the parameter block. Its reflection API cannot bind DXVK's global
            # Vulkan push-constant bank, so use the identical struct as an ordinary constant buffer.
            target = build / 'renderer-output-test' / path.name
            target.parent.mkdir(exist_ok=True)
            code = path.read_text(encoding='utf-8')
            assert code.count('layout(push_constant)') == 1
            code = re.sub(r'\[\[vk::binding\([^)]*\)\]\]', '', code)
            target.write_text(code.replace('layout(push_constant)', ''), encoding='utf-8')
            path = target
        return gpu.create_compute_kernel(gpu.load_program(str(path), ['main']))
    color = kernel('rtx/pass/srgb_dither/srgb_dither.comp.slang')
    w, h = 19, 11
    values = np.linspace(.001, 1.2, w*h*4, dtype=np.float16).reshape(h,w,4)
    blue = gpu.create_texture(type=spy.TextureType.texture_2d_array, array_length=64, width=128, height=128,
                              format=spy.Format.rgba8_unorm, usage=spy.TextureUsage.shader_resource)
    noise = np.random.default_rng(7).integers(0, 256, (128,128,4), dtype=np.uint8)
    for layer in range(64):
        blue.copy_from_numpy(noise, layer, 0)
    for convert,dither,invert,mode in [(0,0,0,0),(1,0,0,0),(1,2,.3,0),(0,1,1,1)]:
        cb = dict(performSRGBConversion=convert,ditherMode=dither,frameIndex=7,inversionAmount=invert,
                  inversionMode=mode,inversionThreshold=.55,pad1=0)
        source = texture(spy.Format.rgba16_float, values)
        outputs = []
        for read_other in (0,1):
            dest = texture(spy.Format.rgba16_float, np.zeros_like(values) if read_other else values)
            color.dispatch(thread_count=[w,h,1], vars=dict(InOutColorBuffer=dest, IntermediateColor=source,
                           cb=dict(cb,readIntermediate=read_other),BlueNoise=blue))
            outputs.append(dest.to_numpy())
        np.testing.assert_array_equal(outputs[0],outputs[1])
        assert np.any(outputs[0][...,:3] != 0)
    print('sRGB: in-place and separate-input outputs are bit-identical in four modes')
    classify = kernel('rtx/pass/numos/numos_lower_tiles.comp.slang')
    w, h = 101, 75
    cols,rows=(w+31)//32,(h+31)//32
    ident=np.eye(4,dtype=np.float32)
    reverse=ident.copy();reverse[2,2]=-1
    # With identity transforms all rays point toward positive Z. The two projections can disagree at the horizon.
    for pixels,flip,jitter,keep in [([],1,False,False), ([(100,74)],1,False,True), ([(0,0)],1,False,True),
                                    ([(48,40)],0,False,False), ([(48,40)],0,True,True)]:
        z=np.full((h,w),-42,dtype=np.float32)
        for x,y in pixels:z[y,x]=500001
        depth=texture(spy.Format.r32_float,z)
        output=texture(spy.Format.r32_uint,np.zeros((rows,cols),dtype=np.uint32))
        camera=dict(resolution=[w,h],viewToWorld=ident,projectionToView=ident,projectionToViewJittered=reverse if jitter else ident)
        classify.dispatch(thread_count=[8*cols,8*rows,1],vars=dict(
            frame=dict(primaryDirectMissLinearViewZ=500001,camera=camera),sky=dict(isZUp=1,flipUpAxis=flip),linearZ=depth,tiles=output))
        expected=np.zeros((rows,cols),dtype=np.uint32)
        if keep:
            for x,y in pixels:
                tx,ty=x//32,y//32
                expected[max(ty-1,0):ty+2,max(tx-1,0):tx+2]=1
        np.testing.assert_array_equal(output.to_numpy().reshape(rows,cols), expected)
    print('cloud tiles: covered, both odd-sized edges, axis flip and a jitter-only miss passed')
    validate_hidden_history(gpu, spy, np, build, texture)
    return 0


def validate_hidden_history(gpu, spy, np, build, make_texture):
    fixture = Path(__file__).with_name('lower_cloud_group_test.slang').read_text(encoding='utf-8')
    target = build / 'renderer-output-test'
    target.mkdir(exist_ok=True)
    w, h = 101, 75
    mask = np.array([[0, 1, 0, 0], [1, 0, 1, 0], [0, 1, 0, 1]], dtype=np.uint32)
    tiles = make_texture(spy.Format.r32_uint, mask)
    for mode, define, scale, schedule in [
            ('full', '', 1, 0), ('quarter', '', 2, 0x40000), ('reference', 'CLOUD_REFERENCE_PATH_TRACE', 1, 0),
            ('rebuild', 'CLOUD_SCREEN_REBUILD', 2, 0x40000), ('march', 'CLOUD_SCREEN_MARCH_ONLY', 4, 0xc0000)]:
        code = ('#define ' + define + ' 1\n' if define else '') + fixture
        path = target / ('hidden_' + mode + '.slang')
        path.write_text(code, encoding='utf-8')
        kernel = gpu.create_compute_kernel(gpu.load_program(str(path), ['main']))
        for frame in (0, 1, 5, 7):
            split = mode == 'march'
            width = (w + scale - 1) // scale if split else w
            height = (h + scale - 1) // scale if split else h
            marker = np.full((height, width, 4), 3, dtype=np.float32)
            color = make_texture(spy.Format.rgba32_float, marker)
            depth = make_texture(spy.Format.rgba32_float, marker)
            args = dict(cloudEnabled=1, cloudCoverageMean=.8, cloudLayer2CoverageMean=0,
                        cloudLayer2Enable=0, cloudViewSamples=16, cloudRenderFrameIdx=frame,
                        cloudScreenInterleave=schedule)
            bindings = dict(atmosphereArgs=args, lowerCloudTiles=tiles)
            if split:
                aux = make_texture(spy.Format.rg32_float, marker[:, :, :2].copy())
                bindings.update(cloudFreshDepth=depth, cloudFreshColor=color, cloudFreshAux=aux)
            else:
                state = make_texture(spy.Format.rgba32_float, marker)
                bindings.update(cloudDepthOutput=depth, cloudRenderOutput=color, cloudStateOutput=state)
                if mode == 'rebuild':
                    fallback = make_texture(spy.Format.r32_uint, np.ones(((h+15)//16, (w+15)//16), dtype=np.uint32))
                    bindings['cloudFallbackTiles'] = fallback
            gx = (w + 8*scale - 1) // (8*scale)
            gy = (h + 8*scale - 1) // (8*scale)
            shifted = mode in ('full', 'quarter')
            kernel.dispatch(thread_count=[(gx+int(shifted))*8, (gy+int(shifted))*8, 1], vars=bindings)
            yy, xx = np.indices((height, width))
            cell_x, cell_y = (xx, yy) if split else (xx//scale, yy//scale)
            if shifted:
                cell_x = cell_x + (5*frame)%8
                cell_y = cell_y + (3*frame)%8
            tile_x = np.minimum(cell_x//8 * 8*scale//32, mask.shape[1]-1)
            tile_y = np.minimum(cell_y//8 * 8*scale//32, mask.shape[0]-1)
            hidden = mask[tile_y, tile_x] == 0
            assert np.any(hidden) and np.any(~hidden)
            expected = marker.copy()
            expected[hidden] = [-1, 0, -1000000, -1 if split else 0]
            np.testing.assert_array_equal(depth.to_numpy(), expected)
            expected[hidden] = [0, 0, 0, 1]
            np.testing.assert_array_equal(color.to_numpy(), expected)
            if not split:
                expected[hidden] = 0
                np.testing.assert_array_equal(state.to_numpy(), expected)
    print('history: hidden groups clear only their own pixels at odd edges in five cloud schedules')


if __name__ == '__main__':
    raise SystemExit(main())
