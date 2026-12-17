# zh-TW glossary (Traditional Chinese, Taiwan)

Taiwan terms throughout (not mainland ones): 檔案, 記憶體, 效能, 品質, 支援, 資訊, 顯示卡, 程式, 資料,
物件, 預設值, 自訂, 進階, 介面, 視窗, 選單, 螢幕, 網路, 硬體, 軟體, 驅動程式, 快取, 雜湊.

## Style

- Labels, buttons, combo entries: short noun or verb phrases, no sentence-final 。.
- Tooltips and descriptions: full sentences ending in 。; full-width punctuation in Chinese text
  (，。：；！？、「」（）).
- Parentheses: full-width （） when the content has Chinese, half-width ( ) when it is only Latin
  letters, numbers or units, e.g. `(ms)`, `(DLSS)`.
- A trailing colon of a label becomes the full-width colon `：` after Chinese text and stays `:` after
  Latin text or numbers. A trailing `...` stays `...`.
- Quoted UI names and values use 「」; text in backticks and option names stay exactly as written.
- One half-width space between Chinese and Latin words or numbers: 啟用 DLSS、2 次反彈、10 ms.
- No emoji, arrows or math symbols the English does not use; write `->`, `<=`, `>=`, `~`.

## Kept in English

Option and file names (`rtx.*`, `dxvk.*`, `rtx.conf`, `user.conf`, `mod.usda`, `*.dll`), env
variables, key names (Alt+X, Ctrl, Shift), numbers and units (ms, px, MB, GB, fps, %, m, cm, km, K,
EV, nits), product and technique names: RTX, Remix, NVIDIA, DLSS, DLSS-RR, DLSS-FG, DLAA, NRD,
ReBLUR, ReLAX, ReSTIR, ReSTIR GI, RTXDI, NRC, SHaRC, NEE, XeSS, FSR, TAA, TAA-U, NIS, Reflex, USD,
HDR, SDR, ACES, AgX, OMM, PSR, PSTR, GI, IBL, SSS, LOD, BLAS, TLAS, VRAM, GPU, CPU, Vulkan, D3D9,
Garry's Mod, ImGui, Numos, Bridge, mip, froxel, prim, spp, EV100, LUT, AABB, UI, alpha, G-buffer.

## Terms

