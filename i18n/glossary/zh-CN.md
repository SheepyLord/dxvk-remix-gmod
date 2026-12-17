# zh-CN glossary (Simplified Chinese, mainland conventions)

Terms follow NVIDIA's Chinese UI (GeForce/NVIDIA App, NVIDIA China site) where one exists.

## Style

- Labels, buttons, combo entries: short noun or verb phrases, no full stop.
- Tooltips and descriptions: full sentences ending in 。, full-width punctuation ，。：；（）“”.
- A half-width space between Chinese and Latin words or numbers (启用 DLSS, 每像素 1 次采样); none
  next to full-width punctuation.
- Parentheses: （） around Chinese text, () around Latin text, units or numbers, e.g. 延迟 (ms).
- A trailing colon after Chinese text becomes ：; trailing spaces and `...` are kept exactly as in
  the English.
- UI names quoted in sentences use “”; quotes that are part of a value, path or code stay ASCII.
- Kept as written: `rtx.*`/`dxvk.*` options, file names, environment variables, anything in
  backticks, keys (Alt+X, Ctrl, Shift), numbers and units (ms, px, MB, GB, fps, %, m, K, EV, nits),
  product and technique names (RTX, Remix, NVIDIA, DLSS, DLSS-RR, DLSS-FG, DLAA, NRD, ReBLUR, ReLAX,
  ReSTIR, ReSTIR GI, RTXDI, NRC, SHaRC, NEE, XeSS, FSR, TAA, TAA-U, NIS, Reflex, USD, HDR, SDR, ACES,
  AgX, OMM, PSR, PSTR, GI, IBL, SSS, LOD, BLAS, TLAS, VRAM, GPU, CPU, Vulkan, D3D9, Garry's Mod,
  ImGui, Numos), and short code words that name a mode or value.
- printf conversions unchanged and in order; a literal percent sign in a format string is `%%`.

## Rendering

| English | zh-CN | Notes |
|---|---|---|
| render / rendering | 渲染 | |
| path tracing / path tracer | 路径追踪 / 路径追踪器 | |
| ray tracing / raytraced | 光线追踪 / 光线追踪的 | |
| ray | 光线 | primary / secondary ray: 主光线 / 次级光线 |
| path | 路径 | |
| bounce | 反弹 | number of bounces: 反弹次数 |
| sample (n.) / sampling | 采样 / 采样 | samples per pixel: 每像素采样数 |
| resampling / reuse | 重采样 / 复用 | |
| reservoir | 蓄水池 | ReSTIR reservoirs |
| temporal / spatial | 时域 / 空间 | temporal accumulation: 时域累积 |
| accumulation | 累积 | |
| denoiser / denoising | 降噪器 / 降噪 | |
| noise | 噪点 (visible) / 噪声 (function: blue noise 蓝噪声) | |
| firefly | 萤火虫噪点 | |
| ghosting | 重影 | |
| flicker / shimmering | 闪烁 | |
| upscaler / upscaling | 超分辨率技术 / 超分辨率 | label "Upscaler" → 超分辨率; verb upscale → 放大 |
| resolution | 分辨率 | render / output resolution: 渲染 / 输出分辨率 |
| frame generation | 帧生成 | DLSS Frame Generation: DLSS 帧生成; multi frame generation: 多帧生成 |
| Ray Reconstruction | 光线重建 | as NVIDIA writes it: DLSS 光线重建 |
| Reflex low latency / Boost | Reflex 低延迟 / 加速 | modes: 关闭 / 启用 / 启用 + 加速 |
| latency | 延迟 | |
| frame rate / frame time | 帧率 / 帧时间 | |
| global illumination | 全局光照 | |
| direct / indirect lighting | 直接光照 / 间接光照 | |
| specular / diffuse | 镜面 / 漫反射 | |
| reflection / refraction | 反射 / 折射 | |
| shadow | 阴影 | |
| occlusion / ambient occlusion | 遮挡 / 环境光遮蔽 | |
| culling | 剔除 | |
| anti-culling | 反剔除 | |
| motion vectors | 运动矢量 | |
| depth / normal / tangent | 深度 / 法线 / 切线 | |
| geometry | 几何体 | |
| mesh | 网格 | |
| instance | 实例 | |
| vertex / triangle / primitive | 顶点 / 三角形 / 图元 | |
| draw call | 绘制调用 | |
| render target | 渲染目标 | |
| buffer | 缓冲区 | |
| shader | 着色器 | shader compilation: 着色器编译 |
| pipeline | 管线 | |
| post-processing | 后处理 | |
| composite | 合成 | |
| clamp | 钳制 | |
| bias | 偏差 (statistical) / 偏移 (positional offset) | |
| threshold | 阈值 | |
| intensity / strength | 强度 | |
| falloff / attenuation | 衰减 | |
| jitter / dithering | 抖动 | |
| filtering | 过滤 (texture) / 滤波 (denoiser signal) | |
| sharpening / sharpness | 锐化 / 锐度 | |

