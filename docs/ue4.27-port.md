# VaCuus on UE 4.27

This branch builds VaCuus 2.4.1 against UE 4.27 as well as the UE5 versions upstream supports (5.6-5.9). The UE5 build is meant to see the
upstream code unchanged: every 4.27 difference is behind `UE_VERSION_OLDER_THAN(5, 0, 0)` (C++), behind
`#if UE_5_0_OR_LATER` (Build.cs), or written in a form both engines accept (listed under "API differences").

Targets: the Win64 editor and game (desktop, PCVR) and Android arm64 / Vulkan (Quest), on the launcher
UE 4.27 and on an Oculus 4.27 fork.

## What works on 4.27

- RML/RCSS documents laid out by RmlUi 6.3 on the VaCuus UI thread, including SVG and Lottie.
- World panels (`UVaCuusWorldComponent`): the document is replayed into a render target shown on a quad,
  with pointer input from a ray. The 4.27 panel material is `/VaCuus/UE4/M_VaCuusWorldPanel`, the same
  graph as the UE5 preset, authored by `Tools/ue427_author_world_panel_material.py`.
- Data binding from UPROPERTY structs, model write events (`OnModelWrite`), live reload in the editor.
- UI-domain Unreal material fills through `decorator: shader(<key>)` and `material-box(...)`.
  On 4.27 the replayer uses an invertible orthographic scene view and binds both shader stages.
  It looks up complete shader maps directly and requests deferred compilation for eligible
  incomplete maps. The game thread supplies the application clocks and delta, and the legacy
  shader carries custom vertex interpolators alongside the Slate texture coordinates.
  `Tools/ue427_author_materials.py` recreates the demo and test materials under `Content/UE4`.
- LDR backdrop blur through `backdrop-filter: blur(...)` in the screen renderer.
  The 4.27 Slate callback builds and executes an RDG graph from the window's RHI texture.
  The custom drawer uses the game viewport's paint rectangle when it belongs to the paint
  window. The output clips to the actual target extent and preserves the surviving source
  coordinates. Glass requires a confirmed LDR scene region. D3D11 and D3D12 can copy a bounded
  region from a target without an SRV (the D3D12 swapchain buffer has no SRV flag). Vulkan uses a raster fallback for sampleable targets and
  keeps ordinary UI compositing when glass cannot read the source. The composite follows
  the target's sRGB write encoding and 4.27 Slate's display-gamma policy.
- Development automation tests for the core, material decorators, world-panel renderer, and editor live reload.
  The 4.27 harness matches quoted warning and error text through `AddExpectedError`. Its GPU
  probes use 4.27's texture-staging API and respect the mapped row pitch.
- Screen documents through `UVaCuusWidget` (UMG), `SVaCuusWidget`, and `VaCuusSlateView`.
  The legacy Slate draw payload owns an immutable paint request through submission,
  including deferred Retainer Box rendering. It carries the retainer target's local
  offset, rectangular clipping and cumulative opacity. The frame sinks and view status
  use thread-safe shared pointers. The screen leaf remains volatile after UMG synchronizes
  its properties. The 4.27 drawer skips stencil-only Slate clips.
- JavaScript through `VaCuusJs`, including document scripts and modules, the DOM bridge, host events,
  timers, and the JS watchdog. The 4.27 C++ bridge builds as C++17. QuickJS itself builds from the
  vendored sources as C on Android. The Win64 module links a static library compiled with MSVC C11
  because legacy UBT cannot select that dialect for C files. The archive uses the v142
  14.29.30133 toolset, Windows SDK 10.0.19041.0, and Unreal's dynamic release CRT. Open an
  x64 developer prompt with `vcvarsall.bat x64 10.0.19041.0 -vcvars_ver=14.29.30133`,
  then run `Tools/ue427_build_quickjs.ps1` with `-IntermediateDirectory` set to a scratch
  directory. The Android QuickJS bridge and C relays retain a private native ABI.
- On 4.27, Shipping without a configured `BundleAssetPath` stages the supported loose
  DevUI formats, including external JavaScript and modules, and excludes `Tests` directories.
  A configured bundle supplies the assets when present. UE5 Shipping uses bundles.
- Cooking and mounting `UVaCuusBundle` assets. On 4.27 each target has separate cook staging.
  The runtime mounts only an asset that successfully deserialized a cooked index and payload.
  The portable unkeyed BLAKE3 implementation produces the same 32-byte index hash as UE5.
  Set `[VaCuus] BundleAssetPath` in `DefaultGame.ini` and include that asset's directory in
  `DirectoriesToAlwaysCook`. The cooked game mounts the bundle from the game-instance subsystem.
- Demo commands for the screen HUD, inputs, models, scripting, glass, UI materials, engine textures,
  vectors, localization, catalog, UMG, and world panels. `vacuus.M5MatSpike` loads the 4.27 materials
  under `/VaCuus/UE4`. `vacuus.Bundle.CreateAsset` defaults to `/VaCuus/UE4/Bundles/DevUIBundle`, which
  `Tools/ue427_author_demo_bundle.py` also authors. That 4.27 marker is **not shipped** with the plugin:
  a second discoverable `UVaCuusBundle` in plugin content would make a broad UE5 cook (`-CookAll`, or an
  always-cook of `/VaCuus`) pack the DevUI tree twice. Create it on the 4.27 host when the demos need it.
  **Packaging the demos** needs explicit cook rules: the six demo materials are loaded by path, so add
  `/VaCuus/UE4/Spike` and `/VaCuus/UE4/Demo` to `DirectoriesToAlwaysCook`, and set
  `[VaCuus] bPackPluginDemos=true` so the bundled DevUI tree includes the demo documents. The demo
  render targets and icon are created at run time (`VaCuusRender.cpp`), not loaded from assets. Generate the catalog documents and art with
  `Tools/gen_catalog_art.py` before running the catalog commands.