| English | zh-TW |
|---|---|
| render / rendering | 渲染 |
| renderer | 渲染器 |
| path tracing / path tracer | 路徑追蹤 / 路徑追蹤器 |
| ray tracing | 光線追蹤 |
| ray | 光線 |
| denoiser / denoising | 降噪器 / 降噪 |
| noise / noisy | 雜訊 / 雜訊多 |
| texture | 紋理 |
| material | 材質 |
| shader | 著色器 |
| upscaler / upscaling | 升頻器 / 升頻 |
| Super Resolution (DLSS) | 超解析度 |
| Ray Reconstruction | 光線重建 |
| frame generation | 畫格生成 |
| frame / frame rate / frame time | 畫格 / 畫格率 / 畫格時間 |
| resolution | 解析度 |
| preset | 預設 |
| default (noun) / by default | 預設值 / 預設為 |
| default (adjective) | 預設 |
| custom | 自訂 |
| settings / setting | 設定 |
| option | 選項 |
| configuration / config file | 組態 / 設定檔 |
| config layer | 設定層 |
| layer (USD, mod) | 圖層 |
| enable / disable | 啟用 / 停用 |
| enabled / disabled (state) | 已啟用 / 已停用 |
| on / off (values) | 開啟 / 關閉 |
| toggle | 切換 |
| reset | 重設 |
| save / load | 儲存 / 載入 |
| reload / refresh | 重新載入 / 重新整理 |
| apply | 套用 |
| clear | 清除 |
| export / import | 匯出 / 匯入 |
| capture (noun / verb) | 擷取 |
| screenshot | 螢幕擷圖 |
| replacement / replace | 替換 |
| enhancement(s) | 強化 / 強化內容 |
| mod | 模組 |
| asset | 資產 |
| light (source) | 光源 |
| lighting | 照明 |
| emissive | 自發光 |
| volumetrics / volumetric | 體積效果 / 體積 |
| volumetric lighting / fog | 體積光 / 體積霧 |
| fog | 霧 |
| exposure / auto exposure | 曝光 / 自動曝光 |
| tone mapping / tonemapper | 色調對應 / 色調對應器 |
| bloom | 光暈 |
| post-processing | 後製處理 |
| anti-culling / culling | 反剔除 / 剔除 |
| hash | 雜湊 |
| category | 類別 |
| debug / debug view | 偵錯 / 偵錯檢視 |
| view | 檢視 |
| visualize / visualization | 視覺化 |
| overlay | 覆疊 |
| camera | 攝影機 |
| view model (first-person) | 視角模型 |
| player model | 玩家模型 |
| sky / skybox | 天空 / 天空盒 |
| atmosphere | 大氣 |
| weather | 天氣 |
| particle | 粒子 |
| decal | 貼花 |
| terrain | 地形 |
| lightmap | 光照貼圖 |
| normal map | 法線貼圖 |
| mesh / geometry / vertex | 網格 / 幾何 / 頂點 |
| instance | 實例 |
| object | 物件 |
| draw call | 繪製呼叫 |
| primitive | 圖元 |
| rasterization | 點陣化 |
| sample / sampling | 取樣 |
| bounce | 反彈 |
| reservoir | 儲存池 |
| resampling | 重新取樣 |
| temporal / spatial | 時域 / 空間 |
| accumulation | 累積 |
| history | 歷史 |
| cache | 快取 |
| radiance / irradiance | 輻射亮度（輻射，複合詞中） / 輻照度 |
| direct / indirect | 直接 / 間接 |
| global illumination | 全域照明 |
| specular / diffuse | 鏡面 / 漫反射 |
| reflection / refraction | 反射 / 折射 |
| shadow | 陰影 |
| occlusion | 遮蔽 |
| opacity / opaque | 不透明度 / 不透明 |
| translucent / transparent | 半透明 / 透明 |
| subsurface scattering | 次表面散射 |
| roughness / metallic / albedo | 粗糙度 / 金屬度 / 反照率 |
| anisotropy / anisotropic | 非等向性 |
| displacement / height map | 位移 / 高度圖 |
| luminance / brightness | 亮度 |
| contrast / saturation | 對比 / 飽和度 |
| intensity | 強度 |
| threshold | 臨界值 |
| bias / offset | 偏差 / 偏移 |
| scale | 縮放 / 比例 |
| clamp | 限制 |
| anti-aliasing / aliasing | 反鋸齒 / 鋸齒 |
| sharpening / sharpness | 銳化 / 銳利度 |
| motion vector | 動態向量 |
| motion blur / depth of field | 動態模糊 / 景深 |
| ghosting / flickering / artifact | 殘影 / 閃爍 / 瑕疵 |
| firefly (bright noise) | 亮點 |
| dithering | 混色 |
| vignette / film grain / chromatic aberration | 暈影 / 底片顆粒 / 色像差 |
| latency / low latency | 延遲 / 低延遲 |
| Reflex On + Boost | 開啟 + 加速 |
| VSync | 垂直同步 |
| memory / VRAM budget | 記憶體 / VRAM 預算 |
| texture streaming | 紋理串流 |
| performance / quality / balanced | 效能 / 品質 / 平衡 |
| Low / Medium / High / Ultra | 低 / 中 / 高 / 極高 |
| Very Low / Very High | 極低 / 非常高 |
| None / Auto | 無 / 自動 |
| advanced / basic | 進階 / 基本 |
| developer / user | 開發者 / 使用者 |
| runtime (Remix) | 執行階段 |
| buffer / render target | 緩衝區 / 渲染目標 |
| swapchain / present | 交換鏈 / 呈現 |
| override | 覆寫 |
| fallback | 備用 |
| legacy | 舊版 |
| experimental | 實驗性 |
| hotkey / shortcut | 快速鍵 |
| window / menu / tab / button | 視窗 / 選單 / 分頁 / 按鈕 |
| file / folder / path | 檔案 / 資料夾 / 路徑 |
| driver / hardware | 驅動程式 / 硬體 |
| graphics card | 顯示卡 |
| statistics | 統計資料 |
| profiler / profiling | 效能分析工具 / 效能分析 |
| log | 記錄 |
| warning / error | 警告 / 錯誤 |
| iteration | 迭代 |
| probability | 機率 |
| coordinate / world space / screen space | 座標 / 世界空間 / 螢幕空間 |
| portal | 傳送門 |
| voxel | 體素 |
| billboard / sprite | 公告板 / 精靈圖 |
| bone / skinning | 骨骼 / 蒙皮 |
| bounding box | 邊界框 |
| wireframe | 線框 |
| grid | 格線 |
| selection / select | 選取 |
| highlight | 標示 |
| stochastic | 隨機 |
| baked / bake | 烘焙 |
| stage (USD) | stage（保留英文） |
| color | 色彩 |
| video memory (vidmem) | 顯示記憶體 |
| graph (Remix Logic) | 節點圖 |
| resource aliasing | 別名 |
| pass (render pass) | 階段 |
| lobe (BSDF) | 波瓣 |
| halo | 光環 |
| aerial perspective | 空氣透視 |
| haze | 霧氣 |
| froxel / slice | froxel / 切片 |
| march / raymarch | 步進 / 光線步進 |
| Russian roulette | 俄羅斯輪盤 |
| interaction (surface) | 交互 |
| shadow terminator | 明暗交界 |
| diffusion profile | 擴散設定檔 |
| sampler feedback | 取樣器回饋 |
| Enhancements (tab) / enhanced assets | 強化內容 / 強化資產 |