## Materials and textures

| English | zh-CN |
|---|---|
| texture | 纹理 |
| material | 材质 |
| albedo | 反照率 |
| roughness | 粗糙度 |
| metallic | 金属度 |
| normal map | 法线贴图 |
| height map / displacement | 高度图 / 置换 |
| emissive | 自发光 |
| opacity / opaque | 不透明度 / 不透明 |
| translucent / translucency | 半透明 |
| subsurface scattering | 次表面散射 |
| thin film | 薄膜 |
| anisotropy | 各向异性 |
| alpha test / alpha blend | Alpha 测试 / Alpha 混合 |
| cutout | 镂空 |
| tint | 染色 |
| mip / mipmap | Mip / Mip 贴图 |
| texture streaming | 纹理流式加载 |
| texture category | 纹理类别 |
| lightmap | 光照贴图 |
| decal | 贴花 |
| terrain | 地形 |
| opacity micromap | 不透明度微映射 (OMM) |

## Lights, sky, volumetrics, post

| English | zh-CN |
|---|---|
| light (source) | 光源 |
| lighting | 光照 |
| sun / moon / stars | 太阳 / 月亮 / 星星 |
| sky / skybox | 天空 / 天空盒 |
| atmosphere | 大气 |
| weather | 天气 |
| cloud | 云 |
| volumetrics / volumetric | 体积效果 / 体积 |
| volumetric lighting / fog | 体积光照 / 体积雾 |
| fog | 雾 |
| scattering | 散射 |
| particles / particle system | 粒子 / 粒子系统 |
| exposure / auto exposure | 曝光 / 自动曝光 |
| eye adaptation | 人眼适应 |
| tone mapping / tonemapper | 色调映射 / 色调映射器 |
| local / global tone mapping | 局部 / 全局色调映射 |
| bloom | 泛光 |
| vignette | 暗角 |
| chromatic aberration | 色差 |
| film grain | 胶片颗粒 |
| motion blur | 动态模糊 |
| depth of field | 景深 |
| color grading | 调色 |
| saturation / contrast / brightness | 饱和度 / 对比度 / 亮度 |
| luminance | 亮度 |
| radiance / irradiance | 辐射度 / 辐照度 |
| white point | 白点 |
| gamma | 伽马 |
| camera | 摄像机 |
| view model / player model | 视图模型 / 玩家模型 |
| portal / ray portal | 传送门 / 光线传送门 |

## Remix and modding

| English | zh-CN | Notes |
|---|---|---|
| capture | 捕获 | scene capture to USD |
| replacement / replacement asset | 替换 / 替换资产 | |
| enhancement / enhanced assets | 增强 / 增强资产 | |
| mod | 模组 | `mod.usda` stays |
| layer / config layer | 层 / 配置层 | |
| preset | 预设 | |
| hash / hash rule | 哈希 / 哈希规则 | texture / geometry / asset hash: 纹理 / 几何 / 资产哈希 |
| asset | 资产 | |
| game setup | 游戏设置 | |
| legacy (original game content) | 原版 | e.g. legacy material: 原版材质 |
| override | 覆盖 | |
| fallback | 回退 | |
| runtime | 运行时 | |
| plugin | 插件 | |
| picking / highlight / selection | 拾取 / 高亮 / 选择 | |
| wireframe | 线框 | |
| scene / object | 场景 / 物体 (scene) or 对象 (code) | |

## UI words

| English | zh-CN |
|---|---|
| settings / option | 设置 / 选项 |
| config / configuration | 配置 |
| enable / disable | 启用 / 禁用 |
| enabled / disabled (state) | 已启用 / 已禁用 |
| on / off (combo values) | 开启 / 关闭 |
| reset | 重置 |
| save / load | 保存 / 加载 |
| apply / cancel / close / OK | 应用 / 取消 / 关闭 / 确定 |
| show / hide | 显示 / 隐藏 |
| default / custom / auto | 默认 / 自定义 / 自动 |
| none | 无 |
| low / medium / high / ultra | 低 / 中 / 高 / 超高 |
| quality / balanced / performance / ultra performance (DLSS modes) | 质量 / 平衡 / 性能 / 超级性能 |
| image quality | 画质 |
| advanced / basic | 高级 / 基础 |
| debug | 调试 |
| developer menu | 开发者菜单 |
| User Graphics Settings | 用户图形设置 |
| statistics | 统计 |
| profiler | 性能分析器 |
| warning / error | 警告 / 错误 |
| driver | 驱动程序 |
| supported / unsupported | 支持 / 不支持 |
| recommended | 推荐 |
| memory / GPU memory | 内存 / 显存 (VRAM stays VRAM) |
| cache / budget | 缓存 / 预算 |
| hotkey / shortcut | 快捷键 |
| window / tab | 窗口 / 选项卡 |
| tooltip | 提示 |