## What 2.4.1 adds on 4.27

The branch was merged from upstream 1.5.0 to 2.4.1 (2026-12-20). Every change below builds and runs on
4.27 unless its line says otherwise. Since 2.4.0 upstream is MIT-licensed; `COMMERCIAL.md` grants MIT for
the earlier releases too.

Core (`VaCuus`, `VaCuusRml`, vendored RmlUi patches #25-#37):
- Layout boundaries (`layout-boundary: on`), CSS grid with `calc()`, and the fix for a press whose release
  the game consumed. These are RmlUi patches; no 4.27 change.
- The UI thread is joined at `FCoreDelegates::OnPreExit`, before UObjects are purged. 4.27 Android skips
  `AppPreExit`, so there it is also joined at `OnEnginePreExit`, after the game engine has cleaned up its
  worlds and before the render thread stops.
- Click and bounds rects follow transforms (`scale()` canvases), `vacuusback` reaches the focused element
  before NavigateBack, the input device (keyboard, gamepad, touch) is tracked for JS prompts, `Resize`
  carries safe-area insets, and model values are applied before a document load.
- The idle gate (`vacuus.StaticSleep`), the per-panel update budget and the test clock.
- Accessibility: the snapshot of roles and names, `AccessibleActivate`, and the Slate accessibility bridge.
  4.27's `OnWidgetEventRaised` takes the old and new value as two arguments.
- Non-Shipping tooling: the runtime profiler (`vacuus.Profile`), the file-based agent (`-VaCuusAgent=`), and
  the editor reload that keeps form state, focus and scroll, with a stylesheet-only hot swap.
- `UVaCuusWorldMarkers`. 4.27's `ULocalPlayer::GetProjectionData` takes the stereo pass (`eSSP_FULL`).
- Text shaping through HarfBuzz 2.4 and ICU 64. MSDF glyphs are not built: 4.27 ships no msdfgen, so
  `VaCuusDistanceGlyph.cpp` compiles out through upstream's own existence check.
- `.css` stylesheets are packed and staged like `.rcss`.
- **`UVaCuusInputProfile` is not available.** 4.27's experimental Enhanced Input has no user settings or key
  profiles. `WatchInputProfile` logs once and returns null. `Refresh` and `FindBinding` return false.
  `RebindKey`, `ResetKey` and `RebindFromEvent` return `Unavailable` (`InvalidRequest` for a malformed
  event). `ResolveActionKeys` works through `QueryKeysMappedToAction`. Because of it the core still links
  `EnhancedInput`, so **the plugin enables the Enhanced Input plugin** (experimental on 4.27) in every
  project that uses VaCuus. Enabling it changes nothing until a project selects its input classes.

Render (`VaCuusRender`, shaders):
- Real layer rendering for `box-shadow`, `filter: blur()` and `mask-image` (`VaCuusLayerPasses`). On 4.27
  the stencil reference is set after the PSO and parameters are set on the command list.
- `UVaCuusWorldComponent::SendPanelRay` for controller rays, as upstream.
- The panel scheduler and update policy, as upstream. In stereo it finds no cameras, so every visible
  panel of a VR game updates at the near rate.
- World panels after tonemap. 4.27's `SubscribeToPostProcessingPass` has no view argument and its
  callbacks must fill the override output: the callback copies the scene colour there with
  `AddDrawTexturePass` and then draws the panels. The panel shader reads 4.27's view rect
  (`VACUUS_LEGACY_VIEW_RECT`); the pass is SM5-only. As upstream, the route is not used in stereo or on
  ES3.1, so VR and Quest keep the material quad. `FPostProcessMaterialInputs` and `ScreenPass.h` are
  private to the 4.27 Renderer: `VaCuusRender` adds `Renderer/Private` to its include path. As in 4.27's
  post chain, the route is also off under the mesh and global distance field visualizers. Two 4.27 limits
  remain: every Tonemap callback gets the same inputs, so if another view extension also subscribes to
  Tonemap, one of the two results is lost; and once any view of a family has panels, every view of it
  copies its scene colour once when Tonemap is the last pass.
- Per-player input on screen widgets and `UVaCuusPlayerScreen`, as upstream.
- Scene preview, party, character and equipment components. 4.27 sets the lighting flags as fields, uses
  `SetSkeletalMesh`, has no mesh compilation to wait for, sets `ShowFlagSettings` as a field (it applies them
  in `OnRegister`), and clears the anim notify queue through its public fields (`FAnimNotifyQueue::Reset` is
  not exported).
- Feedback, loading screen, game settings and media surface. 4.27's movie player cannot report whether it
  is initialized; the loading screen checks the engine's own condition for initializing it (Slate has a
  renderer, not a commandlet, not a dedicated server, and no engine PreLoadScreen registered in its place).
  A media surface that closes its own player clears `PlayOnOpen` first: 4.27 still delivers an open event
  queued before the close, and the WebM player would resume without its file. The demo feedback cues
  play the VR editor's button click (`/Engine/VREditor/Sounds/UI/Click_on_Button`) on 4.27, which has no
  `1kSineTonePing`.