## Names left in English

Texture category names and the atmosphere/volumetrics labels came in batch 16 (e.g. 地形紋理,
為紋理加入光源（選用）, 未分類, 底部變暗, 夜空亮度, 每分鐘雷擊次數, 透射率色彩); tooltips quote
them by these translations. Labels that are still not extracted (the weather preset editor's field
table, e.g. Underside Shading) and names that are no menu label (Sun Shadow (Near), Surface
Contrast, Transmittance Distance) stay English in 「」. GPU-override values True/False stay
English: they are config values, the displayed labels are On/Off. Pass, enum and Vulkan identifiers in debug lists (FrameBegin, VK_IMAGE_TYPE_2D, D3DFOG_EXP)
stay unchanged. Text in backticks stays; when it names a translated button, the Chinese label
follows in （）. Weather preset ids in the Target Preset combo (clear, partlyCloudy, ...) stay
English: the code passes the combo strings to setTargetPreset() and they are the
rtx.weather.preset.<name> keys. Labels drawn through dragFloatWithWeatherOverride (Night Sky
Brightness, Bottom Darkening, Sky Ambient Fill, ...) are not in remix.pot, so tooltips quote them in
English.

## Display names and identifiers (2026-10-30)

Weather preset names are translated in menus and status lines. The internal keys and exported
configuration values (clear, partlyCloudy, etc.) remain unchanged. Full radiance-cache labels
are localized; NRC and SHaRC remain the technical abbreviations.

## Settled for the upstream merge's texts (2026-11-15)

