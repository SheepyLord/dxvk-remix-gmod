# French (fr) glossary for the RTX Remix menus

Terms chosen for the French translation of the RTX Remix runtime menus (User Graphics Settings and
the RTX Remix Developer Menu). Every batch keeps to them.

## Style

- **Register.** Labels, buttons, headers and combo entries: an infinitive for an action
  ("Enregistrer", "Réinitialiser") or a noun phrase for a setting ("Distance d'affichage"). Tooltips:
  full sentences, the reader is addressed as "vous".
- **Capitalisation.** French sentence case: only the first word and proper names take a capital
  ("Paramètres graphiques utilisateur", not "Paramètres Graphiques Utilisateur"). Capitals keep
  their accents (État, Éclairage, À propos).
- **Spacing.** French spacing with ordinary spaces (never narrow or no-break spaces): a space before
  `:` `;` `?` `!` and inside guillemets (« Aucun »). No space before `...` or `,` `.`.
- **Quotes.** Quoted UI names and values in prose use « ... »; text that must be typed exactly,
  code and anything in backticks stays as in the English.
- **Apostrophe.** Straight apostrophe `'`.
- **Numbers and units.** Kept exactly as in the English (decimal point, `0.5`, not `0,5`; `ms`, `px`,
  `MB`, `GB`, `fps`, `%`, `m`, `km`, `K`, `EV`, `nits`), because they match config values. In printf
  formats the layout of numbers, units and `%%` is not changed.
- **Abbreviations.** max. / min. after a noun in labels ("Distance max."), "nb" is not used: write
  "Nombre de ...".