- The Basecamp, Expedition and scene demos build. Their mesh descriptions use `SetNumIndices` and no
  `bFastBuild`. Win64, Mac and Linux non-Shipping targets stage `Content/Movies/expedition-sky.webm`
  (837 KB) for the Expedition demo, as upstream. The movie carries a silent Opus track because the 4.27
  WebM player opens only files with both video and audio; `Tools/Expedition/sky.py` adds it.

Editor: `vacuus.ExportSchema` and `vacuus.ExportWidget`. On 4.27 the UMG slots and widgets are read through
their public fields; 4.27 has no getters for them.

Companions in `Integrations/` (copy a companion into the project's `Plugins/` to use it, as upstream says):
- `VaCuusCommonUI` builds on 4.27. 4.27's CommonUI has no Enhanced Input support, so Back keys come from the
  data-table Back action only. Its test sets the stack's protected transition duration by reflection.
- `VaCuusGAS` builds on 4.27. It reads active effects through `GetActiveEffects` with an empty query (the
  container is protected) and the public `StackCount`. 4.27 timers have no `bMaxOncePerFrame`: after a hitch
  a looping timer fires once per elapsed period, and the binding skips the repeats of a frame.
- **`VaCuusMVVM` is not available**: `ModelViewViewModel`, `FieldNotification` and StructUtils do not exist
  in 4.27.

Not part of the 4.27 build: the UE5 tool projects under `Tools/` (Benchmark, ReaderProbe) and the Wasm
target. `Tools/Preview` and `Web/` do not depend on the engine.
`Wasm` is listed in `SupportedTargetPlatforms`, as upstream; UBT 4.27 prints "Unknown platform Wasm" for
it and builds normally.

## What is not built on 4.27

- **Legacy screen drawing on GLES or a multiview texture array** is guarded. The custom
  drawer requires a single 2D layer and does not apply the GLES vertical-axis convention.
- **Automation cases** requiring parallel RHI upload remain guarded.
- **Enhanced Input key profiles** (`UVaCuusInputProfile`), **MSDF glyphs** and the **MVVM companion**: see
  "What 2.4.1 adds on 4.27".

## Behaviour differences on 4.27

- **Texture uploads are always inline**: UE5's async path records a parallel RHI list on a worker. This is
  the same as upstream's `vacuus.AsyncTextureUploadBytes 0`.
- **Input pre-processor registration**: there is no PreGame bucket on 4.27, so the world input processor
  is appended to Slate's single pre-processor list.
- **Virtual keyboard**: VaCuus uses the platform's native predicate by default. On 4.27,
  `vacuus.AllowVirtualKeyboard 1` also enables VaCuus's keyboard route for desktop testing.
  Reopening or switching fields creates a fresh entry and retires the old one. VaCuus
  shows the keyboard only while the widget holds Slate focus: a widget bound to a player
  needs that player's focus, an unbound one any user's. On 4.27,
  the native selection setter converts UTF-16 indices against the current edit value.
  Win64's generic platform text field does not display an OS keyboard.
- **QuickJS stack budget**: 384 KiB on 4.27 Win64 instead of 256 KiB. The prebuilt MSVC 14.29
  library's `JS_CallInternal` frame is 5,024 bytes, against 3,584 to 3,856 bytes from the compilers
  UE5 builds QuickJS with, and the TrailConsole Preact tree exhausted 256 KiB. Android compiles
  QuickJS from source and keeps 256 KiB.
- **Bundle cook dependencies.** A fresh 4.27 cook commandlet reads the DevUI tree once, when
  validating a previously cooked bundle or saving the first one. It uses the same immutable
  index and bytes for every bundle in that process. The cooker compares per-package GUIDs in
  its development asset registry. A receipt under `Saved/VaCuus/BundleCook/<platform>` ties
  the cook GUID to the source package GUID, format and DevUI digest. The plugin writes the
  receipt after a successful package save and completion of asynchronous writes. A missing or
  changed fingerprint triggers an ordinary package recook even with `-IgnoreIniSettingsOutOfDate`.
  The cooker can also recook hard referencers. A loose-only cook has no DevUI tree to fingerprint.
  This applies to bundles included through references or cook directories as well as auto-mounts.
- **Editor and long-running cooks.** Native saves take a snapshot for the target being saved.
  A native iterative session can still skip the package after a loose-only edit. Use a fresh
  cook-by-the-book commandlet for that iteration. A cook-on-the-fly server keeps its snapshot
  and already-served packages until restart. Restart with a fresh sandbox or run a fresh
  cook-by-the-book before serving the edited bundle. On 4.27 an unreadable input or an oversized
  tree aborts the cook process because its savers can report success after an export logs an error.
  Stock 4.27 Win64 and Quest Android use resident bundle payloads.
- **`FUtf8String` / `FAnsiString` properties** (UE5 types) are not bound.
- **The world subsystem's begin-play hook** subscribes to `UWorld::OnWorldBeginPlay` (4.27's
  `UWorldSubsystem` has no `OnWorldBeginPlay`).
