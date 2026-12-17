# Korean (ko) glossary for the RTX Remix menus

Style: tooltips and messages are full sentences in 합니다체 (…합니다, …됩니다; instructions to the
reader as …하십시오). Labels, buttons, headers and combo entries are noun phrases (e.g. "Enable Bloom" -> "블룸 활성화",
"Show Lights" -> "조명 표시"). No trailing period on labels. Korean particles after Latin words or
numbers follow the pronunciation (DLSS를, Remix를, GPU가, rtx.conf를, 1로, 0으로).

Kept as written (never translated): rtx.* / dxvk.* option names, file names, environment variables,
anything in backticks, key names (Alt+X, Ctrl, Shift), numbers and units, and product or technique
names: RTX, Remix, NVIDIA, DLSS, DLSS-RR, DLSS-FG, DLAA, NRD, ReBLUR, ReLAX, ReSTIR, ReSTIR GI, RTXDI,
NRC, SHaRC, NEE, XeSS, FSR, TAA, TAA-U, NIS, Reflex, USD, HDR, SDR, ACES, AgX, OMM, PSR, PSTR, GI,
IBL, SSS, LOD, BLAS, TLAS, VRAM, GPU, CPU, Vulkan, D3D9, Garry's Mod, ImGui, Numos, UI, HUD, API.
Code values such as true / false stay English ("true로 설정하면").

Punctuation: ASCII only, as in the English (`->`, `<=`, `>=`, `~`, `...`); no arrows, no CJK brackets.

## Core terms

