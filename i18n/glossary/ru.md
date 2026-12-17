# Russian (ru) glossary for the RTX Remix menus

Style: labels, buttons and combo entries are short noun phrases or infinitives ("Включить V-Sync",
"Масштаб разрешения"); tooltips are full sentences with the formal "вы". "When enabled, ..." is
"Если включено, ...", "When disabled, ..." is "Если отключено, ...". Quotes around UI names and values
are «ёлочки»; a punctuation dash is " — "; "e.g." is "например", "i.e." is "т. е.". The letter ё is
always written (всё, её, ещё, объём, отключён, чёрный, плёнка, запечённый). Numbers, units (ms, px,
MB, MiB, GB, cm, m, K, EV, nits), option names, file names, key names and anything in backticks stay
exactly as in English. A UI label referred to in a tooltip uses the Russian label of that control in
«ёлочки» (for example «Затемнение снизу», «Текстура ландшафта», «Сохранить»); a label that is not in
the string catalogue stays English (Underside Shading, Surface Contrast, Surface Noise Scale,
Transmittance Distance, Sun Shadow (Near), the weather panel's Weather and Precipitation groups).
Config values and enum names quoted in option tooltips stay as the config spells them (None,
Never, NoLightsPresent, CameraPosition, WhiteNoise, True/False).

## Width limits (measured with NVIDIA Sans)

| Where | Russian |
|---|---|
| Graphics settings window, bottom buttons (max ~18 characters) | Меню разработчика / Сохранить / Сбросить всё |
| Developer menu tabs (450 px window) | Рендеринг / Настройка игры / Улучшения / О Remix / Разработка |
| Game Setup tabs | Шаг 1: категории текстур / Шаг 2: настройка параметров |
| Option layer buttons (four per row) | Сохранить / Откатить / Удалить всё / Убрать дубли |
| Free camera key labels (150 px column) | Быстрее: / Вперёд: / Влево: / Наклон вверх: / Поворот вправо: ... |

## Core terms

| English | Russian | Notes |
|---|---|---|
| render, rendering | рендеринг; рендерить, отрисовывать | renderer: рендерер |
| render resolution | разрешение рендеринга | |
| path tracing, path tracer | трассировка пути, трассировщик пути | as on Russian Wikipedia and NVIDIA RU |
| ray tracing, raytracing | трассировка лучей | ray: луч |
| primary / secondary rays | первичные / вторичные лучи | |
| denoiser, denoising | шумоподавитель, шумоподавление | denoised: очищенный от шума |
| texture | текстура | texcoords: текстурные координаты |
| material | материал | legacy material: исходный материал (the game's original) |
| shader | шейдер | vertex/pixel shader: вершинный/пиксельный шейдер |
| upscaler, upscaling | апскейлер, масштабирование | Upscaler Type: Тип апскейлера |
| frame generation | генерация кадров | DLSS Frame Generation: генерация кадров DLSS |
| preset | пресет | Graphics Preset: Пресет графики |
| layer (config, USD) | слой | option layer: слой параметров; sublayer: подслой |
| capture (Remix scene capture) | захват; захватить | capture file: файл захвата |
| replacement | замена | replacement material: материал-замена |
| enhancement, enhanced assets | улучшение, улучшенные ассеты | |
| mod | мод | mod.usda stays as is |
| asset | ассет | |
| light (an object) | источник света | lighting: освещение; light (energy): свет |
| emissive, emission | эмиссивный, эмиссия | Emissive Intensity: Интенсивность эмиссии; emissive glow: эмиссивное свечение |
| volumetric, volumetrics | объёмный, объёмные эффекты | volumetric lighting: объёмное освещение; froxel: фроксель |
| fog | туман | |
| exposure | экспозиция | auto exposure: автоэкспозиция |
| tone mapping, tonemapper | тональная компрессия, оператор тональной компрессии | |
| bloom | свечение (bloom) | header "Свечение (bloom)"; inside its section "свечение" |
| culling, anti-culling | отсечение, антиотсечение | frustum: пирамида видимости |
| hash | хеш | hash collision: коллизия хешей |
| enable / disable | включить / отключить | Enabled / Disabled (values): Включено / Отключено |
| On / Off (values) | Вкл. / Выкл. | None: Нет; Auto: Авто; Default: По умолчанию; Custom: Пользовательский |
| Low / Medium / High / Ultra | Низкое / Среднее / Высокое / Ультра | neuter: they name quality levels |
| reset | сбросить | Reset to default: Сбросить к значению по умолчанию |
| save / load / reload | сохранить / загрузить / перезагрузить | unsaved changes: несохранённые изменения |
| apply / revert | применить / отменить | |
| settings / option / value | настройки / параметр / значение | config: конфигурация |
| advanced | дополнительно | |
| experimental | экспериментальный, [экспериментально] | |
| debug, debug view | отладка, отладочный вид | |
| overlay | наложение | |

## Rendering vocabulary

| English | Russian |
|---|---|
| sample, sampling | сэмпл, сэмплирование (samples per pixel: сэмплов на пиксель) |
| importance sampling | выборка по значимости |
| resampling | ресэмплинг (повторная выборка) |
| bounce | отскок (Max Light Bounces: Макс. отскоков света) |
| direct / indirect lighting | прямое / непрямое освещение |
| global illumination | глобальное освещение (GI) |
| radiance, radiance cache | излучение, кэш излучения |
| irradiance | облучённость |
| luminance | яркость |
| specular / diffuse | зеркальный / диффузный |
| reflection / refraction | отражение / преломление |
| translucent, translucency | полупрозрачный, полупрозрачность |
| transparency, opacity | прозрачность, непрозрачность |
| transmittance | пропускание |
| subsurface scattering | подповерхностное рассеивание |
| albedo / roughness / metallic | альбедо / шероховатость / металличность |
| normal, normal map | нормаль, карта нормалей |
| height map, displacement | карта высот, смещение (displacement) |
| thin film / thin-walled | тонкая плёнка / тонкостенный |
| IOR | IOR (показатель преломления) |
| anisotropy | анизотропия |
| alpha test, alpha blend, cutout | альфа-тест, альфа-смешивание, альфа-отсечка |
| mesh, geometry, vertex | меш, геометрия, вершина |
| instance | экземпляр |
| draw call | вызов отрисовки |
| primitive | примитив |
| skinning, bone | скиннинг, кость |
| decal | декаль |
| terrain, terrain baking | ландшафт, запекание ландшафта |
| bake, baked lighting | запекание, запечённое освещение |
| sky, skybox, sky probe | небо, скайбокс, зонд неба |
| atmosphere, weather | атмосфера, погода |
| particles, emitter, spawn | частицы, эмиттер, появление (spawn rate: частота появления) |
| view model | модель от первого лица |
| player model | модель игрока |
| camera, FOV | камера, угол обзора (FOV) |
| near / far plane | ближняя / дальняя плоскость |
| frustum | пирамида видимости |
| motion vectors | векторы движения |
| jitter | джиттер |
| temporal / spatial | временной / пространственный |
| accumulation, history | накопление, история |
| ghosting, flickering | шлейфы (ghosting), мерцание |
| fireflies | светлячки |
| clamp | ограничение, ограничить |
| threshold / bias / offset | порог / смещение / смещение |
| scale / strength / intensity | масштаб / сила / интенсивность |
| radius / falloff | радиус / затухание |
| anti-aliasing | сглаживание |
| sharpness, sharpening | резкость, повышение резкости |
| motion blur | размытие в движении |
| depth of field | глубина резкости |
| chromatic aberration | хроматическая аберрация |
| vignette | виньетка |
| film grain | зернистость плёнки |
| post-processing | постобработка |
| compositing (Composition) | композитинг |
| color grading | цветокоррекция |
| saturation / contrast / gamma | насыщенность / контраст / гамма |
| white point | точка белого |
| pass (render pass) | проход |
| G-buffer | G-буфер |
| buffer, cache | буфер, кэш |
| mipmap, MIP level | MIP-уровень |
| texture streaming | потоковая загрузка текстур |
| budget (memory) | бюджет |
| VRAM, video memory | VRAM, видеопамять |
| compression | сжатие |
| resource aliasing | алиасинг ресурсов (memory aliasing, not anti-aliasing) |
| latency | задержка |
| present (swap chain) | вывод кадра (Present) |
| frame / frame rate | кадр / частота кадров |
| performance / quality | производительность / качество |
| Russian roulette | русская рулетка |
| path throughput | пропускная способность пути |
| reservoir | резервуар |
| reuse (spatial / temporal) | переиспользование (пространственное / временное) |
| axis-aligned bounding box | ограничивающий параллелепипед, выровненный по осям; AABB in tight labels |
| boiling (noise) | «кипение» |
| disocclusion | дисокклюзия |
| aerial perspective | воздушная перспектива |
| silver lining (clouds) | серебристая кайма |
| airglow | собственное свечение (ночного неба) |
| ray marching, march | марширование лучей, марш |
| froxel | фроксель |
| light shaping | формирование конуса света |
| fallback light | резервный источник света |
| resolver, resolve | резолвер, резолвинг |
| stealing (ReSTIR samples) | заимствование |
| texture category names | translated (Текстура неба, Текстура ландшафта, Добавить свет к текстурам (необязательно), ...) |
| debug view names | translated; "X: Noisy Color" pattern is "...: шумный цвет", "Denoised" is "очищенный" |
| weather presets (clear, drizzle, ...) | lowercase Russian weather words: ясно, морось, туман, дымка, пасмурно, переменная облачность, ливень, гроза, снег, метель, песчаная буря, смог |
| probe | зонд |
| graph, component, node | граф, компонент, узел |
| prim, stage (USD) | прим, сцена USD (stage) |

## UI vocabulary

| English | Russian |
|---|---|
| Developer Menu | Меню разработчика |
| User Graphics Settings | Пользовательские настройки графики |
| UI | интерфейс |
| HUD | HUD |
| hotkey, key binding | горячая клавиша, сочетание клавиш |
| toggle | переключить; показать/скрыть |
| left / right / middle click | левый / правый / средний щелчок |
| hover | навести курсор |
| screenshot | снимок экрана |
| log | журнал |
| folder, directory, path | папка, папка, путь |
| category | категория |
| Step 1, Step 2 | Шаг 1, Шаг 2 |
| Warning / Note / Disclaimer | Внимание / Примечание / Внимание |
| game units | игровые единицы |

## DLSS, XeSS and Reflex modes

| English | Russian |
|---|---|
| Ultra Performance | Ультрапроизводительность |
| Performance | Производительность |
| Balanced | Баланс |
| Quality | Качество |
| Ultra Quality / Ultra Quality Plus | Ультракачество / Ультракачество плюс |
| Native Anti-Aliasing | Нативное сглаживание |
| Full Resolution | Полное разрешение |
| Fullscreen (NIS/TAA-U preset) | Полный экран |
| Enabled + Boost (Reflex) | Включено + ускорение |

## Kept in English

Product and technique names from BRIEF rule 2 (RTX, Remix, DLSS, DLSS-RR, DLSS-FG, DLAA, Ray
Reconstruction, NRD, ReBLUR, ReLAX, ReSTIR, ReSTIR GI, RTXDI, NRC, SHaRC, NEE, XeSS, FSR, TAA, TAA-U,
NIS, Reflex, USD, HDR, SDR, ACES, AgX, OMM, PSR, PSTR, GI, IBL, SSS, LOD, BLAS, TLAS, VRAM, GPU, CPU,
Vulkan, D3D9, Garry's Mod, ImGui, Numos), plus: RTX Neural Radiance Cache, Spatially Hashed Radiance
Cache, Remix Logic, Nsight Graphics, V-Sync, POM, AABB, RHW, FP16, sRGB; enum and pass names shown
as identifiers (FrameBegin, ViewModel, Portal0, VK_IMAGE_TYPE_2D, D3DFOG_LINEAR, RayQuery (CS), ...);
"preserve path" (a code path name); DLSS 3D-Guided Neural Rendering, Shader Execution Reordering,
Weighted Blended OIT, Sampler Feedback, Quadtree POM, Raymarched POM, Hillaire, Henyey-Greenstein,
Nubis Cubed / Nubis3, FNV; the reserved file names CON, PRN, AUX, NUL, COM[1-9], LPT[1-9].

## Display names and identifiers (2026-10-30)

Weather preset names are translated in menus and status lines. The internal keys and exported
configuration values (clear, partlyCloudy, etc.) remain unchanged. Full radiance-cache labels
are localized; NRC and SHaRC remain the technical abbreviations.

## Settled for the upstream merge's texts (2026-11-15)

| English | Russian |
|---|---|
| water simulation | симуляция воды |
| sludge | тина |
| ripple / wave | рябь / волна |
| wind waves / swell / gust | ветровые волны / зыбь / порыв ветра |
| droplet rings | круги от капель |
| slope, steepness (of waves) | крутизна |
| disturbance (of the water) | возмущение |
| dissolve / ramp | растворение / градиент |
| limbal ring | лимбальное кольцо |
| colour inversion / negative | инверсия цвета / негатив |
| candidates (neighbour search) | кандидаты |
| Running / Not running (status) | Работает / Не работает |
| spawn distribution; By Triangle / By Surface Area | распределение появления; По треугольникам / По площади поверхности |

## NUMOS Enhanced sky menu

| English | ru |
|---|---|
| cirrus | перистые облака |
| altostratus | высокослоистые облака |
| cloud billow | облачный клуб |
| sun shafts | солнечные лучи |
| motion vectors | векторы движения |
| optical depth | оптическая толщина |
| preset transition | переход погоды |
| moon disc | лунный диск |

## Settled for the upstream merge's texts (2026-12-17)

Sparse rendering's importance mode, the BLAS build budget, NRC/SHaRC thin-opaque queries and texture-coordinate bounds.

| English | Russian |
|---|---|
| sparse rendering modes Uniform / Importance | «Равномерный» / «По значимости»; a tooltip's "Importance mode:" is "Режим «По значимости»:" |
| importance, signal importance, importance map | значимость, значимость сигнала, карта значимости |
| per-pixel sampling rate | частота выборки на пиксель (sampling rate stays частота выборки) |
| rescale (importance to rates) | перемасштабирование |
| temporal variance (map), temporal residual | временная дисперсия (карта временной дисперсии), временной остаток |
| term (of the importance) | член (член краёв теней, член алиасинга) |
| shadow edge | края теней (plural in labels, headers and terms) |
| reveal, revealed, reveal estimate | раскрытие, раскрытый / только что открывшийся, оценка раскрытия |
| lean pass, lean GBuffer, lean block; full GBuffer | облегчённый проход, облегчённый G-буфер, блок облегчённого прохода; полный G-буфер |
| guide, guides (Ray Reconstruction's guide buffers) | направляющие (глубина направляющих, направляющие пропускания) |
| post-RR image | изображение после RR |
| thin geometry, thin feature, unstable thin feature | тонкая геометрия, тонкая деталь, нестабильная тонкая деталь |
| thin-opaque transport | перенос света в тонких непрозрачных материалах |
| Primary View (thin-opaque cache queries) | при первичных попаданиях |
| hold, held (thin geometry hold) | удержание, удерживаемый |
| settle, settled, settle fade | стабилизация, стабилизировавшийся, угасание при стабилизации (fade is угасание, so it stays apart from falloff: затухание) |
| surprise (a change far beyond the variance) | всплеск |
| step back, back-off (the fade) | откатить, откат |
| successive differences | последовательные разности |
| snapshot | снимок |
| noiseless content | контент без шума |
| visible surface share; spill; cap | видимая доля поверхности; перетекание; предел |
| age boost | усиление по возрасту (после дисокклюзии) |
| PSR refractor | преломляющие поверхности PSR |
| variance gate | отсечка по дисперсии |
| crease, bevel, groove | излом, фаска, канавка |
| tap (filter or history tap) | выборка |
| half-life | период полураспада |
| reach (in pixels) | охват |
| compaction, (un)compacted (BLAS, active pixels) | уплотнение, (не)уплотнённый |
| admit, admission (BLAS build budget) | допускать, допуск |
| build scratch | временный буфер построения |
| replacement mesh | меш-замена |
| half extent; recenter; wrap (positions into the bounds) | полуразмер; перецентрировать; заворачивать |
| scene pivot | опорная точка сцены |
| dome light; environment light sampling | купольный источник света; сэмплирование света окружения |
| texture-coordinate bounds, UV bounds | границы текстурных координат, границы UV |
| texture atlas, trim sheet | текстурный атлас, трим-шит |
| base reflectivity, normal incidence | базовая отражательная способность, нормальное падение |
| low-memory GPU | GPU с малым объёмом памяти |
| 16-bit float image | 16-битное изображение с плавающей запятой |
| readback; the GPU is stalled | чтение данных с GPU; GPU простаивает |
| misregistration | рассогласование |
| Cyan / Teal / Magenta / Purple / Pink (debug legends) | голубой / бирюзовый / пурпурный / фиолетовый / розовый |

Debug views named "Sparse Rendering X" or "Sparse: X" are "Разреженный рендеринг: x"; a tooltip that names one
writes вид «Разреженный рендеринг: …». In status lines a count follows a colon or a dash ("замен — %u",
"Замены в ожидании: %u"), so the noun does not depend on the number. Image debug names (primary world position raw,
Remix API memory texture, ...) and the render-target-use log names (bindRT, readbackDst, ...) stay in English: the
memory profiler lists every other resource name in English.