- **World panel mips** work as on UE5: `bGenerateMips` is on by default, the render target is trilinear, and the
  sink regenerates the chain after each copy (Hellsplit Arena HSA-11.5). On 4.27:
  - The sink names its copy's extent. A zero `FRHICopyTextureInfo::Size` becomes `CopyResource` on 4.27's D3D11
    (`D3D11Texture.cpp:2728-2733`), which needs equal mip counts. Into a mips-on panel the call was dropped and
    mip 0 stayed clear, which is why the first port had panel mips off.
  - The chain is built by VaCuus's own raster pass (`VaCuusWorldMips.usf`, `VaCuusWorldSink.cpp`) on every RHI,
    not by `FGenerateMips`. Each level is one bilinear tap per texel at its centre in the level above, the point
    UE5's generator samples; the pixel shader is compiled at full precision, because Vulkan on mobile defaults
    pixel shaders to mediump. 4.27's raster generator, the one VaCuus called on mobile before, draws each level
    into a quarter of it: its vertex shader passes the screen rectangle's 0..1 positions straight to
    `SV_Position` (`ComputeGenerateMips.usf:47-51`, `CommonRenderResources.cpp:26-36`). Its compute generator
    writes a UAV into `PF_B8G8R8A8`, which Vulkan does not require to support storage. The desktop tests
    (`VaCuus.World.MipContentGPU` reads mips 1 and 2) run the same pass on D3D11; the Vulkan shader compile and
    image layouts are only exercised on the device.
  - `bAutoGenerateMips` is the only way to give the render target a chain, and with it up the engine
    regenerates the chain in every `UpdateDeferredResource` (`TextureRenderTarget2D.cpp:597-601`), with
    compute on Vulkan. The component raises it only for the resource's creation: a render command enqueued
    right after `InitCustomFormat` lowers it, so on the render thread `InitDynamicRHI` sees it up and every
    later update sees it down. The component keeps the mip state itself and waits on a render command fence
    before raising the flag again. The texture keeps the `UAV` and `GenerateMipCapable` flags it was created
    with; nothing writes through them. A Vulkan device without storage support for `B8G8R8A8` drops the
    storage bit at creation with an engine `ensure` (`VulkanTexture.cpp:431-435`, `:439-443` in the Oculus
    fork). A fresh destination's lower levels are cleared by the sink.
  - The sink's graphs run in a bare render command, so each holds an `FMemMark`: 4.27's RDG keeps its
    bookkeeping on `FMemStack` and pushes no mark of its own.
  - 4.27 counts the chain as `CeilToInt(Log2(max side))` (`TextureRenderTarget2D.cpp:46-48`). For a
    power-of-two longer side that is one level short of UE5's `FloorLog2 + 1`: a 128 x 64 panel has 7 mips,
    not 8. A panel whose longer side is 2 or less has no chain.
- **The model layer holds bound structs by plain pointer** (`TVaCuusThreadSafeStrongPtr`). It takes and drops them
  on the UI thread, and 4.27's `TStrongObjectPtr` is game-thread-only. Native USTRUCTs are never collected; a
  Blueprint user struct bound as a model must be kept alive by its owner.
- **The world panel material** `/VaCuus/UE4/M_VaCuusWorldPanel` adds `VaCuusIgnoreExposure` (default 1). It
  divides the panel's emissive by the scene exposure (`EyeAdaptation`), so UI brightness does not follow auto
  or fixed exposure. The tonemapper curve still applies, because a material in the world cannot skip it. Set
  the parameter to 0 for upstream's behaviour, where the panel takes part in scene exposure.

## Fixes that apply to both engines

- **Bundle format and fixtures.** The packer enforces the loader's 65,536-entry limit before
  reading files. UE5 propagates a failed pack through the save archive. Bundle automation
  uses private writable fixture roots, restores mount records and order, and preserves the
  presence and exact text of the demo-pack setting. These defects also affected UE5.

- **QuickJS string release in C.** The four void string-free functions call their void helper directly.
  This avoids MSVC's diagnostic for a return statement with an expression in a void C function.

- **The blank first frame on world panels.** `UpdateRenderTarget` now runs the new target's one-time deferred
  clear (`FlushDeferredResourceUpdate`) inside the render command that hands the target to the sink, before
  any frame lands. Otherwise the next scene render could clear the frames the UI thread had already
  published, and a static document stayed blank. This was reported by CrazySpecOps on 1.1.0, is still
  present in 1.5.0, and reproduced on 4.27 with `m1_hud.rml`.

- **The virtual keyboard after focus loss.** 2.4.1 checks Slate focus only for a widget bound to a player,
  so an unbound widget showed the keyboard again on the tick after `OnFocusLost` retracted it. An unbound
  widget now needs any user's focus, as its IME surface does. The 1.5 port had this fix (1c0ec44); the
  2.4.1 merge dropped it and the fork's keyboard test caught it.

- **The Expedition movie's silent audio track** (see "What 2.4.1 adds on 4.27") is in the asset both
  engines use. UE5 plays it as before.

- **`VaCuus.Font.MissingGlyph` uses unassigned code points** (U+0378, U+0379, U+0380 to U+0383) instead
  of Cyrillic. A face a project registered stays loaded for the process, and HSA's fallback Open Sans
  covers Cyrillic, so the test failed when it ran after HSA's panel tests in one editor. No face maps an
  unassigned code point.