| English | Korean |
|---|---|
| render, rendering | 렌더링 (render pass: 렌더 패스; render resolution: 렌더링 해상도; render target: 렌더 타깃) |
| path tracing / path tracer | 패스 트레이싱 / 패스 트레이서 |
| ray tracing, raytracing | 레이 트레이싱 |
| ray | 광선 (ray portal: 레이 포털) |
| denoiser / denoising | 디노이저 / 디노이징 |
| noise / noisy | 노이즈 / 노이즈가 많은 |
| texture | 텍스처 |
| material | 머티리얼 |
| shader | 셰이더 |
| upscaler / upscaling | 업스케일러 / 업스케일링 |
| frame generation | 프레임 생성 |
| Ray Reconstruction | Ray Reconstruction (as NVIDIA's Korean UI keeps it) |
| preset | 프리셋 |
| layer (config layer) | 레이어 (설정 레이어) |
| capture (USD capture) | 캡처 |
| replacement (assets) | 교체 (교체 에셋, 교체 머티리얼) |
| enhancement / enhanced assets | 향상 / 향상된 에셋 |
| mod | 모드 (mod.usda kept) |
| mode | 모드 |
| asset | 에셋 |
| light (object), lights | 조명 (sphere light: 구체 조명, rect light: 사각형 조명, disk light: 원판 조명, cylinder light: 원통 조명, distant light: 원거리 조명, dome light: 돔 조명) |
| light source | 광원 |
| lighting | 조명 |
| emissive / emission | 이미시브 / 방출 |
| volumetrics / volumetric | 볼류메트릭 |
| fog | 안개 |
| exposure / auto exposure | 노출 / 자동 노출 |
| tone mapping / tonemapper | 톤 매핑 / 톤 매퍼 |
| bloom | 블룸 |
| anti-culling / culling | 안티 컬링 / 컬링 |
| hash | 해시 |
| enable / enabled (state) | 활성화 / 활성화됨 ("When enabled, ..." -> "활성화하면 ...") |
| disable / disabled (state) | 비활성화 / 비활성화됨 |
| reset | 초기화 ("Reset to default" -> "기본값으로 초기화") |
| save | 저장 |
| load (button) / load (technical) | 불러오기 / 로드 |
| apply | 적용 |
| settings / options / option | 설정 / 옵션 / 옵션 |
| config / config file | 설정 / 설정 파일 |
| default | 기본값 |
| custom | 사용자 지정 |
| advanced | 고급 |
| debug | 디버그 |
| developer menu | 개발자 메뉴 |
| User Graphics Settings | 사용자 그래픽 설정 |
| quality / performance | 품질 / 성능 |
| resolution | 해상도 |
| sample / samples per pixel | 샘플 / 픽셀당 샘플 수 |
| bounce | 바운스 |
| direct / indirect lighting | 직접 조명 / 간접 조명 |
| global illumination | 전역 조명 (GI) |
| reflection / refraction | 반사 / 굴절 |
| translucent / transparent / opacity | 반투명 / 투명 / 불투명도 |
| albedo / roughness / metallic | 알베도 / 거칠기 / 금속성 |
| normal (map) | 노멀 (노멀 맵) |
| height map / displacement | 높이 맵 / 디스플레이스먼트 |
| subsurface scattering | 표면 하 산란 (SSS) |
| particle | 파티클 |
| sky / skybox / atmosphere | 하늘 / 스카이박스 / 대기 |
| weather | 날씨 |
| geometry / mesh / instance | 지오메트리 / 메시 / 인스턴스 |
| draw call / vertex | 드로우 콜 / 버텍스 |
| decal / terrain | 데칼 / 지형 |
| shadow | 그림자 |
| temporal / spatial | 시간적 / 공간적 |
| accumulation | 누적 |
| history | 히스토리 |
| motion vector | 모션 벡터 |
| anti-aliasing | 안티에일리어싱 |
| sharpening / sharpness | 샤프닝 / 선명도 |
| mip / mipmap | 밉 / 밉맵 |
| anisotropic filtering | 이방성 필터링 |
| threshold | 임계값 |
| intensity | 강도 |
| radius | 반경 |
| scale (multiplier) | 배율 |
| bias | 바이어스 |
| falloff / attenuation | 감쇠 |
| budget (VRAM) | 예산 |
| cache / buffer / memory | 캐시 / 버퍼 / 메모리 |
| frame rate / frame time | 프레임 속도 / 프레임 시간 |
| latency / low latency | 지연 시간 / 저지연 |
| V-Sync | 수직 동기화 |
| hot reload | 핫 리로드 |
| export / import | 내보내기 / 가져오기 |
| show / hide | 표시 / 숨기기 |
| window / tab | 창 / 탭 |
| statistics / profiler | 통계 / 프로파일러 |
| warning / error | 경고 / 오류 |

## Terms settled while translating

| English | Korean |
|---|---|
| G-Buffer, GBuffer | G버퍼 |
| view model | 뷰모델 |
| extent (image size) | 치수 / 크기 |
| throughput (path) | 스루풋 |
| crash | 크래시 (collision stays 충돌) |
| aerial perspective | 대기 원근 |
| haze / halo / glow | 연무 / 헤일로 / 광채 |
| froxel / handoff | 프록셀 / 인계 지점 |
| silver lining (clouds) | 은빛 테두리 |
| Rayleigh / Mie | 레일리 / Mie |
| coverage (clouds) | 구름양 |
| strike (lightning) | 낙뢰 |
| artistic / stylistic | 연출용 |
| Remix Logic | Remix Logic (feature name kept) |
| RTX Neural Radiance Cache, Spatially Hashed Radiance Cache | kept in English (technique names) |
| internal pass and enum identifiers (FrameBegin, VK_*, D3DFOG_*) | unchanged |
| texture categories named in other text ('Terrain', 'Uncategorized', 'Add Light to Texture') | 지형, 미분류, 텍스처에 조명 추가 |
| 'Test Strike' button / 'Bottom Darkening' / 'Underside Shading' | 테스트 낙뢰 / 아랫면 어둡게 / 아랫면 음영 |
| fallback light / light shaping | 대체 조명 / 조명 셰이핑 |
| Debug Knob / Debug View | 디버그 조절값 / 디버그 뷰 |
| fork diagnostic (debug-view descriptions) | 포크 진단 기능 |
| noisy / denoised / demodulated (debug views) | 노이즈 있는 / 디노이징된 / 디모듈레이션된 |
| Shadows / Highlights (tonemapper controls) | 섀도 / 하이라이트 |
| Reservoir (ReSTIR) | Reservoir (kept) |
| precipitation / drop (rain) | 강수 / 빗방울 |
| weather presets: clear, partlyCloudy, overcast, hazy, foggy, drizzle, rainstorm, thunderstorm, snow, blizzard, sandstorm, smoggy | 맑음, 구름 조금, 흐림, 연무, 안개, 이슬비, 폭우, 뇌우, 눈, 눈보라, 모래 폭풍, 스모그 |
| texture category "(optional)" suffix | (선택 사항) |
| tabs: Game Setup / Dev Settings / About | 게임 설정 / 개발자 설정 / 정보 |
| True / False as config values | True / False (kept; only On/Off are display labels: 켜기 / 끄기) |
| state words in status lines (off, active) | 꺼짐, 활성 |

## UI values (combo entries)

| English | Korean |
|---|---|
| Off / On | 끄기 / 켜기 (as in NVIDIA's Korean Control Panel) |
| None | 없음 |
| Auto | 자동 |
| Low / Medium / High / Ultra | 낮음 / 중간 / 높음 / 울트라 |
| Very Low / Very High | 매우 낮음 / 매우 높음 |
| Minimum / Maximum | 최소 / 최대 |
| Performance / Balanced / Quality (DLSS modes) | 성능 / 균형 / 품질 |
| Ultra Performance / Ultra Quality | 울트라 성능 / 울트라 품질 |
| Native | 네이티브 |
| Custom | 사용자 지정 |
| Yes / No / OK / Cancel / Close | 예 / 아니요 / 확인 / 취소 / 닫기 |

## Display names and identifiers (2026-10-30)

Weather preset names are translated in menus and status lines. The internal keys and exported
configuration values (clear, partlyCloudy, etc.) remain unchanged. Full radiance-cache labels
are localized; NRC and SHaRC remain the technical abbreviations.

## Settled for the upstream merge's texts (2026-11-15)

| English | Korean |
|---|---|
| water simulation | 물 시뮬레이션 |
| sludge | 슬러지 |
| ripple / wave (the simulation's) | 잔물결 / 물결 (Wave Speed: 물결 속도) |
| wind waves; Wave ... labels of the wind waves | 풍랑; 파도 (Wave Slope: 파도 경사) |
| swell / gust | 너울 / 돌풍 |
| droplet rings | 물방울 파문 |
| slope, steepness (of waves) | 경사 |
| disturbance (of the water) | 교란 |
| dissolve / ramp | 디졸브 / 그라데이션 |
| limbal ring | 윤부 고리 |
| colour inversion / negative | 색 반전 / 네거티브 |
| fallback (candidates) / override (a budget) | 대체 / 재정의 |
| spawn distribution; By Triangle / By Surface Area | 생성 분포; 삼각형 기준 / 표면적 기준 |

## NUMOS Enhanced sky menu

| English | ko |
|---|---|
| cirrus | 권운 |
| altostratus | 고층운 |
| cloud billow | 구름 굴곡 |
| sun shafts | 태양 광선 |
| motion vectors | 모션 벡터 |
| optical depth | 광학 두께 |
| preset transition | 날씨 전환 |
| moon disc | 달 원반 |

## Settled for the upstream merge's texts (2026-12-17)

Sparse rendering's Importance mode, the BLAS build budget, static BLASes, texture-coordinate bounds, environment light
sampling, the NRC scene bounds and the SHaRC primary queries.

| English | Korean |
|---|---|
| Importance (sparse rendering mode), Importance mode / Uniform | 중요도, 중요도 모드 / 균일 |
| signal importance / importance map / term (of the importance) | 신호 중요도 / 중요도 맵 / 항 (temporal variance term: 시간적 분산 항) |
| temporal variance / temporal residual / temporal average | 시간적 분산 / 시간적 잔차 / 시간적 평균 |
| history age, age term / age boost; boost | 히스토리 경과, 경과 항 / 경과 증폭; 증폭 (as Boost Emissives: 이미시브 증폭) |
| reveal estimate / revealed / a reveal | 드러남 추정 / 새로 드러난 / 새로 드러남 |
| lean pass, lean GBuffer, lean blocks / full GBuffer | 경량 패스, 경량 G버퍼, 경량 블록 / 전체 G버퍼 |
| shadow edge | 그림자 경계 |
| settle, settle fade, (fully) settled / quiet (region) | 안정화, 안정화 페이드, (완전히) 안정화된 / 잠잠한 |
| surprise (settle fade) / back-off, step back | 급변 / 후퇴, 한 단계 되돌림 |
| successive differences / snapshot | 연속 차분 / 스냅샷 |
| tap (of a filter or a history read) | 탭 |
| thin geometry / thin feature / unstable thin features | 얇은 지오메트리 / 얇은 형상 / 불안정한 얇은 형상 |
| hold (thin geometry hold), Hold Frames / gate | 유지, 유지 프레임 수 / 게이트 |
| noiseless content / Discount Noiseless Content | 노이즈 없는 콘텐츠 / 노이즈 없는 콘텐츠 차감 |
| share (a proportion) / share of a budget | 비중 / 몫 (a frame's share of the BLAS budget: 할당량) |
| visible surface share / visible contrast | 가시 표면 비중 / 가시 대비 |
| Full (the end of a ramp: Full Visible Contrast, Full Std Dev) | 최대 적용 (최대 적용 가시 대비, 최대 적용 표준 편차) |
| lightness (CIE L*) | 명도 (luminance stays 휘도, illuminance 조도) |
| post-RR image / RR's guides, guide depth | RR 이후 이미지 / RR의 가이드, 가이드 깊이 |
| rescale (importance to sampling rates) | 재조정 |
| refractor / emitter (an emissive surface) | 굴절체 / 이미시브 표면 |
| crease / bevel / groove | 꺾임 / 베벨 / 홈 |
| Spatiotemporal | 시공간적 (Spatial stays 공간적) |
| compaction / uncompacted (BLAS, active pixels) | 압축 / 압축 전 |
| Static BLASes / admission, admitted (BLAS build budget) / build scratch | 정적 BLAS / 허용 / 빌드용 스크래치 메모리 |
| stutter | 끊김 |
| texture-coordinate bounds / UV bounds / UV Bounds Looping | 텍스처 좌표 경계 / UV 경계 / UV 경계 반복 |
| texture atlas / trim sheet / tile (verb) | 텍스처 아틀라스 / 트림 시트 / 타일링 |
| environment light sampling / Uniform Upper Hemisphere / Uniform Sphere | 환경 조명 샘플링 / 균일 상반구 / 균일 구 |
| half extent / recenter / pivot / wrap (positions into bounds) | 절반 크기 / 중심 재설정 / 피벗 / 래핑 |
| primary view (Query SHaRC for Thin Opaque in Primary View) | 1차 시점 |
| thin-opaque transport | 얇은 불투명 광 전달 |
| cell filter / normal incidence | 셀 필터 / 수직 입사 |
| debug-view colours: Cyan, Teal, Magenta, Pink, Purple, Brown, Grey, Orange | 청록, 짙은 청록, 자홍, 분홍, 보라, 갈색, 회색, 주황 |
| GameRT census log keys (bindRT, readbackDst, vkImage, ...) and GPU resource debug names (primary world position raw, Remix API memory texture, ...) | unchanged (the log keys never reach the translator; the memory profiler shows every other resource name in English) |