- **Kept in English.** Config names (`rtx.*`, `dxvk.*`), file names, environment variables, key names,
  product and technique names (RTX, Remix, DLSS, DLSS-RR, DLSS-FG, DLAA, Ray Reconstruction, Reflex,
  NRD, ReBLUR, ReLAX, ReSTIR, ReSTIR GI, RTXDI, NRC, SHaRC, NEE, XeSS, FSR, TAA, TAA-U, NIS, USD,
  HDR, SDR, ACES, AgX, Hable Filmic, OMM, PSR, PSTR, GI, IBL, SSS, LOD, BLAS, TLAS, VRAM, GPU, CPU,
  Vulkan, D3D9, ImGui, Nsight, Garry's Mod, Numos), USD terms (prim, stage), and short code words that
  name a mode or value.

## Common UI words

| English | French |
|---|---|
| Enable / Disable (action) | Activer / Désactiver |
| Enabled / Disabled (state) | Activé / Désactivé |
| On / Off (value) | Activé / Désactivé |
| None | Aucun |
| Auto / Automatic | Auto / Automatique |
| Default | Par défaut |
| Custom | Personnalisé |
| Low / Medium / High / Ultra | Faible / Moyen / Élevé / Ultra |
| Minimum / Maximum, Min / Max | Minimum / Maximum, min. / max. |
| Save | Enregistrer |
| Reset | Réinitialiser |
| Apply | Appliquer |
| Load | Charger |
| Reload | Recharger |
| Clear | Effacer (a list, a selection) / Vider (a cache) |
| Refresh | Actualiser |
| Show / Hide | Afficher / Masquer |
| Toggle | Basculer (verb), activer/désactiver |
| Settings | Paramètres |
| Setting / Option | Paramètre / Option |
| Advanced | Avancé |
| General | Général |
| Warning | Avertissement |
| Note: | Remarque : |
| Unsaved changes | Modifications non enregistrées |
| Restart required | Redémarrage requis |
| takes effect / applies live | prend effet / s'applique immédiatement |
| Developer Menu | Menu développeur |
| User Graphics Settings | Paramètres graphiques utilisateur |
| Tooltip | Info-bulle |
| Slider / Checkbox / Combo | Curseur / Case à cocher / Liste déroulante |
| Hotkey / shortcut | Raccourci clavier |
| Folder / directory | Dossier |
| File path | Chemin du fichier |
| Log | Journal |
| Screenshot | Capture d'écran |
| Overlay | Superposition |
| Viewport | Fenêtre d'affichage |
| Driver | Pilote |
| Crash | Plantage |
| Legacy | Hérité |
| Experimental | Expérimental |
| Fallback | De secours / solution de repli |
| Override (verb) | Forcer / remplacer (by context) |
| Asset | Ressource |
| Runtime (the Remix runtime) | runtime (masc.) |
| Game | Jeu |
| Original game | Jeu d'origine |

## Rendering terms

| English | French |
|---|---|
| render (verb) / rendering, render (noun) | effectuer le rendu, rendre / rendu |
| renderer | moteur de rendu |
| path tracing / path tracer | path tracing / path tracer |
| ray tracing / ray-traced | ray tracing / en ray tracing |
| ray | rayon |
| primary / secondary / indirect rays | rayons primaires / secondaires / indirects |
| bounce | rebond |
| sample / samples per pixel / sampling | échantillon / échantillons par pixel / échantillonnage |
| importance sampling | échantillonnage préférentiel |
| resampling (ReSTIR) / reuse | rééchantillonnage / réutilisation |
| reservoir | réservoir |
| Russian roulette | roulette russe |
| denoiser / denoising | débruiteur / débruitage |
| noise | bruit |
| firefly | luciole (pixel isolé surexposé) |
| boiling (artifact) | bouillonnement |
| ghosting | ghosting (traînées fantômes) |
| flickering / shimmering | scintillement |
| artifact | artefact |
| blur | flou |
| sharpness / sharpen | netteté / accentuer la netteté |
| upscaling / upscaler | mise à l'échelle / méthode de mise à l'échelle |
| Super Resolution | Super Resolution (DLSS) |
| Ray Reconstruction | Ray Reconstruction |
| frame generation | génération d'images |
| frame | image (per frame = par image; frame rate = fréquence d'images) |
| frame time | temps d'image |
| latency / low latency | latence / faible latence |
| resolution / render resolution / output resolution | résolution / résolution de rendu / résolution de sortie |
| resolution scale | échelle de résolution |
| anti-aliasing / aliasing | anticrénelage / crénelage (aliasing) |
| temporal / spatial | temporel / spatial |
| history (temporal) | historique |
| accumulation | accumulation |
| reprojection | reprojection |
| motion vectors | vecteurs de mouvement |
| jitter | jitter |
| preset | préréglage |
| quality / performance / balanced | qualité / performances / équilibré |
| texture | texture |
| material | matériau (pl. matériaux) |
| shader | shader (masc.) |
| shader compilation | compilation des shaders |
| pipeline | pipeline (masc.) |
| pass | passe |
| buffer | tampon (G-buffer stays) |
| mesh | maillage |
| geometry | géométrie |
| vertex / vertex color | sommet / couleur de sommet |
| normal / normal map | normale / carte de normales |
| tangent | tangente |
| triangle | triangle |
| instance | instance |
| draw call | draw call (masc.) |
| fixed function (pipeline) | pipeline à fonction fixe |
| skinning | skinning |
| bounding box | boîte englobante |
| culling / anti-culling | élimination (culling) / anti-culling |
| frustum | frustum |
| LOD bias | biais de LOD |
| mipmap | mipmap |
| hash | hash (masc.) |
| debug view | vue de débogage |
| debugging | débogage |
| world space / screen space | espace monde / espace écran |
| world units | unités du monde |
| near plane / far plane | plan proche / plan lointain |
| field of view | champ de vision |
| free camera | caméra libre |
| main camera | caméra principale |
| view model (first-person weapon) | view model (modèle à la première personne) |
| scene | scène |
| scene scale | échelle de la scène |
| cache | cache |
| memory / video memory | mémoire / mémoire vidéo |
| budget | budget |
| threshold | seuil |
| factor / multiplier / scale | facteur / multiplicateur / échelle |
| strength / intensity | intensité (force when it is a filter strength) |
| bias / offset | biais / décalage |
| range | plage |
| weight | poids |
| probability | probabilité |
| clamp | limiter |
| higher / lower values | des valeurs plus élevées / plus faibles |
| performance cost | coût en performances |

## Lighting and materials

| English | French |
|---|---|
| light (a source) / lights | lumière / lumières |
| lighting | éclairage |
| direct / indirect lighting | éclairage direct / indirect |
| global illumination | illumination globale |
| emissive / emission | émissif / émission |
| emissive intensity | intensité émissive |
| fallback light | lumière de secours |
| sphere / rect / disk / cylinder / distant / dome light | lumière sphérique / rectangulaire / disque / cylindrique / distante / dôme |
| light shaping, cone angle, cone softness | mise en forme de la lumière, angle du cône, douceur du cône |
| falloff / attenuation | atténuation |
| shadow / soft shadows | ombre / ombres douces |
| radiance / irradiance / luminance | radiance / irradiance / luminance |
| exposure / auto exposure | exposition / exposition automatique |
| eye adaptation | adaptation oculaire |
| tone mapping / tone mapper | tone mapping (mappage des tons) / opérateur de tone mapping |
| bloom | bloom |
| glow | lueur |
| brightness | luminosité |
| color grading | étalonnage des couleurs |
| dithering | tramage |
| vignette | vignettage |
| chromatic aberration | aberration chromatique |
| film grain | grain de film |
| motion blur | flou de mouvement |
| depth of field | profondeur de champ |
| albedo | albédo |
| roughness | rugosité |
| metallic | métallique |
| specular / diffuse | spéculaire / diffus |
| opacity / opaque / translucent / transparency | opacité / opaque / translucide / transparence |
| alpha test / alpha blend / alpha channel | test alpha / mélange alpha / canal alpha |
| subsurface scattering | diffusion sous-surfacique (SSS) |
| diffusion profile | profil de diffusion |
| transmission | transmission |
| refraction / reflection | réfraction / réflexion |
| thin film | couche mince |
| anisotropy | anisotropie |
| displacement / displacement mapping | déplacement / mappage de déplacement |
| height map | carte de hauteur |
| opacity micromap | micromap d'opacité (OMM) |
| decal | décalque |
| billboard / sprite | billboard / sprite |
| hair cards | hair cards |
| lobe | lobe |
| legacy material | matériau hérité |
| replacement / replaced | remplacement / remplacé |
| enhancement / mod | amélioration / mod (masc.) |
| capture / capture the scene | capture / capturer la scène |
| layer (config layers, USD) | couche |
| ray portal | portail de rayons |
| radiance cache (NRC) / training | cache de radiance / entraînement |
| training records | enregistrements d'entraînement |

## Volumetrics, sky and weather

| English | French |
|---|---|
| volumetric / volumetrics | volumétrique / effets volumétriques |
| volumetric lighting | éclairage volumétrique |
| froxel / froxel grid | froxel / grille de froxels |
| fog / heterogeneous fog | brouillard / brouillard hétérogène |
| haze | brume |
| scattering / single scattering | diffusion / diffusion simple |
| transmittance | transmittance |
| Mie / Rayleigh | Mie / Rayleigh (anisotropie de Mie) |
| sky / skybox / atmosphere | ciel / skybox / atmosphère |
| aerial perspective | perspective aérienne |
| sun / moon / stars / Milky Way | soleil / lune / étoiles / Voie lactée |
| sun elevation / rotation / size | élévation / rotation / taille du soleil |
| cloud / cloud layer | nuage / couche nuageuse |
| silver lining | liseré argenté |
| weather / weather preset | météo / préréglage météo |
| rain / snow / wind / lightning / puddles / wetness | pluie / neige / vent / éclairs / flaques / humidité |
| water / animated water | eau / eau animée |
| particle / particle system / spawn | particule / système de particules / apparition (faire apparaître) |
| terrain / baked terrain | terrain / terrain précalculé |

## Decisions made while translating

| English | French |
|---|---|
| UI (as a category of draw calls) | interface (UI) |
| hashes (plural) | hashs |
| override (noun, a value that overrides) / per-GPU overrides | valeur forcée / valeurs forcées par GPU |
| Thin-Walled | Paroi mince |
| sky probe | sonde du ciel |
| left-handed / right-handed, handedness | main gauche / main droite, orientation |
| texture stage (D3D9) | étage de texture |
| throughput (path throughput) | throughput |
| V-Sync | V-Sync (la V-Sync) |
| HUD | HUD |
| Legacy Theme | Thème classique |
| memory aliasing (resource aliasing) | aliasing (d'aliasing) |
| USD stage / USD layer / sublayer | stage USD / couche USD / sous-couche |
| Remix Logic, graph | Remix Logic, graphe |
| release build | build de production |
| present (Vulkan present) | présentation |
| importance sampled (mode) | Échantillonnage préférentiel |
| Transformer model (DLSS) | modèle Transformer |
| identifiers shown as combo entries (FrameBegin, VK_IMAGE_TYPE_2D, D3DFOG_EXP, ViewModel, Portal0) | unchanged |
| Applies live | S'applique immédiatement |
| bake / re-bake (precomputed data) | précalcul / relancer le précalcul |
| (ray) march / march step | marche / pas de marche |
| airglow | luminescence atmosphérique |
| Game-drivable per-frame; ... runtime push | Peut être piloté(e) par le jeu à chaque image ; ... valeur transmise pendant l'exécution |
| time cycle (day/night clock) | cycle temporel |
| thunderstorm / rainstorm | orage / tempête de pluie |
| shadow shaft | faisceau d'ombre |
| UI names referenced in tooltips before their own batch: Test Strike, Bottom Darkening, Underside Shading, Uncategorized, Add Light to Texture, Save rtx.conf Layer, Sample Memory | « Éclair de test », « Assombrissement du dessous », « Ombrage du dessous », « Sans catégorie », « Ajouter une lumière aux textures », « Enregistrer la couche rtx.conf », « Échantillonner la mémoire » |
| Sky Ambient Fill / Night Sky Brightness / Sun Size / Shadow Softness / Time Cycle / North Offset | Appoint ambiant du ciel / Luminosité du ciel nocturne / Taille du soleil / Douceur des ombres / Cycle temporel / Décalage du nord |
| fill (lighting term) | appoint (éclairage d'appoint) |
| Advanced (section) / Basic (section) | Avancé / Base |
| Sun Shadow (Near) / Strikes Per Minute / Weather Variation / Sky Fill | « Ombre solaire (proche) » / « Éclairs par minute » / « Variation météo » / Appoint du ciel |
| GPU Print | GPU Print |
| free camera key labels (MoveForward:, YawLeft:, ...) | Avancer :, Tourner à gauche :, ... |
| Nearest / Linear (sampler) | Plus proche / Linéaire |
| Bottom buttons of the graphics settings window (max. 18 characters): Developer Settings Menu / Save Settings / Delete All User Settings | Menu développeur / Enregistrer / Tout réinitialiser |
| Sky Textures (texture category, referenced in tooltips) | « Textures du ciel » |
| Developer menu tabs: Rendering / Game Setup / Enhancements / About / Dev Settings / Plugin | Rendu / Config. du jeu / Améliorations / À propos / Développeur / Plugin |
| Option layer buttons (fixed width): Save / Discard Changes / Delete All / Remove Dupes | Enregistrer / Abandonner / Tout effacer / Dédoublonner |
| Debug Knob (debug view parameter) | Réglage de débogage |
| Parameterize via: (debug view descriptions) | Paramètres : |
| Noisy / Denoised / Demodulated (debug views) | bruité / débruité / démodulé |
| Add Light to Textures (texture category); quoted in tooltips | « Ajouter une lumière aux textures » (the backtick name `Add Light to Texture` is kept beside it) |
| Uncategorized | Sans catégorie |
| (optional) in texture category names | (facultatif) |
| Values that are written to config files or passed back to code (True / False in the per-GPU overrides, weather preset ids clear, partlyCloudy, rainstorm..., the ID suffix User) | unchanged |
| Mist / Haze (volumetric presets) | Brume / Brume sèche |
| Thunderstorm / Rainstorm (in prose) | orage / tempête de pluie |
| ms, MiB, MB, GB, deg, km, m, cm, % in formats | unchanged; a thousands separator in prose is a space (10 000), because 10,000 reads as 10 in French |

## Display names and identifiers (2026-10-30)

Weather preset names are translated in menus and status lines. The internal keys and exported
configuration values (clear, partlyCloudy, etc.) remain unchanged. Full radiance-cache labels
are localized; NRC and SHaRC remain the technical abbreviations.

## Settled for the upstream merge's texts (2026-11-15)

| English | French |
|---|---|
| water simulation | simulation de l'eau |
| sludge | boue (not « vase », which also reads as a vase) |
| ripple / wave | ondulation / vague |
| wind waves / swell / gust | vagues de vent / houle / rafale |
| droplet rings | anneaux de gouttes |
| slope, steepness (of waves) | pente |
| disturbance (of the water) | perturbation |
| dissolve / ramp | dissolution, dissoudre / dégradé |
| limbal ring | anneau limbique |
| colour inversion / negative | inversion des couleurs / négatif |
| bind pose | pose de liaison (bind pose) |
| Running / Not running (status) | En cours / À l'arrêt |
| spawn distribution; By Triangle / By Surface Area | répartition des apparitions ; Par triangle / Par aire de la surface |

## NUMOS Enhanced sky menu

| English | fr |
|---|---|
| cirrus | cirrus |
| altostratus | altostratus |
| cloud billow | volute nuageuse |
| sun shafts | rayons du soleil |
| motion vectors | vecteurs de mouvement |
| optical depth | épaisseur optique |
| preset transition | transition météo |
| moon disc | disque lunaire |

## Settled for the upstream merge's texts (2026-12-17)

Sparse rendering (importance mode), BLAS build budget, texture budget, SHaRC and NRC primary queries.

| English | French |
|---|---|
| sparse rendering (already in the catalog) | rendu clairsemé |
| Sparse Rendering X / Sparse: X (debug view names) | Rendu clairsemé : x (also for the "Sparse:" lean GBuffer views) |
| Uniform / Importance (sparse rendering modes); Importance mode: (tooltip prefix) | Uniforme / Importance; Mode Importance : |
| importance, signal importance, importance map | importance, importance du signal, carte d'importance |
| temporal variance (map), temporal residual, temporal average | variance temporelle (carte de variance temporelle), résidu temporel, moyenne temporelle |
| history age, restart (statistics, history) | âge de l'historique, relancer / relance |
| disocclusion, disoccluded | désocclusion, désocclus |
| reveal, revealed, reveal estimate | révélation, révélé, estimation de révélation |
| boost (importance), disocclusion age boost | renfort, renfort d'âge de désocclusion |
| shadow edge (term) | bord d'ombre (terme de bord d'ombre); Shadow Edge (header) = Bords d'ombre |
| boundary (in the direct lighting) | frontière |
| lean pass, lean GBuffer, full GBuffer | passe allégée, GBuffer allégé, GBuffer complet |
| guide (RR's guides, transmission guide) | guide (masc.): les guides de RR, guide de transmission |
| settle, settle fade, settled, quiet (region) | stabilisation / se stabiliser, fondu de stabilisation, stabilisé, calme |
| surprise, back-off (settle thresholds) | surprise, recul (faire reculer le fondu) |
| snapshot | instantané |
| successive differences | différences successives |
| hold, held, Hold Frames | maintien, maintenu, Images de maintien |
| thin geometry, thin feature, unstable thin feature | géométrie fine, élément fin, élément fin instable |
| aliasing (sparse rendering term) | crénelage |
| variance gate | porte de variance |
| noiseless (content), Discount Noiseless Content | sans bruit, Minorer le contenu sans bruit |
| share, spill, cap (noiseless share view) | part, débordement, plafond |
| tap (texture or history read) | lecture |
| falloff (signal falloff) | atténuation (atténuation du signal) |
| crease, bevel, groove | pli, biseau, rainure |
| depth step, lighting step | saut de profondeur, saut d'éclairage |
| Min / Full ... (value where a term starts / reaches its weight) | ... min. / ... de plein effet |
| direct illuminance | éclairement direct |
| CIE L*, lightness, post-RR image | valeur CIE L*, clarté, image après RR |
| scaled by 1/10 (debug display) | à l'échelle 1/10 |
| PSR refractor | réfracteur PSR |
| misregistration | défaut d'alignement |
| rescale (importance to rates) | remise à l'échelle |
| per 2x2 block, block averaging | par bloc 2x2, moyenne par bloc |
| 16-bit float image, two-channel | image en flottants 16 bits, à deux canaux |
| fence, bars, gaps, wire | clôture, barreaux, interstices, fil |
| Teal (debug view colour) | Bleu sarcelle |
| compaction, compacted, uncompacted | compactage, compacté, non compacté |
| admission, admitted (BLAS build budget) | admission, admis |
| static BLAS | BLAS statique |
| build scratch | tampon de travail de la construction |
| stutter | saccade |
| texture-coordinate bounds, UV bounds, UV bounds looping | limites de coordonnées de texture, limites d'UV, bouclage dans les limites d'UV |
| texture atlas, trim sheet | atlas de textures, trim sheet |
| first hit | premier impact |
| environment light sampling, upper hemisphere | échantillonnage de la lumière d'environnement, hémisphère supérieur |
| half extent, scene pivot | demi-étendue, pivot de la scène |
| wrap (positions into the scene bounds), alias onto each other | replier, se confondre par repliement |
| thin-opaque surfaces, thin-opaque transport | surfaces opaques minces, transport à travers les opaques minces |
| primary query; Query X for Thin Opaque in Primary View | requête primaire; Interroger X pour les opaques minces en vue primaire |
| cell filter, Spatiotemporal, feedback, Cell Spatial Strength | filtre de cellules, Spatiotemporel, rétroaction, Force spatiale des cellules |
| outdated driver | pilote obsolète |
| NOT ENOUGH VIDEO MEMORY (toast title) | MÉMOIRE VIDÉO INSUFFISANTE |
| d3d9 render target use names (bindDS, readbackSrc, ..., vkImage, preview, lock) and GPU image debug names (primary world position raw, primary texcoords raw, primary normal F32, primary coverage, view distance foreground, Remix API octahedral normal, Remix API memory texture) | unchanged (identifiers) |