- **Each test starts without an idle UI thread** (`Tests/VaCuusTestIsolation.cpp`). A game session's panel
  starts the UI thread and it outlives the session, so the tests that boot RmlUi on the game thread failed
  their "RmlUi is down" check when a project's PIE panel test ran just before them in one editor. Before
  each test the framework's `PreTestingEvent` stops a UI thread that has no views.

## API differences on 4.27

- `FVaCuusJsValue::Number` is C++-only, because UE 4.27 Blueprint has no `double`. Blueprint reads the value
  through `String`, which `MakeNumber` also fills on 4.x.
- Reflected object members are raw pointers instead of `TObjectPtr` on both engines (UE5's header tool
  accepts raw pointers silently by default). Container `IsEmpty()` calls became `Num() == 0`.
- `UVaCuusView::InputProfile` is a raw pointer for the same reason.
- `FMath::IsNearlyEqual` comparisons in tests cast float rotations to `double`; 4.27 rotators are float.

## How the differences are expressed

### Build.cs

UBT defines `UE_4_<minor>_OR_LATER` (4.27) and `UE_5_<minor>_OR_LATER` (UE5) for rules files.
Constraints of UBT 4.27:

- rules compile as C# 5: no `$"..."` interpolation (use `string.Format`);
- no `CppCompileWarningSettings`, `bWarningsAsErrors` or `CStandard`; the warning switches are
  `bEnableUndefinedIdentifierWarnings` and `ShadowVariableWarningLevel`;
- C++17 is the newest standard (`CppStandardVersion.Latest` is also C++17 on Android), and modules default
  to C++14, so every VaCuus module sets C++17 on 4.x;
- `FileReference` lives in `Tools.DotNETCommon` (UE5: `EpicGames.Core`);
- a module's `Internal/` folder is not on dependents' include paths (VaCuus adds it);
- `VaCuusRender` turns `bEnforceIWYU` off, because its compiled-out files put the version header ahead of
  their own header;
- `VaCuusRender` adds the engine's `Renderer/Private` folder to its include path for the after-tonemap pass
  (`PostProcess/PostProcessMaterial.h`, `ScreenPass.h`);
- the `CommonUI` and `GAS` companions set C++17 like the plugin's modules.

Android on 4.27 uses NDK r21 (clang 9) and compiles `.c` files as gnu11. Clang 9 has no `deprecated-copy`
warning group, so the vector relays also ignore `-Wunknown-warning-option` (`VaCuusRml/gen_relays.sh`).

### Reflected declarations (UnrealHeaderTool)

The two header tools differ:

- **UHT 4.27** pre-scans each reflected header. A `#if` it cannot evaluate (anything except `0`, `1`, `CPP`,
  `!CPP`, `WITH_EDITOR`, `WITH_EDITORONLY_DATA`, `WITH_HOT_RELOAD`) has its whole block stripped, at file
  scope and inside types, so the parser never sees it. But a line inside such a block that **starts** with
  `UPROPERTY`, `UFUNCTION`, `USTRUCT`, `UCLASS`, `UENUM`, `UINTERFACE` or `UDELEGATE` is an error.
- **UE5's UHT** evaluates `UE_VERSION_OLDER_THAN` / `UE_VERSION_NEWER_THAN` itself.

So a reflected member that exists only on UE5 is written like this; `public:` keeps the line from starting
with the macro (use the access level of the surrounding section):

```cpp
#if !UE_VERSION_OLDER_THAN(5, 0, 0)
	public: UPROPERTY(EditAnywhere, Category = "Test")
	FUtf8String Utf8Note;
#endif
```

A reflected member that must exist on 4.27 cannot be version-gated. Write it in a form both header tools
accept instead (for example a raw object pointer instead of `TObjectPtr`).

### C++ seams

- `Source/VaCuus/Public/VaCuusLegacyEngineCompat.h` is included from `VaCuusDefines.h` and is empty on UE5
  except for `VaCuusGetElementSize`. On 4.x it gives the UE5 names the plugin uses as plain C++:
  - `FVector2f`, `FVector3f`, `FVector4f` and `FMatrix44f`, aliasing 4.27's single-precision types;
  - `TObjectPtr`, `FTSTicker` (over `FTicker`) and `UE::Tasks` (over the task graph);
  - `TSpscQueue` / `TMpscQueue` (over `TQueue`) and `FXxHash64Builder` (a stand-in stream hash over CityHash,
    used only for the frame-change check);
  - `EAllowShrinking`, `UE_JOIN`, `UE_SMALL_NUMBER`, `UE_PI`, `UE_DOUBLE_PI`, `UE_SOURCE_LOCATION` and
    `UE_INLINE_GENERATED_CPP_BY_NAME`;
  - `FQuat4f`, aliasing 4.27's `FQuat`.
- `Source/VaCuusRender/Public/VaCuusLegacyRHICompat.h` has the replay path's RHI helpers, with one
  signature on both engines:
  - an `FRHITextureCreateDesc` builder for 4.x, plus `CreateTexture`;
  - vertex and index buffers from arrays, as distinct 4.27 types;
  - `GetTextureDesc`, `GetSizeXY`, `CalcTexturePlatformSize` and the `VaCuusTexCreate` flag names;
  - `WaitForGPU` and `LockTextureReadback` for the tests' GPU readbacks.

  Shader parameters use 4.27's `SetShaderParameters(RHICmdList, Shader, ShaderRHI, Params)`; the stencil
  reference is set after the PSO.
