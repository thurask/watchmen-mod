# ReShade compatibility — Watchmen: The End Is Nigh Part 2 (Kapow engine, D3D9)

Status: **pre-filled, not yet run.** Everything tagged [measured] comes from copies of the game install's `ReShade.log` /
`ReShade.ini` (0.1.4 session) or from the files on disk; everything in the result tables is **UNVERIFIED** until the
manual pass below is done once. The add-on's built-in self-test ("Run ReShade self-test") is the automatic part, the pass
by eye below the manual one; the starter preset `ReShadePreset_watchmen_starter.ini` sits next to this file.

## 1. Environment [measured]

| Item | Value | Source |
|---|---|---|
| ReShade | 6.8.0.2156, 32-bit, loaded as `Data\Engine\d3d9.dll`, add-on API 20 | ReShade.log |
| Game | `KapowMultiDEDRM.exe`, window class "Watchmen 2", Steam app id 21030 (`steam_appid.txt`) | log, game folder |
| Device | `IDirect3D9::CreateDevice` BehaviorFlags **0x50** = HARDWARE_VERTEXPROCESSING \| **PUREDEVICE** | ReShade.log |
| Present parameters | 1920x1080, **X8R8G8B8**, 1 back buffer, SwapEffect 1 (DISCARD), **Windowed TRUE**, MultiSample 0, **EnableAutoDepthStencil FALSE** (the game creates its depth-stencil surfaces itself) | ReShade.log |
| Depth definitions in ReShade.ini | `RESHADE_DEPTH_LINEARIZATION_FAR_PLANE=1000.0`, `_IS_UPSIDE_DOWN=0`, `_IS_REVERSED=0`, `_IS_LOGARITHMIC=0` | ReShade.ini |
| Camera (from code) | near 0.05, far 1000, default vertical FOV 70 → far/near = **20000** is the FAR_PLANE value the self-test advises (the ini has 1000.0) | game.h / README "ReShade compatibility" |
| Input | `InputProcessing=2` (block input from the game while the overlay is open), overlay key Home (36), screenshot key Print Screen (44) | ReShade.ini |
| Effects | 32 `.fx` compiled, **0 failed** in that session | ReShade.log ("Successfully compiled" ×32) |
| Shutdown | "Reference count for IDirect3DDevice9 object ... is inconsistent! Leaking resources" and "Add-ons are still loaded!" at exit — ReShade's usual D3D9 exit noise, harmless | ReShade.log |
| Steam Cloud | **not offered** for app 21030 (SteamDB categories: Single-player, split-screen co-op, Remote Play Together, Family Sharing, partial controller support; no "Steam Cloud") → the add-on's profile backup / restore never races a cloud sync | web (SteamDB) |

Consequences for effects:
- A **pure device** means `Get*` state calls are not available: the add-on's optional depth *sample* is skipped on it;
  ReShade's own depth copy (Generic Depth) does not need them.
- No automatic depth-stencil: ReShade's Generic Depth add-on has to pick one of the game's own depth surfaces. The expected
  pick is the 1920x1080 one (the self-test lists every candidate with binds / clears / draws per frame).
- Depth clears per frame [read from code, `watchmen-toolkit\docs\ENGINE_CONSTANTS.md` "Clears"]: the main depth is
  cleared at frame start, at the end of each planar-reflection pass (after re-binding the main target), and at the start of the
  depth pre-pass; nothing clears it after the main scene, so at Present it holds the main scene (inferred: the camera's
  default depth surface is the main one). Generic Depth's default (depth as of Present) should therefore be right;
  "Copy depth buffer before clear operations" would pick up an earlier, reflection-only state unless the clear index is
  set to the last clear. UNVERIFIED in game.
- Windowed mode and X8R8G8B8: no HDR, no sRGB back buffer; tonemapping / LUT effects work on the display-referred image.

## 2. Installed effects (`Data\Engine\reshade-shaders`) [measured: directory listing]

Root: `Daltonize, Deband, DisplayDepth, LUT, UIMask` (+ `Blending.fxh, DisplayDepth_L10N.fxh, DrawText.fxh, Macros.fxh,
ReShade.fxh, ReShadeUI.fxh, TriDither.fxh`; textures `FontAtlas.png, lut.png`).
SweetFX: `ASCII, Border, Cartoon, CAS, ChromaticAberration, ColorMatrix, Compare, CRT, Curves, DPX, FakeHDR, FilmGrain, FXAA,
Layer, Levels, LiftGammaGain, LumaSharpen, Monochrome, Nostalgia, Sepia, SMAA, Splitscreen, Technicolor, Technicolor2, Tonemap,
Vibrance, Vignette` (+ `FXAA.fxh, SMAA.fxh`; textures `AreaTex.png, Layer.png, SearchTex.png`).

Depth users among them: only **DisplayDepth.fx** and **Deband.fx** (optional, `enable_depthbuffer` default false). Everything
else is colour / edge work on the back buffer and does not depend on the depth buffer at all. No MXAO / RTGI / DoF / fog
shader is installed; if one is added later it goes into table 3b.