## Settled while translating

| English | zh-CN | Notes |
|---|---|---|
| Enabled / Disabled as combo entries | 启用 / 禁用 | as status text (Light Shaping: Enabled): 已启用 / 已禁用 |
| pass (render pass) | 阶段 | Integrate Indirect pass: 间接积分阶段 |
| resolve / resolver | 解析 / 解析器 | |
| lobe | 波瓣 | |
| throughput | 通量 | |
| boiling (artifact) | 沸腾噪点 | |
| disocclusion | 去遮挡 | |
| (resource) aliasing | 别名 | |
| aerial perspective | 空气透视 | |
| haze | 雾霭 (sky/atmosphere text) / 霾 (preset name) | |
| silver lining | 银边 | |
| airglow | 气辉 | |
| Mie / Rayleigh | 米氏 / 瑞利 | |
| froxel, USD Stage, prim | kept: froxel, Stage | |
| billboard | 公告板 | |
| hair cards | 毛发面片 | |
| fallback light | 回退光源 | |
| light shaping | 光源塑形 | |
| effect light | 效果光源 | Add Light to Texture: 为纹理添加光源 |
| sprite sheet | 精灵表 | |
| precipitation | 降水 | |
| sampling rate (sparse rendering) | 采样率 | |
| Ultra Quality / Ultra Quality Plus (XeSS) | 超高质量 / 超高质量 Plus | |
| Insane (quality level) | 极致 | |
| legacy (older behaviour of the code) | 旧版 | legacy (original game content): 原版 |
| pipeline enum and pass names (FrameBegin, ViewModel, D3DFOG_*, VK_*) | kept unchanged | they are code identifiers |
| backticked button names | kept, Chinese name added after them | `Sample Memory`（内存采样） |

## Display names and identifiers (2026-10-30)

Weather preset names are translated in menus and status lines. The internal keys and exported
configuration values (clear, partlyCloudy, etc.) remain unchanged. Full radiance-cache labels
are localized; NRC and SHaRC remain the technical abbreviations.

## Settled for the upstream merge's texts (2026-11-15)

| English | zh-CN | Notes |
|---|---|---|
| water simulation | 水面模拟 | Water Simulation [Experimental]: 水面模拟 [实验性] |
| sludge | 污泥 | Sludge Texture (optional): 污泥纹理（可选） |
| ripple / wave (simulated) | 涟漪 / 波浪 | Wave Speed: 波速 |
| wind waves / swell / gust | 风浪 / 涌浪 / 阵风 | |
| droplet rings | 水滴环纹 | |
| slope, steepness (of waves) | 陡度 | |
| disturbance (of the water) | 扰动 | |
| dissolve / ramp | 溶解 / 渐变 | Dissolve Pattern: 溶解图案 |
| limbal ring | 角膜缘环 | |
| colour inversion / negative | 颜色反转 / 负片 | display-value negative: 显示值负片 |
| candidates (neighbour search) | 候选数 (labels) / 候选项 (sentences) | |
| spawn distribution | 生成分布 | By Triangle / By Surface Area: 按三角形 / 按表面积 |

## NUMOS Enhanced sky menu

| English | zh-CN |
|---|---|
| cirrus | 卷云 |
| altostratus | 高层云 |
| cloud billow | 云团起伏 |
| sun shafts | 太阳光束 |
| motion vectors | 运动矢量 |
| optical depth | 光学厚度 |
| preset transition | 天气过渡 |
| moon disc | 月面 |

## Settled for the upstream merge's texts (2026-12-17)

Sparse rendering's Importance mode, static BLASes and the replacement BLAS build budget, the texture budget by GPU
memory, NRC scene bounds, SHaRC thin-opaque primary queries, environment light sampling in volumetrics.