- Patches to the vendored RmlUi, all engine-agnostic:
  - `TransformPrimitive.h` suppresses MSVC C4582/C4583 around its union (4.27 makes them errors);
  - `DataModelHandle.h` and `DataVariable.h` compare pointers with `!= nullptr` (C4800);
  - the `FontGlyph` member-count guard in `FontFaceHandleDefault.cpp` is C++20-only;
  - `ObserverPtr.h` adds `operator!=` when the compiler cannot rewrite it from `operator==` (C++17).

## Verification on 4.27

- 2.4.1 merge (2026-12-20). The host editor (Win64, launcher 4.27) builds VaCuus with the
  CommonUI and GAS companions: zero errors, zero warnings. In one hidden `-RenderOffscreen` run
  all 412 VaCuus cases passed, upstream's new tests included; 35 passed with fixture warnings
  (documents without a font family, deliberately missing files, the inline-mode notice). The
  host builds for Android arm64 on UEQuest with both companions: zero errors, one third-party
  pragma message from rlottie's miniz. Device execution on Quest was not run.
- In HSA (Hellsplit Arena, UE 4.27), Hellsplit_ArenaEditor builds with no errors or warnings. One hidden
  editor ran HSA's 23 Hellplacer panel tests (PIE) and then the 410 VaCuus cases HSA loads (it does not
  enable the companions): all 433 passed. That run first exposed the two test-isolation fixes above
  (`MissingGlyph`, the idle UI thread).

- Bundle review of `ea08f39`. The Win64 editor, Win64 Development game and Quest arm64
  game built with zero errors. The 104-case Win64 run covers bundle, JS, vector, shadow,
  document-seam and reference HUD tests. The native regression saves the same asset before
  and after a public PIE mount attempt. One case-only filename subcheck requires a
  case-sensitive filesystem.
- `Tools/ue427_test_bundle_cook.py` runs eleven real cook processes in a disposable
  Windows project. Missing and changed fingerprints each rebuilt the manually included
  bundle with ini checks disabled and preserved the unrelated map. An unchanged iteration
  kept the export. A locked input failed the cook and preserved the prior receipt and bytes.
  The suite also checks loose-only iteration, concurrent full-load save, and an alternate
  saver diff-only comparison of the bundle.
- The packaged Win64 Development proof mounted 18 entries (242,902 bytes), rendered the
  document, and executed the edited external script. Five document/resource opens and one
  script read came from the bundle, with zero loose reads. The proof RML and JS were absent
  as standalone files from both the pak index and the staged tree. Quest verification covers
  native compilation and linking.

- JavaScript review. All 122 selected Win64 editor cases passed. The suite exercises
  the callable and diagnostic watchdogs, Windows rooted-module rejection, transient
  bundle and loose reads, and exact console level, category and log scope. The watchdog,
  module-root restrictions, and shared ownership and test-lifetime fixes apply to both
  engines. The two v142 archive builds produced SHA-256
  `fe5b78586f076521b1dc2647db240af1a6c33d9686abc7bbf16a5fa2970c38f9`.
  A v142-linked smoke program evaluated JavaScript. The Win64 editor and the Quest arm64
  game linked with zero errors and no new VaCuus warnings. The game ELF has zero
  exported `JS_*` symbols, down from 253. The QuickJS runtime and evaluator are local
  hidden symbols. In a Win64 Shipping package with no configured bundle, the pak
  contained the proof document, its external `.mjs` entry and its imported `.js`
  dependency. The pak index contained no DevUI test files or proof bundle.
  The inspected `.work/evidence/rv05-shipping.png` shows the caption written by
  the imported module on a teal bar over a dark background. Quest device
  execution remains unverified.

- Screen-host review. Win64 editor and Quest arm64 built with zero errors and no new
  VaCuus warnings. The 63-case screen, world, and input run and nine additional
  loading-thread, document, and lifetime cases passed. One Slate capture subcheck
  was skipped because 4.27 notifies the widget on forced capture release. The new
  Slate batch test drops the caller reference before render submission. The GPU
  test checks rectangular clipping, premultiplied fade, and HDR glass gating.
  The keyboard test exercises routed focus, a field switch, callbacks to a retired
  entry, and UTF-16 selection across a surrogate pair in both directions. Keeping
  the selection endpoints together fixes a shared IME range collapse on both engines.
  The inspected `.work/evidence/rv04-retainer-final.png` shows a half-opacity panel
  at the Retainer Box's expected window offset with deferred rendering enabled.
  `.work/evidence/rv04-screen.png` shows the viewport UMG document and its backdrop
  blur. Quest native keyboard and macOS fixture execution remain unverified.

- Glass review. All 26 Win64 glass and composite cases passed with zero build errors
  and no new VaCuus warnings. The D3D11 probe exercised a target with SRV creation
  disabled, HDR suppression, the multiview array guard, inset scene bounds, offscreen
  cropping, and both sRGB and editor float output. `VaCuusGlassBlurTargetTest.cpp` compiled
  as a standalone UE5.8.4 non-unity translation unit. The Quest arm64 target linked
  with zero errors. The inspected `.work/evidence/rv03-glass.png` shows the public screen
  widget using the D3D11 bounded copy path for two blur panes and a sharp control.
  Vulkan and the native Quest compositor remain unverified at runtime.

