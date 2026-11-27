# Japanese (ja) glossary for the RTX Remix menus

## Style

- Labels, buttons, headers and combo entries: short noun phrases (体言止め).
  - "Enable X" (checkbox or button) -> 「X を有効化」; "Disable X" -> 「X を無効化」
  - "Show X" -> 「X を表示」; "Use X" -> 「X を使用」; "X Mode" -> 「X モード」
  - States: Enabled -> 有効, Disabled -> 無効, On -> オン, Off -> オフ
- Tooltips, descriptions and messages: です/ます調, full sentences, 、 and 。
  - "Enables X" -> 「X を有効にします。」; "Whether X" -> 「X するかどうか」
- A half-width space between Japanese text and an adjacent Latin word, identifier or number
  (「DLSS を有効化」, 「最大 8 個」), but not next to Japanese punctuation 、。「」.
- Punctuation that mirrors the English structure stays half-width: `( )`, `:`, `...`, `->`, `[ ]`,
  `/`, `%`, `~`, `<=`, `>=`. No full-width spaces, no full-width letters or digits.
- English double quotes around a UI name or term -> 「」; quotes around a literal value, file name or
  code stay `"..."` (or backticks if the English uses them).
- Kept in English: option names (`rtx.*`, `dxvk.*`), file names, env vars, backticked text, key
  names (Alt+X, Ctrl, Shift), numbers and units, and the product or technique names in the brief
  (RTX, Remix, DLSS, DLSS-RR, DLSS-FG, DLAA, NRD, ReBLUR, ReLAX, ReSTIR GI, RTXDI, NRC, SHaRC, NEE,
  XeSS, FSR, TAA-U, NIS, Reflex, USD, HDR, ACES, AgX, OMM, PSR, PSTR, GI, IBL, SSS, LOD, BLAS, TLAS,
  VRAM, GPU, CPU, Vulkan, D3D9, ImGui, Numos, Garry's Mod (GMod), Nsight, RTX Remix Toolkit).
- Identifiers shown as values (`D3DFOG_EXP`, `AutoExposure_Histogram`, enum names) stay as they are.

## Terms

| English | Japanese |
|---|---|
| render / rendering | レンダリング |
| renderer | レンダラー |
| render resolution | レンダリング解像度 |
| path tracing / path tracer | パストレーシング / パストレーサー |
| ray tracing / ray | レイトレーシング / レイ |
| denoiser / denoising / denoise | デノイザー / ノイズ除去 / ノイズを除去する |
| noise | ノイズ |
| texture | テクスチャ |
| material | マテリアル |
| shader | シェーダー |
| upscaler / upscaling | アップスケーラー / アップスケーリング |
| super resolution (DLSS SR) | 超解像 |
| frame generation | フレーム生成 |
| Ray Reconstruction | レイ再構成 (NVIDIA Japan's term; "DLSS-RR"/"RR" stay) |
| preset | プリセット |
| settings / options | 設定 / オプション |
| layer / config layer | レイヤー / 設定レイヤー |
| capture | キャプチャ |
| replacement / replacement assets | 置き換え / 置き換えアセット |
| enhancement(s) (Remix mod content) | 強化 / 強化アセット (Enhanced Assets -> 強化アセット) |
| detail enhancement (image filter) | ディテール強調 |
| mod | MOD |
| asset | アセット |
| light (object) / light source | ライト / 光源 |
| lighting | ライティング |
| emissive / emission | エミッシブ / 発光 |
| volumetrics / volumetric | ボリューメトリック |
| volume | ボリューム |
| fog | フォグ |
| exposure / auto exposure | 露出 / 自動露出 |
| tone mapping / tonemapper | トーンマッピング / トーンマッパー |
| bloom | ブルーム |
| culling / anti-culling | カリング / アンチカリング |
| hash | ハッシュ |
| enable / disable | 有効化 (有効にする) / 無効化 (無効にする) |
| enabled / disabled | 有効 / 無効 |
| reset | リセット |
| save / load / reload | 保存 / 読み込み / 再読み込み |
| apply / cancel / close | 適用 / キャンセル / 閉じる |
| restore / revert | 復元 / 元に戻す |
| clear / delete / remove / add | クリア / 削除 / 削除 / 追加 |
| default | デフォルト |
| custom | カスタム |
| auto / automatic | 自動 |
| none | なし |
| Low / Medium / High / Ultra | 低 / 中 / 高 / ウルトラ |
| quality / performance / balanced | 品質 / パフォーマンス / バランス |
| Ultra Performance | ウルトラパフォーマンス |
| native | ネイティブ |
| resolution | 解像度 |
| frame / frame rate | フレーム / フレームレート |
| latency | 遅延 |
| VSync | 垂直同期 |
| graphics | グラフィックス |
| User Graphics Settings | ユーザーグラフィックス設定 |
| Developer Menu | 開発者メニュー |
| advanced / general | 詳細 / 全般 |
| debug / debug view | デバッグ / デバッグビュー |
| visualize / visualization | 可視化 |
| statistics / profiler | 統計 / プロファイラー |
| memory / budget / cache | メモリ / バジェット / キャッシュ |
| streaming / compression | ストリーミング / 圧縮 |
| geometry / mesh / instance | ジオメトリ / メッシュ / インスタンス |
| vertex / normal / tangent | 頂点 / 法線 / 接線 |
| normal map / height map | ノーマルマップ / ハイトマップ |
| albedo / roughness / metallic | アルベド / ラフネス / メタリック |
| opacity / transparency | 不透明度 / 透明度 |
| translucent / transparent | 半透明 / 透明 |
| anisotropy | 異方性 |
| subsurface (scattering) | サブサーフェス (スキャタリング) |
| displacement | ディスプレイスメント |
| decal / portal | デカール / ポータル |
| terrain / bake | 地形 / ベイク |
| sky / skybox / atmosphere | スカイ / スカイボックス / 大気 |
| sun / moon / cloud | 太陽 / 月 / 雲 |
| weather / rain / snow / wind | 天候 / 雨 / 雪 / 風 |
| particle | パーティクル |
| camera / view model | カメラ / ビューモデル |
| direct / indirect | 直接 / 間接 |
| diffuse / specular | ディフューズ / スペキュラー |
| reflection / refraction | 反射 / 屈折 |
| shadow | 影 (シャドウレイ, シャドウマップ in compounds) |
| caustics | コースティクス |
| global illumination | グローバルイルミネーション (GI) |
| sample / samples per pixel | サンプル / ピクセルあたりのサンプル数 |
| bounce | バウンス |
| temporal / spatial | テンポラル / 空間 |
| accumulation / history | 蓄積 / 履歴 |
| motion vectors / jitter | モーションベクトル / ジッター |
| sharpness / sharpening | シャープネス / シャープ化 |
| threshold | しきい値 |
| intensity / strength | 強度 / 強さ |
| radiance / irradiance | 放射輝度 / 放射照度 |
| luminance / brightness | 輝度 / 明るさ |
| scale / bias / offset | スケール / バイアス / オフセット |
| radius / distance / falloff | 半径 / 距離 / 減衰 |
| clamp | クランプ |
| mip / mipmap | ミップ / ミップマップ |
| override | オーバーライド |
| fallback | フォールバック |
| toggle | 切り替え |
| show / hide | 表示 / 非表示 |
| select / selection / highlight | 選択 / 選択 / ハイライト |
| ignore | 無視 |
| warning / error | 警告 / エラー |
| restart | 再起動 |
| experimental / deprecated | 実験的 / 非推奨 |
| supported / unsupported | 対応 / 非対応 |
| runtime / bridge | ランタイム / ブリッジ |
| stage / prim (USD) | ステージ / プリム |
| hotkey | ホットキー |
| window / tab / overlay | ウィンドウ / タブ / オーバーレイ |
| Workshop | ワークショップ |

## Decisions made while translating (applied in every batch)

| English | Japanese | Note |
|---|---|---|
| Quality (as an upscaler mode: DLSS/XeSS/NIS/TAA-U) | クオリティ | pairs with バランス / パフォーマンス; "quality" as a noun stays 品質 |
| Ultra Quality / Ultra Performance | ウルトラクオリティ / ウルトラパフォーマンス | |
| Enhancements (tab, header) / Reload Enhancements | 強化アセット / 強化アセットを再読み込み | |
| Enhanced Materials / Meshes / Lights | 強化マテリアル / 強化メッシュ / 強化ライト | |
| X Enabled (checkbox label) | X 有効 | "Enable X" stays X を有効化 |
| present / presentation (swapchain) | Present | kept as the API term |
| interactions (resolver) | 相互作用 | |
| resolve / resolver | リゾルブ / リゾルバー | |
| aerial perspective | 空気遠近法 | |
| froxel / in-scatter / extinction | フロクセル / インスキャッタ / 消散 | |
| silver lining | シルバーライニング | |
| view distance | 描画距離 | |
| Debug Knob | デバッグ用つまみ | |
| Game Setup / Dev Settings / About | ゲームのセットアップ / 開発者設定 / 情報 | developer menu tabs |
| texture categories ("... (optional)") | 〜テクスチャ (任意) | e.g. Add Light to Textures (optional) -> ライトを追加するテクスチャ (任意) |
| Uncategorized | 未分類 | |
| precipitation | 降水 | |
| Weather Preset Editor | 天候プリセットエディター | |
| deg (unit in labels) | 度 | |

Kept in English on purpose: render-pass and enum identifiers (FrameBegin, D3DFOG_EXP, VK_IMAGE_TYPE_2D,
DownScaledExtent, ViewModel, ...), the weather preset keys shown in the combo and status line (clear,
partlyCloudy, thunderstorm, ...), config values True / False, the AgX looks Golden / Punchy, the technique
names RTX Neural Radiance Cache, Spatially Hashed Radiance Cache, Weighted Blended OIT, Quadtree POM,
Raymarched POM. Labels that are still built at run time and not in the catalogue (Sky Ambient Fill,
Underside Shading, Sun Shadow (Near), Transmittance Distance, the weather editor groups such as
Precipitation) stay English where a tooltip quotes them. Backticked text stays as written; where it names a
translated button or category, the Japanese label follows in parentheses (ids 10, 2360-2363).

## Display names and identifiers (2026-10-30)

Weather preset names are translated in menus and status lines. The internal keys and exported
configuration values (clear, partlyCloudy, etc.) remain unchanged. Full radiance-cache labels
are localized; NRC and SHaRC remain the technical abbreviations.

## Settled for the upstream merge's texts (2026-11-15)

| English | Japanese |
|---|---|
| water simulation | 水のシミュレーション |
| sludge | スラッジ (Sludge Texture (optional) -> スラッジテクスチャ (任意)) |
| ripple / wave | さざ波 / 波 |
| wind waves / swell / gust | 風浪 / うねり / 突風 |
| droplet rings | 水滴の波紋 |
| slope, steepness (of waves) | 傾斜 |
| disturbance (of the water) | (水面の) 乱れ |
| dissolve / ramp | ディゾルブ / グラデーション |
| limbal ring | リンバルリング |
| colour inversion / negative | 色反転 / ネガ |
| reservoir | リザーバー |
| candidates (neighbour search) | 候補 (labels: 候補数) |
| spawn distribution; By Triangle / By Surface Area | 生成の分布; 三角形ごと / 表面積に比例 |

## NUMOS Enhanced sky menu

| English | ja |
|---|---|
| cirrus | 巻雲 |
| altostratus | 高層雲 |
| cloud billow | 雲のこぶ |
| sun shafts | 太陽光の筋 |
| motion vectors | モーションベクトル |
| optical depth | 光学的厚さ |
| preset transition | 天候の遷移 |
| moon disc | 月の円盤 |
