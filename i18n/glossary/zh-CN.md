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