- Material review. Win64 editor and Quest arm64 linked with zero errors and no new
  VaCuus warnings. All 29 Win64 D3D11 cases passed. New GPU probes cover a complete
  preview-material shader map missing the VaCuus pair, consecutive draws with a shared
  pixel shader and distinct vertex shaders, the depth and world-position outputs of the
  synthetic view, and a custom vertex interpolator. The shared pipeline cache now keys
  both shader stages. The shared missing-material warning expires with the replay entry,
  and Python authoring executes its connections and saves under optimized Python as well.
  The inspected `.work/evidence/rv02-material.png` shows translucent, additive, opaque,
  and textured cells, the stripe pattern, and the gold nine-slice borders. Quest Vulkan
  runtime pixels and cooked shader permutations remain unverified.

- Full-port demo stage. The Win64 editor and Quest arm64 game targets built with zero
  errors and no new VaCuus warnings. All 21 game smoke cases passed across the initial
  sweep and the focused rerun. The world demo reported its render-target copy and
  applied the decode setting. The interactive world demo passed all 16 input
  assertions. The full test sweep reported 350 passes and one RefHud timing failure
  while game smokes were running. The same test passed on its own. The opt-in
  `Proof.LiveReload.PIE` test passed with an external stylesheet edit. The inspected
  before and after screenshots show the HUD's background changing to navy.
  Under `.work/evidence`, `07-demo-glass.png` shows the rounded and square blur panes
  and a sharp control. `07-demo-material.png` shows the four material cells and rounded
  nine-slice borders. `07-demo-textures.png` shows both live scene captures and the
  blue static icon. `07-demo-umg.png` and `07-demo-world.png` show the HUD composited
  on screen and on the world panel.

- Original bundle stage at `ea08f39`. An unchanged iterative cook kept the existing bundle. Editing only
  the loose JavaScript changed the tree fingerprint, invalidated the sandbox, and repacked the
  bundle. A packaged Win64 Development game mounted it and rendered the bundled document.
  `UnrealPak -List` and the staged filesystem confirmed the proof RML and JavaScript had no
  standalone copies. The game served five document/resource opens and one script read from the
  bundle, with zero loose reads. The edited script logged its new marker in the packaged game.
  `.work/evidence/06-cooked-bundle.png` shows the bundled script's text over the game scene.
  All 15 focused editor tests passed, including internal pack, mount, unmount race, live-reload
  shadowing, script reads, vector resources, and the official BLAKE3 unkeyed vectors. The Win64
  editor and game builds had zero errors and no new VaCuus warnings.

- Full-port JavaScript stage. All 80 focused Win64 editor tests passed. The Win64 editor and
  Quest arm64 game target built with zero errors and no new VaCuus warnings. The tests cover
  the DOM, script lifecycle, timers, imports, routing, errors, and the reference HUD. The
  transient bundle script test exercises bundle and loose reads independently of cooking. Quest runtime remains unverified.

- Full-port screen host stage. A Win64 game run showed a `UVaCuusWidget` document over moving
  colored scene tiles. The inspected `.work/evidence/04-screen.png` and
  `.work/evidence/04-screen-later.png` show sharp tiles in the left pane and blur in the right,
  with the colors changing under both panes between captures. The focused editor tests cover
  the Slate loading thread, UMG lifecycle, input, text and virtual keyboard routing, model and
  document lifetime, and GPU composite. All 43 passed. The editor build had zero errors and
  no new VaCuus warnings. The tests simulate keyboard interaction on Win64. A native
  Quest keyboard and teardown during an in-flight Slate draw remain unverified.

- Full-port glass stage. All 23 glass tests passed on Win64 D3D11 with direct sampling
  and with the bounded-copy path forced. The editor GPU capture
  `.work/evidence/03-glass-checker.png` shows the sharp checker on the left and
  its full-opacity blur on the right. The opacity probe also inverted the source
  between publishes and verified the idle draw. Win64 editor and Quest arm64 builds
  completed with zero errors and no new VaCuus warnings.

- Full-port material stage. The Win64 editor and UEQuest Android arm64 game target built with
  zero errors and no new VaCuus warnings. All 25 targeted decorator, material-box, and registry
  tests passed on D3D11, including the previously deferred registry cleanup case. In the Win64
  game the world-panel demo showed colored blend cells, the textured fill and striped material,
  and rounded corners on the nine-slice rectangles and borders. Evidence is under
  `.work/evidence/02-materials-screen.png` and `.work/evidence/02-materials-panel.png`.
  The game logged cold shader-map misses during startup before the materials appeared.
  The Android check covered compilation and linking. Quest pixels and cooked Vulkan
  material permutations remain unverified.

- Harness review, Win64 D3D11. The initial full-port count of 160 was from the pre-guard
  run. It reported 159 passes, including one missing companion-plugin fixture, and one
  failure loading the UE5 material asset. The material port restored both world-cleanup
  cycles with an authored 4.27 fixture. At the review revision the full suite completed
  351 cases. It checked 349 passes, reported one fixture-only pass for the absent companion
  plugin, and failed the decoder case because the launcher omits the IDAT prefix from
  its libpng diagnostic. The bundle case-fold and Slate capture cases each skipped one
  subcheck. After correcting the diagnostic, all 62 focused cases passed, including
  both requested world-mip settings, world cleanup, and the production string-table bridge.
  D3D11 reports logical texture byte estimates. An isolated Clang syntax check passed with
  the UE5.8 ThreadSanitizer allocator wrapper. The full UE5 editor was outside this check.