| English | zh-CN | Notes |
|---|---|---|
| importance (sparse rendering) | 重要性 | Importance mode: 重要性模式; signal importance: 信号重要性; combo Uniform / Importance: 均匀 / 重要性 |
| lean pass / lean GBuffer / lean block | 精简阶段 / 精简 GBuffer / 精简块 | GBuffer kept as the English writes it |
| guide (RR's guide buffers) | 引导数据 | guide depth: 引导深度; Transmission Guide: 透射引导 |
| temporal variance (map) / temporal residual | 时域方差（图） / 时域残差 | |
| variance / standard deviation / statistics | 方差 / 标准差 / 统计量 | Std Dev in labels: 标准差 |
| history age / age boost | 历史帧龄 / 帧龄增强 | as reservoir age: 帧龄 |
| boost (n.) | 增强 | |
| reveal / revealed / reveal estimate | 显露 / 新显露的 / 显露估计 | disocclusion stays 去遮挡 |
| settle / settled / settle fade | 趋稳 / 稳定的 / 稳定渐弱 | Settle Factor: 稳定系数; Shift Settle Frames: 偏移稳定帧数 |
| surprise (change far beyond the variance) | 突变 | Propagate Surprises: 传播突变 |
| back-off / step back (the fade) | 回退 | |
| hold (thin geometry hold) | 保持 | Hold Frames: 保持帧数 |
| thin geometry / thin feature / thin occluder | 细小几何体 / 细小特征 / 细小遮挡物 | thin on screen; the thin-opaque material stays 薄不透明 |
| aliasing (visual) | 走样 | resource aliasing stays 别名 |
| tap (blur or history sample) | 采样点 | texel tap stays 纹素读取 |
| successive differences | 连续差分 | Difference Lag Frames: 差分间隔帧数 |
| snapshot | 快照 | |
| noiseless content | 无噪内容 | Discount Noiseless Content: 无噪内容降权 |
| layer (particles, portal rings in front of the primary surface) | 覆盖层 | a config layer stays 层 |
| share / spill / cap | 占比 / 溢出 / 上限 | |
| post-RR (image) | RR 后（图像） | |
| lightness (CIE L*) / illuminance | 明度 / 照度 | luminance stays 亮度 |
| full (the value at which a term reaches its weight) | 满权重 | Full Visible Contrast (L*): 满权重可见对比度 (L*) |
| -aware | 感知 | Depth-Aware Smoothing: 深度感知平滑 |
| step (in depth, density or lighting) | 阶跃 | Min Step Density: 最小阶跃密度 |
| crease / bevel / groove | 折痕 / 倒角 / 凹槽 | |
| a neighbour's say (in a term) | 权重 | |
| refractor | 折射体 | PSR Refractor Weight: PSR 折射体权重 |
| emitter (light-emitting surface) | 自发光体 | particle emitters stay 发射器 |
| misregistration | 配准偏差 | |
| reduce (GPU reduction) / readback | 归约 / 回读 | |
| rescale | 重新缩放 | |
| fence / bars / fence mesh / thin wire | 栅栏 / 栏杆 / 铁丝网 / 细线（电线） | |
| static BLAS | 静态 BLAS | |
| compaction / uncompacted | 压缩 / 未压缩 | BLAS compaction and sparse rendering's compacted storage |
| admit / admission (BLAS build budget) | 放行 | Last admission: 上次放行 |
| build scratch | 构建暂存区 | |
| stutter | 卡顿 | |
| NOT ENOUGH VIDEO MEMORY (toast) | 显存不足 | |
| scene pivot / half extent / recenter | 场景中心点 / 半尺寸 / 重新居中 | NRC scene bounds |
| wrap positions / alias onto each other | 环绕 / 相互混叠 | |
| (cache) query / primary query | 查询 / 主查询 | |
| cell filter / Spatiotemporal | 单元滤波 / 时空 | |
| (light) transport | 光传输 | thin-opaque transport: 薄不透明光传输 |
| environment light / dome light | 环境光 / 穹顶光源 | Uniform Upper Hemisphere / Uniform Sphere: 均匀上半球 / 均匀球面 |
| stream (a candidate into ReSTIR's sampling) | 流式加入 | |
| texture-coordinate bounds / UV bounds | 纹理坐标边界 / UV 边界 | UV Bounds Looping: UV 边界循环 |
| texture atlas / trim sheet | 纹理图集 / 装饰条贴图 | |
| first hit | 首次命中 | |
| base reflectivity (F0) | 基础反射率 | |
| (deg) in a label | （度） | as earlier labels |
| "Debug." opening a description | 调试选项。 | |
| log keys and Vulkan debug names the menus never show | kept verbatim | the render-target census keys (bindDS, readbackDst, ...), resource names (primary coverage, ...), Remix API texture names |