| English | zh-TW |
|---|---|
| water simulation | 水面模擬 |
| sludge | 汙泥 |
| ripple / wave (simulated) | 漣漪 / 波浪 |
| wind waves / swell / gust | 風浪 / 湧浪 / 陣風 |
| droplet rings | 水滴環紋 |
| slope, steepness (of waves) | 陡度 |
| disturbance (of the water) | 擾動 |
| tile (a texture's) | 拼貼 |
| dissolve / ramp | 溶解 / 漸層 |
| limbal ring | 角膜緣環 |
| colour inversion / negative | 色彩反轉 / 負片 |
| neighbour (search), candidates | 鄰近, 候選數 (labels) / 候選項 (sentences) |
| spawn distribution; By Triangle / By Surface Area | 生成分佈；依三角形 / 依表面積 |

## NUMOS Enhanced sky menu

| English | zh-TW |
|---|---|
| cirrus | 卷雲 |
| altostratus | 高層雲 |
| cloud billow | 雲團起伏 |
| sun shafts | 太陽光束 |
| motion vectors | 動態向量 |
| optical depth | 光學厚度 |
| preset transition | 天氣過渡 |
| moon disc | 月面 |

## Settled for the upstream merge's texts (2026-12-17)

Sparse rendering's Importance mode, the BLAS build budget and static BLASes, texture budgets, SHaRC and NRC
thin-opaque queries. Option descriptions of Importance mode start with 重要性模式：(the mode's combo entries are
均勻 and 重要性; descriptions name them 均勻模式 / 重要性模式 and write `Uniform (1)` as 均勻 (1)).

| English | zh-TW |
|---|---|
| sparse rendering; sampling rate / sample rate; per-pixel | 稀疏渲染；取樣率；逐像素 |
| active pixel / active frame; inactive | 作用中像素 / 作用中畫格；非作用中 |
| importance; signal importance; Importance mode | 重要性；訊號重要性；重要性模式 |
| map (importance, temporal variance, shadow edge map) | 圖（重要性圖、時域變異數圖、陰影邊緣圖） |
| temporal variance / temporal residual / standard deviation | 時域變異數 / 時域殘差 / 標準差 |
| term (of the importance); boost | 項；增益 |
| reveal / revealed; reveal estimate | 顯露 / 顯露的；顯露估計 |
| history age; age boost | 歷史年齡；年齡增益 |
| lean pass / lean GBuffer / lean blocks; full GBuffer | 精簡階段 / 精簡 GBuffer / 精簡區塊；完整 GBuffer |
| guide(s) of Ray Reconstruction; guide depth | 引導資料；引導深度（Transmission Guide = 透射引導） |
| post-RR (image, luminance) | RR 後（影像、亮度） |
| shadow edge | 陰影邊緣 |
| thin geometry / thin feature / thin occluder | 細薄幾何 / 細薄特徵 / 細薄遮擋物 |
| hold / held signal; hold frames | 保持 / 保持訊號；保持畫格數 |
| settle; settle fade; steps (the fade) back | 穩定；穩定淡出；（讓淡出）倒退 |
| surprise / back-off (of the settle fade) | 突變 / 退回 |
| snapshot; successive differences; moving average | 快照；連續差分；移動平均 |
| noiseless content; discount (noiseless content) | 無雜訊內容；折減 |
| spill / cap | 溢出 / 上限 |
| layer (particles, portal rings in front of a surface) | 圖層 |
| share (of a signal); share (of the budget) | 比例；份額 |
| lightness (CIE L*) / illuminance | 明度 / 照度（luminance 仍為亮度） |
| tap (filter or history tap) | 取樣點 |
| step (in depth, density or lighting) | 落差 |
| crease / bevel / groove | 折痕 / 倒角 / 凹槽 |
| fence / bars / thin wire | 柵欄 / 欄杆 / 細線 |
| grazing angle / oblique angle; sliver | 掠射角 / 斜角；細條 |
| emitter (emissive surface); refractor | 自發光體；折射體 |
| misregistration | 對位誤差 |
| smear / re-sharpen (Ray Reconstruction) | 拖影 / 重新銳化 |
| half-life; rounded up | 半衰期；無條件進位 |
| separable Gaussian blur | 可分離高斯模糊 |
| reduce (GPU reduction); readback; stall | 歸約；回讀；停頓 |
| gate (aliasing variance gate); reach | 閘門；範圍 |
| linear view Z | 線性檢視 Z |
| compaction / compactly / uncompacted (BLAS, compacted pixel storage) | 壓縮 / 緊湊 / 未壓縮 |
| admit / admission (BLAS build budget) | 放行 |
| build scratch | 建置用的暫存空間 |
| stutter | 卡頓 |
| camera cut (short labels) | 切換鏡頭（句子中為攝影機切換鏡頭） |
| texture-coordinate bounds / UV bounds; UV bounds looping | 紋理座標邊界 / UV 邊界；UV 邊界循環 |
| texture atlas / trim sheet | 紋理圖集 / 修邊紋理 |
| primary view; thin-opaque transport | 主要檢視；薄不透明光傳輸 |
| cell (SHaRC cache cell); cell filter; Spatiotemporal | 格子；格子過濾；時空 |
| scene-bounds half extent; scene pivot; recenter; wrap (positions) | 場景邊界半邊長；場景軸心點；重新置中；環繞 |
| environment light sampling; dome light; upper hemisphere / sphere | 環境光取樣；穹頂光源；上半球 / 球面 |
| base reflectivity; normal incidence | 基礎反射率；垂直入射 |
| outdated driver; not enough video memory | 驅動程式過舊；顯示記憶體不足 |
| colours in debug view legends: orange, teal, pink, brown, cyan, mid grey | 橘色、藍綠色、粉紅色、棕色、青色、中灰色 |

Kept as they are: the render target use names of the `[GameRT]` log (`bindRT`, `readbackDst`, `vkImage`, `preview`,
...) and the debug names of GPU images (`primary world position raw`, `view distance foreground`,
`Remix API octahedral normal`, ...). They are identifiers and resource names, not menu text.