## 3. Result tables (fill in during the manual pass; one spot — Bordello lobby, game frozen with the add-on, fixed camera)

Legend: **works** = as intended, HUD acceptable; **partly** = works with a caveat (write it); **fails** = wrong or unusable.
Screenshot names: `rs_<effect>_<on|off>.png` next to the exe (SavePath=.\).

### 3a. Pipeline checks (the self-test prints the same facts; tick them once by eye)

| Check | Expected | Result | Notes |
|---|---|---|---|
| DisplayDepth.fx left half | grey levels, near dark / far light, right side up | UNVERIFIED | if flat: Generic Depth > "Copy depth buffer before clear operations" |
| Preprocessor definitions | REVERSED 0, UPSIDE_DOWN 0, LOGARITHMIC 0, FAR_PLANE ≈ 20000 | UNVERIFIED (ini has 1000.0) | the self-test's "Advice:" lines |
| Generic Depth selected buffer | 1920x1080, many draw calls | UNVERIFIED | |
| Print Screen | a non-black PNG next to the exe | UNVERIFIED | |
| Input blocking | W does not move Rorschach while the overlay is open | UNVERIFIED | InputProcessing=2; the gamepad is never blocked |
| Effects on menus / loading screens | applied once per frame, no double application | UNVERIFIED | the game has no separate render thread (code) |
| Alt-tab / resolution change | effects survive, depth re-selected | UNVERIFIED | |

### 3b. Effect by effect

| Effect | Depth needed | Works / partly / fails | Notes | Screenshot |
|---|---|---|---|---|
| CAS (ContrastAdaptiveSharpen) | no | UNVERIFIED | starter preset candidate | |
| LumaSharpen | no | UNVERIFIED | alternative to CAS, not both | |
| Vibrance | no | UNVERIFIED | starter preset candidate (mild) | |
| Deband | no (optional) | UNVERIFIED | starter preset candidate; dark Bordello corridors band visibly on X8R8G8B8 | |
| SMAA | no | UNVERIFIED | the game has no MSAA (MultiSample 0): worth testing first | |
| FXAA | no | UNVERIFIED | cheaper than SMAA, softer | |
| Tonemap / Curves / Levels / LiftGammaGain | no | UNVERIFIED | taste; check that the HUD does not blow out | |
| LUT | no | UNVERIFIED | needs a lut.png made for this game; the shipped one is neutral | |
| FilmGrain / Vignette / ChromaticAberration | no | UNVERIFIED | smear the HUD and subtitles → UIMask | |
| Technicolor / Technicolor2 / DPX / Sepia / Monochrome / Daltonize / ColorMatrix / FakeHDR / Nostalgia / Cartoon / CRT / ASCII / Border / Layer / Splitscreen / Compare | no | UNVERIFIED | stylisation / debug; not for the starter preset | |
| UIMask | no | UNVERIFIED | needs a mask texture painted for this game's HUD (health, rage / charge, subtitles) | |
| DisplayDepth | yes | UNVERIFIED | diagnostic only | |

### 3c. Edge cases

| Situation | Result | Notes |
|---|---|---|
| Pause menu | UNVERIFIED | |
| Cutscenes (pre-rendered video) | UNVERIFIED | videos keep their sound (add-on); effects on video frames are usually unwanted |
| Level loads | UNVERIFIED | |
| Photo mode (add-on, game frozen) | UNVERIFIED | the add-on's camera writes happen after the game's update: depth is still the game's |
| First person (add-on) | UNVERIFIED | near-plane clipping of the hero's own head is the game's, not ReShade's |

## 4. Starter preset (`ReShadePreset_watchmen_starter.ini`)

Deliberately small and depth-free, so it cannot be wrong about the depth buffer: **CAS** (sharpening 0.5, contrast 0),
**Vibrance** (+0.10), **Deband** (defaults, depth off). Nothing that touches the HUD area strongly, no AA (test SMAA by hand
first; add it to the preset if it works). All three compile [measured: ReShade.log]. The preset is a starting point for
the pass in §3, not a recommendation yet; once §3b has results, keep only what passed in the starter preset.

Install: copy the file to `Data\Engine\` and select it in ReShade (Home > the preset bar), or set
`PresetPath=.\ReShadePreset_watchmen_starter.ini` in `ReShade.ini`. The preset path in the measured `ReShade.ini` is
`.\ReShadePreset.ini`.

## 5. How to run the pass (15 minutes)

1. Install the add-on, start the game, load Bordello, stand in the lobby, tick **Freeze the game now**.
2. Watchmen tab > ReShade compatibility > **Run ReShade self-test**; keep the report (`watchmen_menu_reports\reshade_selftest_*.txt`).
3. Do the 6-step check by hand from the README (DisplayDepth, definitions, Generic Depth, Print Screen, W, DisplayDepth off); fill 3a.
4. ReShade Home: everything off, one reference screenshot; then each effect in 3b on alone, one screenshot, one row.
5. Walk through 3c (Esc menu, a cutscene, a checkpoint reload, alt-tab).
6. Put the results in this file, trim the preset to what passed, and copy `watchmen_menu.log`, `ReShade.log` and the self-test report into the report folder ("Send logs").