- 2026-11-27, Win64 editor (launcher UE 4.27.2, MSVC 14.44): all five modules build, 0 errors, 0 warnings.
- 2026-11-27, Android arm64 game target (Oculus 4.27 fork, NDK r21e): builds, 0 errors, 1 warning
  (rlottie's miniz file I/O notice).
- 2026-11-27, Win64 game (`-game -RenderOffscreen`, launcher 4.27). A world panel shows `m1_hud.rml` (images,
  transforms, clip masks: 100 draws per frame).
- 2026-11-27, Win64 game, interaction test. A test document has a button bound to a model:
  - a ray from the camera is converted to panel pixels and sent as `MouseMove`/`MouseButton` through
    `UVaCuusView::SendInput`;
  - two clicks arrive as `OnModelWrite` (`ButtonRequest = 'press'`), the game updates the model, and the
    panel redraws `Clicks: 2` with the button in its hover state.
- Pending: PCVR, a Quest device run, and a UE5 regression build.

### Review round 2 (2026-11-27)

What changed after the second independent review, and what is still not verified:

- **UE5 regressions removed.** The 4.27 bundle marker is no longer shipped (broad UE5 cooks
  packed the DevUI tree twice); JS imports reject `:` only on Windows. The keyboard post-blur test
  sends its late push from the entry active at dismissal again, as upstream did.
- **Thread-safe ownership.** On 4.27 Win64 a default `TSharedPtr`/`TSharedRef` is NOT thread-safe
  (`ESPMode::Fast` is `NotThreadSafe` where memory is strongly ordered; UE5's default is
  `ThreadSafe`). Every shared object whose references are copied or dropped on two threads names
  `ESPMode::ThreadSafe`, which is the same type on UE5: `FVaCuusElementBoundsQuery` (`vacuus.Click`),
  `FVaCuusBoundModel` (game thread view, UI thread bind), the style and texture snapshots (built on
  the game thread, installed on the UI thread) and the recorder's `FVaCuusTextureDecodeSink` (copied
  per launch, dropped by the decode workers). New shared types that cross threads must do the same.
- **Android keyboard (4.27).** A field switch dismisses the keyboard, and any later show waits until
  250 ms after the last dismiss (`vacuus.DeferVirtualKeyboardSwitch`), whether the next field comes
  directly, as a third field inside the window, or after a blur. The platform's own hide event is not
  awaited, so a Java hide running more than 50 ms late can still race; a selection is re-applied against the text
  push that follows it within 250 ms. Desktop-simulated only: **no Quest keyboard run**.
- **Glass on D3D12.** The bounded copy path accepts D3D12; checked on a real D3D12 swapchain.
- **Shipping staging.** The project Game ini files are makefile inputs, so editing
  `BundleAssetPath` regenerates the receipt; checked with three Shipping builds.
- **Composite gamma.** A non-default display gamma applies Slate's `2.2/DisplayGamma` curve. A
  renderer that disables gamma correction (`FWidgetRenderer` with `bGammaCorrect=false`) is not
  visible to the 4.27 custom element and is **not handled**.
- **Retainers.** The draw origin comes from the nearest retainer that is retaining. A retainer that
  falls back after an invalid size is not detected (its target is zero-sized or oversized).
- **Materials.** Up to 16 interpolator pairs on 4.27, which is the engine's own limit: the material
  translator rejects more before VaCuus compiles anything (the shader's `#error` is only a backstop).
  **No probe material with more than eight pairs** exists yet.
- **Demos (engine-agnostic fixes, visible on UE5 too).** Delayed spawns are cancellable (also by the
  game world's tear-down) and cannot overwrite a live panel; world tear-down
  listeners compare the world; module shutdown removes demo tickers, the shot demos' frame hooks, the smoke's key binding, launch
  hooks and demo state;
  a failed scene-capture spawn rolls back; the world-input smoke binds its ear once and requires all
  16 assertions; document numbers are bounded before the `int32` conversion.
- **Automation cannot observe the original level of an expected warning or error** on either
  engine: the framework re-logs a matched expectation at Verbose before output devices see it
  (4.27 observed; UE5.8 AutomationTest.cpp:294-321). Tests check the category on the re-logged line.
- **macOS IME fixtures** show their window when windowed and expect one or more activation errors
  under `-RenderOffscreen`. **Not run** (no macOS host).
- **4.27 engine bug: small JPEG encodes overrun their buffer.** `FJpegImageWrapper::CompressTurbo`
  allocates `RawData.Num()` bytes but passes `TJFLAG_NOREALLOC`, so TurboJPEG writes up to
  `tjBufSize()` bytes (UE5 allocates `tjBufSize`). The recorder test's 8x8 probe JPEG overwrote
  the next heap block (RmlUi's default computed values), which crashed `Rml::Shutdown` or hung the
  editor's exit depending on test order. The 4.27 probe is 64x64 and the helper refuses smaller
  sizes. VaCuus encodes no JPEG at runtime; game code on 4.27 should not compress images smaller
  than about 45x45 through `IImageWrapper` JPEG.
