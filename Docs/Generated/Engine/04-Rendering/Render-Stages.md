# Render Pipeline & Stages

A frame is drawn by a handful of **render stages**: small, independent passes such as "draw the shadow map" or "tonemap the image". Stages never call each other. Each one declares what data it **writes**, **reads** or **modifies**, and the `RenderPipeline` works out the order from those declarations.

> **In one sentence:** stages hand each other typed data packets ("contracts") through a per-view blackboard, and the pipeline sorts the stages so every packet is written before anyone reads it.

## A frame at a glance

Rounded boxes are stages, and the parallelograms between them are the data contracts they pass along.

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    Shadow(["ShadowRenderStage"]) --> SMD[/"SceneLightingData<br/>lights + shadow maps"/]
    Prepass(["DepthPrepassStage"]) --> SDD[/"SceneDepthData<br/>depth"/]
    SDD --> AO(["AmbientOcclusionStage"])
    AO --> AOD[/"AmbientOcclusionData<br/>visibility"/]
    SMD --> Irr(["IrradianceProbeStage"])
    Irr --> SID[/"SceneIrradianceData<br/>probe light + visibility"/]
    SID --> Refl(["ReflectionProbeStage"])
    Refl --> SRD[/"SceneReflectionData<br/>probe cubes"/]
    SMD --> Forward(["ForwardRenderStage"])
    SDD --> Forward
    AOD --> Forward
    SID --> Forward
    SRD --> Forward
    Forward --> SCD[/"SceneColourData<br/>HDR colour + depth"/]
    SCD --> Post(["PostProcessRenderStage"])
    Post --> TCD[/"TonemappedColourData<br/>8-bit colour + depth"/]
    TCD --> AA(["AntiAliasingStage"])
    AA --> DCD[/"DisplayColourData<br/>8-bit colour + depth"/]
    DCD --> View(["DebugViewStage<br/>(modifies)"])
    View --> Debug(["DebugDrawRenderStage<br/>(modifies)"])
    Debug --> Outline(["OutlineRenderStage<br/>(modifies, Editor only)"])
    Outline --> DCD2[/"DisplayColourData<br/>+ debug lines and outlines"/]
    DCD2 --> ImGui(["ImGuiRenderStage"])
    DCD2 --> Final(["FinalRenderTargetStage<br/>(Game only)"])
    Pick(["PickRenderStage<br/>(only on a click or drop)"])
```

`ReflectionProbeStage` also reads `SceneLightingData`, `DebugViewStage` reads `AmbientOcclusionData` for its debug view, and `OutlineRenderStage` reads `SceneDepthData`; those edges are left out to keep the picture readable. `PickRenderStage` stands apart because it uses no contracts. It renders from the scene alone and hands its result straight back to the Editor (see [Picking](#pickrenderstage)).

The order the pipeline settles on is logged when it compiles, e.g. in the Editor:

```
Render pipeline: ShadowRenderStage -> DepthPrepassStage -> AmbientOcclusionStage -> IrradianceProbeStage -> ReflectionProbeStage -> ForwardRenderStage -> PostProcessRenderStage -> AntiAliasingStage -> DebugViewStage -> PickRenderStage -> DebugDrawRenderStage -> OutlineRenderStage -> ImGuiRenderStage
```

## The pieces

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    RE["RenderEngine"] -->|owns| RP["RenderPipeline"]
    RE -->|owns| MV
    RP -->|"owns, in add order"| Stages["IRenderStage x N"]
    RP -->|"Render(view, scene)"| Ctx["RenderContext<br/>(one per view render)"]
    Ctx -->|"View, Scene, DeltaTime,<br/>FrameIndex"| Stages
    subgraph MV["main RenderView"]
        Frame["frame blackboard<br/>(cleared every render)"]
        Persist["persistent blackboard<br/>(lives as long as the view)"]
    end
    Stages -.->|"ports: Get / Publish"| Frame
    Stages -.->|"Persistent()"| Persist
```

| Piece | File | What it is |
|---|---|---|
| `IRenderStage` | `Graphics/RenderStage.h` | A pass: `Initialize()`, `Setup(builder)` to declare its data, `Render(context)` to draw. The header has a step-by-step guide to writing one. |
| Data contract | `Graphics/RenderData/*.h` | A small struct of handles and values deriving `RenderStageData<T>`, e.g. `SceneLightingData { LightBuffer, ShadowBuffer, DirectionalShadowMap, PointShadowCubes }`. One header each, so readers depend on the data, not on the stage that makes it. |
| Port | `Graphics/RenderPorts.h` | What `Setup()` hands back: `RenderInput<T>` (`Get`/`TryGet`), `RenderOutput<T>` (`Publish`), `RenderInOut<T>`. A stage can only touch data it declared. |
| `RenderPipeline` | `Graphics/RenderPipeline.h/.cpp` | Owns the stages; compiles the declarations when stages change, then runs them in order for a view. |
| `RenderView` | `Graphics/RenderView.h` | One point of view: camera, viewport size, target, lighting (`Scene` or `Uniform`), auto-exposure and exposure compensation, pick request, and two blackboards. See [Engine-Graphics-Layer.md](Engine-Graphics-Layer.md#views). |
| `RenderContext` | `Graphics/RenderContext.h` | What a stage gets while rendering one view: the view's inputs (read-only), the `RenderScene` being drawn, `DeltaTime`, `FrameIndex` (the same for every view in a frame), `WorkCounts` (`RenderWorkCounts`: where a stage counts the probe and shadow work a scene change caused, shown in the status bar's [frame stats](../07-Editor/Status-Bar-And-Settings.md)), `Persistent()` (this view's state across frames) and `ScenePersistent()` (this scene's state across frames, shared by every view that renders it). |

## How the order is worked out

`CompileRenderPipeline()` (`RenderPipelineCompiler.cpp`) reads every stage's declarations and applies a few rules:

| Declaration | Meaning | Ordering rule |
|---|---|---|
| `Writes<T>()` | Produces a new `T` | Runs **first** for that contract. Exactly one writer per contract. |
| `Modifies<T>()` | Changes an existing `T` in place (e.g. draws into its target) | After the writer, **before** any reader. Several modifiers run in the order they were added. |
| `Reads<T>()` | Needs `T` | After the writer and all modifiers. |
| `ReadsOptional<T>()` | Uses `T` if it exists (`TryGet`) | Same as `Reads`, but no error if nobody writes it. |
| `RunsIn(MainOnly)` | Skip secondary views (camera previews) | Not an ordering rule; a filter applied at render time. |

Stages with no dependency between them keep the order they were added in.

**What it catches** (logged, and the pipeline asserts):
- a contract written by more than one stage;
- a stage that reads or modifies a contract nobody writes;
- a stage that runs in every view depending on a contract whose writer is `MainOnly` (it would be missing in camera previews).

## Views: main and secondary

Every render is for one `RenderView`. There are two kinds:

| | Main view | Secondary view |
|---|---|---|
| What it is | The picture shown to the user | An extra picture, e.g. a `CameraComponent` preview or a `ViewCapture` |
| Scene | The active scene's (`RenderEngine::GetMainScene`) | Any `RenderScene`, passed in |
| Rendered by | `RenderEngine::Render()` once per frame | `RenderEngine::RenderSecondaryView()`, on request |
| `MainOnly` stages | Run | Skipped (`PickRenderStage`, `ImGuiRenderStage`, `FinalRenderTargetStage`) |
| Eye adaptation | Adapts smoothly over time | Exposes instantly |

Because stage objects are shared by every view, anything that must carry over between frames *for one view* (like eye-adaptation history) goes in `context.Persistent()`, not in a stage member. Anything that belongs to *the scene*, whichever view draws it (like the shadow maps), goes in `context.ScenePersistent()`.

Work that should happen once a frame per scene, whichever view draws it first, compares `context.FrameIndex` with the frame it last did it in (the probe stages do). `RenderEngine` advances the index after the main view renders, so secondary views rendered earlier in the frame share it.

## The stages

| Stage | Declares | Views | In one line |
|---|---|---|---|
| `ShadowRenderStage` | writes `SceneLightingData` | all | Uploads the scene's lights, and renders their shadow maps when the scene or a light has changed. |
| `DepthPrepassStage` | writes `SceneDepthData` | all | Draws the depth of everything that isn't blended, before any shading. |
| `AmbientOcclusionStage` | reads `SceneDepthData`, writes `AmbientOcclusionData` | all | GTAO from that depth, in three compute passes. |
| `IrradianceProbeStage` | reads `SceneLightingData`, writes `SceneIrradianceData` | all | Captures and relights the scene's grid of irradiance probes, within budgets. |
| `ReflectionProbeStage` | reads `SceneLightingData`, `SceneIrradianceData`, writes `SceneReflectionData` | all | Captures, relights and prefilters the scene's reflection probes. |
| `ForwardRenderStage` | reads `SceneLightingData`, `SceneDepthData`, `AmbientOcclusionData`, `SceneIrradianceData`, `SceneReflectionData`, writes `SceneColourData` | all | Draws every visible object, lit, into an HDR target, over the prepass's depth. |
| `PostProcessRenderStage` | reads `SceneColourData`, writes `TonemappedColourData` | all | Eye adaptation, ACES tonemapping, sRGB encode to 8-bit. |
| `AntiAliasingStage` | reads `TonemappedColourData`, writes `DisplayColourData` | all | Smooths jagged edges into the view's target: FXAA in one pass, or SMAA in three. |
| `DebugViewStage` | reads `AmbientOcclusionData`, modifies `DisplayColourData` | all | With `RenderView::Debug` at `AmbientOcclusion`, overwrites the image with the ambient occlusion alone. |
| `PickRenderStage` | nothing | main | On a click or drop, finds the object under one pixel and the depth there. |
| `DebugDrawRenderStage` | modifies `DisplayColourData` | all | Draws debug lines on top, after tonemapping. Not in Retail builds. |
| `OutlineRenderStage` | reads `SceneDepthData`, modifies `DisplayColourData` | all (draws only for a view with outlines) | Draws lines around the outer edge of objects a view asks for, over the debug lines. Added by the Editor, for its selection. |
| `ImGuiRenderStage` | Editor: reads `DisplayColourData`; Game: modifies it | main | Draws ImGui. Added by the app, not the engine. |
| `FinalRenderTargetStage` | reads `DisplayColourData` | main | Game only: copies the finished image to the back buffer. |

The engine adds Shadow, DepthPrepass, AmbientOcclusion, IrradianceProbe, ReflectionProbe, Forward, PostProcess, AntiAliasing, DebugView, Pick and (outside Retail) DebugDraw in `RenderEngine::Initialize()`. DebugView and DebugDraw both modify `DisplayColourData`, so they run in the order they're added: the debug view first, or it would cover the debug lines. The Editor adds `OutlineRenderStage`, then `ImGuiRenderStage(withEditor = true)`: added after DebugDraw and modifying the same contract, the outline goes over the debug lines, and ImGui after both. The Game adds `ImGuiRenderStage` and `FinalRenderTargetStage`.

### `ShadowRenderStage`

Turns the scene's lights into what shading reads. Everything it makes is kept **per scene**, in the scene's persistent state (`RenderScene`), so a thumbnail's scene and the editor's each have their own.

- **The light buffer** (`LightBufferLayout`, `b2`): every light, up to `k_maxLights` (16), with its type, position, direction, range, colour, strength and `ShadowIndex` (which of its type's maps it casts into; −1 for none). Uploaded **by every view, every time it runs**, since it's small. Lights past 16 are left out.
- **Which lights cast shadows:** the first directional light, and the first `k_maxShadowedPointLights` (8) point lights, in scene order. One helper (`ShadowAssigner`) decides it for both the light buffer and the shadow rendering, so the indices the shaders read are the maps that were rendered. Point lights past the 8th still light the scene; a warning is logged once.
- **Each type has its own kind of map:**

| Type | Map | Fitted to |
|---|---|---|
| Directional | A 4096² 2D depth map (64 MB) | The **Static** casters' bounds as seen from the light (their draws' corners, not their looser world boxes), with 5% of their extent to spare on each side (`k_fitRoom`), so moving one a little stays inside. It doesn't follow the camera, so it never shimmers as the camera moves. A Movable caster outside the fit casts no sun shadow. |
| Point | One cube of a depth cube array (8 cubes, 512² per face, about 48 MB) | Six 90° views from the light (`CubeMap::CreateFaceView`), from 0.05 m out to its range, one slice each (`Renderer::SetDepthTarget(cubes, cube × 6 + face)`) |

- **Each map has a Static twin.** A second map, and a second cube array, hold the Static casters alone ([`ERenderMobility`](Engine-Graphics-Layer.md#renderobject)). The map the forward pass reads is that one copied (`Renderer::CopyTextureSlice`, far cheaper than drawing them again), with the Movable casters drawn on top. The probe relights read the Static ones (`SceneLightingData::StaticDirectionalShadowMap`, `StaticPointShadowCubes`): Movable objects aren't captured into the probes, so nor are their shadows.

- **`ShadowBuffer`** (`b3`) says how to read them: the sun's view-projection, texel size and normal offset, and per point light the two numbers that turn a distance along a cube face into the depth stored there (`DepthAtInfinity + DepthDistanceScale / distance`, taken from the faces' projection matrix, so the shader uses the same convention that drew them) and its normal offset per metre.
- **The layouts** of both buffers (`LightLayout`, `LightBufferLayout`, `PointShadowLayout`, `ShadowBufferLayout`) and the two limits are in the `GraphicsLayouts` namespace (`Graphics/GraphicsLayouts.h`), not in the stage, since lighting isn't this stage's alone.
- **One way to draw casters:** every view, the sun's and each cube face, goes through `DrawCasters(scene, viewProjection, casters)`, all, Static or Movable ones, which skips objects and draws outside that view (`Frustum`), e.g. everything behind a cube face.
- **Cached per map:** nothing is checked until the scene's revision (`RenderScene::GetRevision`) changes. Then each map is rendered again only where what it shows changed, found by walking the scene's Static and Movable change logs since the revision it was rendered at (`SceneChangeLog::ForEachChangeSince`). Each one remembers the light it was rendered for (its live ID) and that revision (`CachedShadowMap`):

| Map | What's rendered again |
|---|---|
| A point light's cube | **Every face** when its slot now has another light or the light's `GetShadowRevision()` is newer (it moved, changed range or type). Otherwise **only the faces a change is in front of**, within position ± range (`CubeMap::GetFacesSeeing`): a Static change redraws that face's Static casters into the Static cube, and every changed face is copied from there with the Movable casters drawn on top. Faces are cleared one slice at a time (`Renderer::ClearDepthStencilSlice`). |
| The sun's map | **Fitted again, and redrawn whole**, when its light changed in the same way or a Static change leaves the fit (`BoundingBox::Contains`, in the light's view space). A Static change within the fit redraws the Static map; a Movable change within it only copies the Static map again and draws the Movable casters over it. Anything else leaves the map as it is. |

  So moving one point light renders only its cube; moving a Static object renders the faces of the point lights it's in front of and the sun's Static map; and moving a Movable one never redraws a Static caster. In `RenderPerfTest` with its Movable Nanosuit swinging, that's 8 point faces a frame instead of 46.6, and 52 shadow draws instead of 993 with no sun map redrawn (`13729151`, `c395acde`). The `ShadowBuffer` is kept in the scene's state, each map updates its own part, and it's uploaded each time the maps are checked, even if none was rendered: when the last Static caster goes, only its `HasShadows` changes. Slots go to lights in scene order, so removing or retyping a light renders the cubes whose slot moved to another light. A slot no light has any more keeps what it held: if its light gets it back unchanged, it's reused.
- **Each map renders in its own pass** (`Renderer::Begin` to `End`), named `DirectionalShadow` or `PointShadow` in RenderDoc and Optick. A frame that renders no map begins none.
- What it rendered is counted into `RenderContext::WorkCounts` (sun maps, point faces, draws), for the status bar's frame stats.
- A view with `Uniform` lighting ignores the lights, so it doesn't render the maps for it (mesh thumbnails never render one).
- Casters draw with `ERasterizerState::ShadowCaster` (no culling, so thin geometry still casts, plus slope-scaled depth bias), which suits the cube faces' perspective too. `Pixel_ShadowCaster.hlsl` clips cutout materials (leaves, chains), so they cast cut-out shadows.

### `DepthPrepassStage`

Draws the depth of everything that isn't blended before any shading, so ambient occlusion can read it before anything is lit, and so the forward pass shades each pixel once.

- Clears the view's depth and draws opaque and cutout draws with `Vertex_NewRenderer`, the forward pass's vertex shader, so the depths match bit for bit. Opaque draws run **no pixel shader** (`Renderer::UnsetPixelShader`); cutouts run `Pixel_DepthPrepass.hlsl`, which only clips. Blended draws are left out: they don't write depth.
- The same object and submesh culling as the forward pass. Publishes `SceneDepthData { Depth }`.
- In Sponza (Release, now Development; uncapped) it made frames 27% faster, 0.84 to 0.61 ms, since hidden pixels are no longer lit; the extra draws cost the render thread about 0.004 ms.

### `AmbientOcclusionStage`

Ground truth ambient occlusion (GTAO), ported from Intel's XeGTAO, from the prepass's depth: how much creases and corners hide each pixel from the light around it. Three compute passes (`Common/GTAO.hlsli` holds what they share):

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    D["View's depth<br/>(SceneDepthData)"] --> P["Compute_GTAOPrefilterDepths<br/>view-space distance + 4 mips"]
    P --> M["Compute_GTAOMain<br/>horizons in a few directions<br/>per pixel, cosine-weighted"]
    M --> E["Visibility + depth edges<br/>(R8_UNORM)"]
    E --> N["Compute_GTAODenoise<br/>edge-aware 3x3, once or twice"]
    N --> V[/"AmbientOcclusionData<br/>visibility, 1 = open"/]
```

- **Levels** (`EAmbientOcclusion`, `Graphics/AmbientOcclusion.h`): Off, Low, Medium, High, XeGTAO's presets (directions x steps per side 1 x 2, 2 x 2, 3 x 3; Low denoises once, the others twice). `RenderView::AmbientOcclusion`, Engine.ini `[Rendering] AmbientOcclusion`, and the Scene View settings.
- **Differences from XeGTAO:** every texture is read with integer `Load`s at a pixel clamped to the viewport, not sampled by UV, since a view can be the top-left part of a bigger target; normals are made from depth; no bent normals; the noise is fixed per pixel (there's no TAA to average it over frames).
- It needs the view's projection on its own (`RenderCamera::Projection`), to turn depth back into positions. Views with AO Off, `Uniform` lighting or no perspective projection get a **1x1 white texture** instead, and readers clamp the pixel to the texture's size, so they never need to check.
- The working textures (depth mips, visibility, edges) are kept per view and remade when its target changes size.
- Costs 0.29 ms a frame on Medium and 0.44 ms on High in Sponza (Release, now Development; uncapped, a 2050x1280 view).

### Irradiance and reflection probes

Both kinds of probe capture **what surfaces are around them** rarely, and **relight** those captures often, so moving a light costs a compute pass, not draws.

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    subgraph Capture["Capture (draws): when the grid is fitted, or Static objects nearby have changed and settled"]
        direction TB
        C1["ProbeCapture: probes<br/>in batches, each draw<br/>instanced into every<br/>face that sees it.<br/>Pixel_ProbeCapture<br/>packs albedo, normal,<br/>distance, back-face bit"]
        C2["Capture atlas<br/>(RG32_UINT)"]
        C1 --> C2
    end
    subgraph Relight["Relight (compute): while their light is still changing, within a budget"]
        direction TB
        R1["Lights + shadow maps +<br/>last frame's probes<br/>(Common/ProbeLighting.hlsli)"]
        R2["Irradiance: L1<br/>spherical harmonics<br/>Reflection: radiance<br/>cube, prefiltered mips"]
        R1 --> R2
    end
    C2 --> R1
    R2 --> F["ForwardRenderStage:<br/>ambient diffuse<br/>and reflections"]
```

**Only Static objects are captured** ([`ERenderMobility`](Engine-Graphics-Layer.md#renderobject)). Movable ones are lit by the probes and reflect them, but their changes never make the probes capture or relight anything, so a character walking through the scene costs the probes nothing. In `RenderPerfTest` with its movers on, making the moving Nanosuit Movable took a Debug frame from 88 to 28 ms (`8f154084`).

`ProbeCapture` (`Graphics/ProbeCapture.h/.cpp`) captures probes **in batches** of up to 64 (`k_maxBatchFaces`, 384 faces): `BeginBatch(width, height)`, then `AddProbe(position, farDistance, left, top, faceMask)` for each, its six faces side by side at (left, top), then `Flush(scene)`. Flush tests each draw against every face in the batch and draws it **once**, instanced into each face that sees it (`Renderer::DrawIndexedInstanced`, a per-instance stream of face indices). `Vertex_ProbeCapture.hlsl` looks each instance's face up in a table and squeezes it into that face's square of the target, with clip distances at the square's edges. Before batching, a frame's 64 captures took about 4000 draws; batched, `RenderPerfTest`'s probes fill in 66 frames at 478 draws a frame, where they took 109 frames (`81af1c76`). It draws with no culling (`ERasterizerState::NoCull`, so back faces show, clipped at the near and far planes so triangles reaching behind a probe don't show as back faces), and leaves out Movable objects, blended draws, draws smaller than a texel from a probe, and draws no face sees. A face mask captures only some faces again, the others keeping what they had; `GetFacesSeeing(position, box)` says which faces might see a box. Each texel stores the nearest surface (`ProbeSurface`, `Common/Probes.hlsli`): sRGB albedo, an octahedral normal, its distance as a float16, and whether the probe sees its back; 0 is a miss, the sky. The faces are plain look-at views in one of two layouts: the irradiance probes' own (`ProbeCapture::GetFaceBasis`), or `CubeMap`'s for reflection probes, so their texels are a cube's.

### `IrradianceProbeStage`

A grid of probes over the scene, whose light the forward pass uses for ambient diffuse.

- **The grid** (`IrradianceProbeGrid::Fit`): over the bounds of the **Static** render objects (`RenderScene::GetStaticBounds`), padded by a spacing all round, so it doesn't follow what moves. The spacing scales with the scene's size so a tabletop gets as many probes as an atrium: it starts at cbrt(volume / target) and is corrected by the count it gives, within 0.1 to 4 m unless that would pass 8192 probes. Fitted again when those bounds move by more than a spacing. Sponza: 4416 probes, 1.9 m apart.
- **Each probe** captures 6 faces of 8x8 texels (384 samples) into the scene's capture atlas, up to 64 a frame in one batch. Right after, `Compute_ProbeVisibility` builds each one's **visibility map**: an 8x8 octahedral map (`Utils/Math/Octahedral.h`) of the mean and mean squared distance it sees, by direction, with a mirrored 1-texel border so filtering wraps. A probe is **inactive**, its map all 0, when it sees more than 25% back faces (it's inside geometry) or no surface within a spacing of it along each axis (only the surfaces in the cells around a probe read it, so it has nothing to light), as DDGI classifies its probes. The pass also writes whether each is active for the CPU, read back a few frames later without stalling (`Renderer::ReadTexture`), and inactive probes are never relit: 44% of `RenderPerfTest`'s and 35% of Sponza's (`86259e7a`).
- **Relighting** (`Compute_ProbeRelight`, a thread group per probe): each captured surface is lit by the scene's lights past their Static shadow maps and by last frame's probes (so light bounces once more each relight), the sky lights what sees nothing, and back faces give nothing. The 384 values reduce to order-1 spherical harmonics (`Utils/Math/SphericalHarmonics.h`'s conventions), three texture arrays (R, G, B), a probe per texel and a slice per grid layer. Last frame's are a `CopyTexture` of them.
- **Scheduling** is `IrradianceProbeScheduler`'s (`Graphics/IrradianceProbeScheduler.h/.cpp`): which probes to capture and relight, and the grid they're on. It's CPU only, so it's tested without a renderer (`IrradianceProbeSchedulerTests.cpp`); the stage does the GPU work it picks. Once a frame per scene, by whichever view draws it first, for views with `RenderView::GlobalIllumination` and `Scene` lighting (diagram below):
  - **Filling.** When the grid is fitted, the textures are cleared, so probes not captured yet read as inactive and probes not relit yet as black, and every probe waits in the **fill queue**, nearest the camera first; the light fills in from the camera outwards.
  - **Capturing again.** The scheduler walks the scene's Static changes since it last looked (`GetStaticChanges().ForEachChangeSince`). Each change reaches twice its radius, from 2 spacings for a prop to 5 for a wall (`GetRecaptureReach`): two spacings is as far as a visibility map tells distances apart. That reach waits in a `SettlingRegions` until nothing in it has changed for `RecaptureSettleFrames` (8) frames, so dragging an object captures nothing while it moves. Then the captured probes in it (`IrradianceProbeGrid::GetProbesWithin`) join the **recapture queue**, keeping their old captures until then. In `RenderPerfTest`, dragging a character 1.2 m captures 140 probes and one reflection probe 8 frames after it stops, where it had captured 29 probes every frame (`053afff2`).
  - **The two queues take turns**, each nearest the camera first, up to `CapturesPerFrame` (64) a frame, so something changing near the camera every frame can't keep the rest of the grid from filling. The log says when the first fill finishes.
  - **Relighting only while the light is changing.** Each relight bounces the light once more, so after a change a probe **owes** `SettleRelights` (8) relights, then none; with surfaces reflecting about half the light, 8 bounces leave under 0.5% still to arrive, and give the same image as 255. A capture, or a probe turning active or inactive, changes the light everywhere, so every probe owes them. A light changing how it lights the scene (`GetLightChanges()`) only has the probes within 2 spacings of where it reached before and after owe them (`QueueChangedLights`); a directional light reaches every probe.
  - **Each frame's relights**, up to `RelightBudget` (512): the probes just captured, then those around changed lights (the nearest the camera, if there are more than the budget holds), then those within 2 spacings of the camera, then the rest in turn. Only captured, active probes that owe relights are listed, and each pays one. Once none owes any, **nothing is relit**: idle, `RenderPerfTest` relights nothing (`1926f4fe`), where every probe used to be relit in turn forever (0.25 ms a frame in Sponza).
  - The budgets and the probe count are `GlobalIlluminationSettings` (`Graphics/GlobalIllumination.h`), from Engine.ini's `[Rendering]`, owned by `RenderEngine`. What it captured, drew and relit is counted into `RenderContext::WorkCounts`.
- **Publishes** `SceneIrradianceData`: the volume's layout (`GraphicsLayouts::IrradianceVolumeLayout`, `b5`), the SH textures (`t8` to `t10`), the visibility atlas (`t11`), and `IsChanging`, whether probes were relit this frame (`IrradianceProbeScheduler::IsSettling`), which the reflection probes follow; placeholders, and a probe count of 0, for views without global illumination.

How a change reaches the irradiance probes:

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    FIT["Static bounds moved by<br/>more than a spacing:<br/>grid fitted again"] --> FQ["Fill queue: every probe,<br/>nearest the camera first"]
    SC["A Static object changes:<br/>added, removed, moved,<br/>new mesh or mobility"] --> SLOG["Static change log:<br/>where it was and where it is"]
    SLOG --> SET["SettlingRegions: its reach,<br/>2 to 5 spacings, waits until<br/>nothing in it has changed<br/>for 8 frames"]
    SET --> RQ["Recapture queue:<br/>captured probes in reach,<br/>nearest the camera first"]
    FQ --> CAP["Captured: up to 64<br/>a frame in one batch,<br/>the queues in turn"]
    RQ --> CAP
    CAP --> VIS["Visibility maps, and whether<br/>each is active, read back<br/>a few frames later"]
    CAP --> OWE["Every active probe<br/>owes 8 relights"]
    LC["A light changes how<br/>it lights the scene"] --> LLOG["Light change log:<br/>where it reached<br/>before and after"]
    LLOG --> NEAR["Active probes within<br/>2 spacings of that owe 8,<br/>listed first. A directional<br/>light: every probe"]
    OWE --> REL["Relit, up to 512 a frame:<br/>just captured, then around<br/>changed lights, then near<br/>the camera, then the rest"]
    NEAR --> REL
    REL --> DONE["All paid: nothing is relit<br/>until the next change"]
```

A Movable object's change goes into the scene's other log, which the probes never read.

### `ReflectionProbeStage`

The scene's `ReflectionProbeObject`s (placed with `ReflectionProbeComponent`), which glossy surfaces in their boxes reflect. Up to `GraphicsLayouts::k_maxReflectionProbes` (16), the first the scene made, a slot each, with the same once-a-frame rule as the irradiance probes. A scene with no probes allocates nothing. Each frame:

1. **One capture** at most, at 128x128 a face in `CubeMap`'s layout: the first probe that's new (every face, at once), or has faces a change has settled in front of (only those faces; the others keep what they had). The changes are Static objects changing in its box, or the probe itself moving or resizing, once nothing there has changed for `RecaptureSettleFrames` (8) frames (a `SettlingRegions`, as for the irradiance probes). `ProbeCapture::GetFacesSeeing` says which faces see a change.
2. **Up to two relit** (`Compute_ReflectionRelight`, the same surface lighting as the irradiance probes, with the Static shadow maps, and lit by them too) into a radiance cube array, then the mips of the relit cubes alone (`GenerateMips` over their slices; the whole array takes about 0.6 ms). A probe is relit when it's captured, when a light changes in its box (`GetLightChanges()`; a directional light, every probe), one in turn every 4 frames while the irradiance probes are relighting (`SceneIrradianceData::IsChanging`), since their light bounces into it, and every one once they stop. Otherwise none is.
3. **Prefiltered** (`Compute_ReflectionPrefilter`) into 6 mips: mip 0 is the radiance, each further one the Phong lobe of the shininess the forward pass maps that mip to, importance-sampled 64 times from the radiance mip that matches each sample's share of the lobe.

It publishes `SceneReflectionData`: the lit probes' boxes (`GraphicsLayouts::ReflectionProbeBufferLayout`, `b7`) and the prefiltered cube array (`t12`).

### `ForwardRenderStage`

- Draws into the view's HDR scene target (`RGBA16_FLOAT`, alpha 0 marks the background) over the prepass's depth, which it doesn't clear: opaque and cutout draws test `EDepthState::ReadOnlyLessEqual` (pass on equal, no writes), blended ones `ReadOnly`.
- **Frustum culling** at two levels: whole objects first, then each submesh, using the world-space bounds every `RenderObject` keeps (`Frustum`, in `Utils/Math/Frustum.h`).
- Per-view constants are bound once; per object only the world matrix changes. Pixel shaders are only re-bound when the next submesh uses a different one. Every texture the next frame writes is unbound after the pass.
- Holds the three material pixel shaders from startup, so changing scenes doesn't compile them again ([Materials-Meshes-Shaders.md](Materials-Meshes-Shaders.md)).

| Register | What | From |
|---|---|---|
| `b2`, `b3` | `LightBuffer`, `ShadowBuffer` | `SceneLightingData` |
| `b4` | `ViewLightingBuffer`: uniform lighting, the indirect-light debug view | the view |
| `b5`, `t8`-`t11` | the irradiance probes: their layout, SH textures, visibility atlas | `SceneIrradianceData` |
| `b7`, `t12` | the reflection probes: their boxes, prefiltered cube array | `SceneReflectionData` |
| `t5`, `t6` | the sun's shadow map, the point light cubes | `SceneLightingData` |
| `t7` | ambient occlusion (the white texture for blended draws, which aren't in the depth it came from) | `AmbientOcclusionData` |

- Shading lives in `Assets/Shaders/Common/Lighting.hlsli`, and the lights, shadow maps and sky in `Common/LightResources.hlsli` (so the probes' compute shaders can light with them too). For each light, its type picks the direction to it and its falloff (`LightAttenuation`) and its shadow lookup (`LightShadow`), while the diffuse and specular are shared (`DirectLighting`). Plus normal and height maps, and opacity masks.
- **Ambient light** (`AmbientLighting`), all of it darkened by ambient occlusion and none of the lights' direct light:
  - Diffuse from the irradiance probes (`SampleProbeIrradiance`, `Common/IrradianceVolume.hlsli`): the 8 around the surface, weighted by distance, by which side of the surface they're on, and by DDGI's Chebyshev test against their visibility maps, skipping inactive ones. The hemisphere where none can be read. Occluded through Jimenez's multi-bounce fit, so bright surfaces don't go grey in creases.
  - Reflections from the reflection probes whose boxes the surface is in (`ReflectionEnvironment`, `Common/ReflectionProbes.hlsli`), faded in over their blend distance and projected onto their boxes, at the mip for the surface's gloss; the hemisphere for the rest. Occluded by Lagarde's specular occlusion. Outside probes, rough reflections are also dimmed (gloss squared), since nothing else occludes the sky there.
- `RenderView::Debug`'s `IndirectDiffuse` makes it output the ambient diffuse alone, as it would light a white surface.
- **Shadow lookups by type:** `SampleDirectionalShadow` is a 4×4 grid of filtered comparisons in the sun's map. `SamplePointShadow` turns the surface's direction from the light into the depth to compare with (its largest component is its distance along the face it falls in), and averages four filtered comparisons slightly around that direction. Cube faces join seamlessly in hardware, so those can cross between faces. Cube sampling flips Z (`ToCubeSampleDirection`, see [CubeMap](Engine-Graphics-Layer.md#cube-maps-cubemaphcpp)).
- With `Uniform` lighting, `ComputeLighting` skips the lights and their shadows and lights the surface from an even white environment (`UniformAmbient`), diffuse and reflections alike. Faces are still shaded from 1 facing the camera to `UniformEdgeShade` (0.45) edge-on, as if lit from the camera, since even light alone turns untextured meshes into silhouettes.

### `PostProcessRenderStage`

Turns linear HDR colour into something a monitor can show:

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    S["Scene colour<br/>(HDR)"] --> L["Log luminance<br/>256x256, mips down to 1x1"]
    L --> A["Eye adaptation<br/>blend last frame's value<br/>toward the new average"]
    A --> T["Expose x ACES tonemap<br/>x sRGB encode"]
    S --> T
    T --> Q{"view's anti-aliasing<br/>Off?"}
    Q -->|yes| D["the view's target"]
    Q -->|no| I["Tonemapped texture<br/>(8-bit, per view)"]
    D --> TCD[/"TonemappedColourData"/]
    I --> TCD
```

- **Eye adaptation** moves toward the scene's log-average luminance at about 1.5 s to settle, clamped to −3…+4 EV, then `RenderView::ExposureCompensation` is added on top. Its 1×1 history is ping-ponged between two textures kept in the view's persistent blackboard.
- A view with `AutoExposure` off skips measuring and adapting, and the tonemap exposes at a fixed 1 (plus `ExposureCompensation`), so what's drawn sets the brightness. Mesh thumbnails use this.
- **Where the tonemap goes:** with the view's anti-aliasing `Off`, straight into the view's target, and `AntiAliasingStage` draws nothing. Otherwise into an 8-bit texture of the target's size (`TonemapTargetState`, kept in the view's persistent blackboard and remade when the target changes size), which anti-aliasing smooths into the target.
- **Depth:** the tonemap binds no depth, and `TonemappedColourData` and then `DisplayColourData` carry the scene depth on, so overlays drawn later (debug lines) depth-test against the scene. Debug lines are drawn after anti-aliasing, so they aren't smoothed.
- Each pass is one `DrawFullScreenPass(shader, { inputs })` (`Graphics/FullScreenPass.h`): it binds the inputs to `t0`, `t1`, ..., draws the quad into the bound target, and unbinds them so the next pass can write to them. Anti-aliasing, the debug view and `FinalRenderTargetStage` draw the same way.

### `AntiAliasingStage`

Smooths jagged edges in the tonemapped image, into the view's target, by the view's `RenderView::AntiAliasing`: a **method** (`EAntiAliasingMethod`: `Off`, `FXAA` or `SMAA`) and a **quality** (`EAntiAliasingQuality`: `Low`, `Medium`, `High` or `Ultra`), in `Graphics/AntiAliasing.h`. The default is **SMAA High**. Both run on the tonemapped, sRGB-encoded image, so their contrast thresholds mean the same in shadow as in sunlight.

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    T[/"TonemappedColourData"/] --> M{"method"}
    M -->|Off| P["nothing drawn:<br/>the tonemap is already in the target"]
    M -->|FXAA| F["Pixel_FXAA<br/>one pass"]
    M -->|SMAA| E["1. Edge detection<br/>into Edges (RG8)"]
    E --> W["2. Blending weights<br/>into BlendWeights (RGBA8)<br/>reads the area and search textures"]
    W --> B["3. Neighbourhood blending<br/>reads the tonemap and the weights"]
    F --> D[/"DisplayColourData<br/>(the view's target)"/]
    B --> D
    P --> D
```

| | FXAA | SMAA |
|---|---|---|
| How | Finds edges from each pixel's neighbourhood and blends along them | Works out each edge's shape (its length, and how its ends turn) first, then blends across it by that |
| Texture detail | Softened: texture contrast looks like an edge to it | Kept sharp |
| Passes | 1 | 3, plus two clears |
| Qualities | Low, Medium, High (Ultra is used as High) | Low, Medium, High, Ultra |
| Sponza, uncapped Release (now Development), median frame time (Off: 1.401 ms) | Medium 1.455 ms (+3.9%), High 1.466 ms (+4.6%) | High 1.540 ms (+9.9%), Ultra 1.563 ms (+11.6%) |

On Sponza, SMAA High changes about 34k pixels of the scene view against Off, and FXAA High about 203k: most of FXAA's are texture detail it softens. `GetHighestQuality(method)` gives each method's top quality (Ultra for SMAA, High otherwise), which is what the editor offers. A method keeps a quality it doesn't have: FXAA at Ultra draws as High, and switching to SMAA gets Ultra back.

#### FXAA

`Pixel_FXAA.hlsl` is a port of FXAA 3.11 Quality, one pass into the target. For each pixel:

1. **Is it an edge?** If the contrast between the pixel and its four neighbours is under `max(EdgeThresholdMin, brightest × EdgeThreshold)`, it passes through unchanged. Most pixels stop here.
2. **Which way does the edge run, and which side is it on?** Second differences over the 3×3 neighbourhood pick horizontal or vertical (they catch one-pixel-thin lines too); the neighbour across the edge with the bigger step picks the side.
3. **How long is the stair-step?** It samples half a pixel across, exactly on the boundary, where bilinear filtering averages the two pixels, and walks both ways along the edge until that average changes. The search steps grow (Medium: 1, 1.5, 2, 4, then an unsampled 12), and an end not found by the last step is assumed to be that far.
4. **How far to move the sample?** `0.5 − distance to the nearer end / step length`: about half a pixel at the ends of a step, none in the middle, and none toward an end on the other side of the step. A pixel that stands out from its whole neighbourhood (detail thinner than a pixel) is moved by up to `Subpixel` instead, if that's more.
5. The pixel's colour is one bilinear sample moved that far across the edge: a blend with its neighbour.

The qualities are FXAA 3.11's presets (`GetFXAASettings`), uploaded in `AntiAliasingStage::FXAAParamsLayout` (`b0`):

| Quality | Preset | EdgeThreshold | EdgeThresholdMin | Subpixel | Search steps (reach) |
|---|---|---|---|---|---|
| Low | 10 | 0.250 | 0.0833 | 0.25 | 1.5, 3, 12 (16.5 px) |
| Medium | 12 | 0.166 | 0.0625 | 0.50 | 1, 1.5, 2, 4, 12 (20.5 px) |
| High (and Ultra) | 39 | 0.125 | 0.0312 | 0.75 | 1 ×5, 1.5, 2 ×4, 4, 8 (26.5 px) |

Higher qualities treat fainter contrast as an edge, find the ends of long edges more accurately, and soften more sub-pixel sparkle, at the cost of more texture blur and more samples on edge pixels (5 for a pixel that isn't an edge; at most 14, 18 or 32 for one that is). FXAA works on single frames, so it softens shimmer on thin geometry but doesn't remove it.

#### SMAA

SMAA 1x (Jimenez et al.), upstream `iryoku/smaa` at `71c806a8`. `Assets/Shaders/Common/SMAA/SMAA.hlsl` is upstream's file byte for byte, CRLF line endings and one Latin-1 byte included, so it stays diffable with upstream: don't edit or normalise it. `Common/SMAA/SMAA.hlsli` sets it up for the engine instead:

- **Its includes start at `Assets/Shaders`** (`Common/FullScreenQuad.hlsli`, `Common/SMAA/SMAA.hlsl`), as every shader's do, though the files sit beside it: fxc never looks beside the including file ([Low-Level-Renderer-Module.md](Low-Level-Renderer-Module.md#shaders-hlsl-on-both-apis)).

- **Its own porting macros** (`SMAA_CUSTOM_SL`): upstream's HLSL 4 setup declares samplers in Effects syntax, without registers. Ours sample through `s2` (linear, clamped) and `s3` (point, clamped).
- **The preset from a cbuffer** (`SMAAParams`, `b0`, mirrored by `AntiAliasingStage::SMAAParamsLayout`): the target's metrics, the threshold, and the search steps and corner rounding, so one shader serves every quality and the loops' limits are read at run time. Only diagonal and corner detection are compile-time.
- **`SMAATexcoord`**: a pixel's centre in the *target's* texture coordinates (`SV_Position × 1 / target size`), not the quad's UV, which spans the viewport (the target's top-left part).

The passes, each a `DrawFullScreenPass` with SMAA's vertex-shader half run per pixel in the pixel shader (no extra vertex shader, and nothing more through the GL translator):

1. **Edge detection** (`Pixel_SMAAEdgeDetection`): where the luma steps by more than `Threshold` to the left (r) or top (g) neighbour, into **Edges** (RG8). Pixels without an edge are discarded.
2. **Blending weights** (`Pixel_SMAABlendingWeights`, or `Pixel_SMAABlendingWeightsNoDiagonals` without diagonal and corner detection): for each edge pixel, searches along the edge for its ends (up to `MaxSearchSteps` steps of 2 pixels), reads how they turn, and looks the shape up in the **area texture** for how much the pixel blends across it, into **BlendWeights** (RGBA8). The **search texture** speeds up finding the ends.
3. **Neighbourhood blending** (`Pixel_SMAANeighborhoodBlending`): blends each pixel with its neighbours by those weights, into the view's target.

- **Per view:** the Edges and BlendWeights textures are the target's size (`SMAAState`, in the view's persistent blackboard, remade when the target changes size). Both are **cleared every frame** first: edge detection discards pixels without an edge, and the later passes read a pixel past the viewport's right and bottom edges, so leftovers from an earlier frame or a larger viewport would otherwise read as edges.
- **The lookup textures** are upstream's `AreaTex.h` (RG8, 160×560) and `SearchTex.h` (R8, 64×16), vendored in `Externals/Src/SMAA/` with SMAA's licence and uploaded once in `Initialize`. `static_assert`s check their sizes.

| Quality | Threshold | Search steps | Diagonal search steps | Corner rounding |
|---|---|---|---|---|
| Low | 0.15 | 4 | — (off) | — (off) |
| Medium | 0.1 | 8 | — (off) | — (off) |
| High (default) | 0.1 | 16 | 8 | 25 |
| Ultra | 0.05 | 32 | 16 | 25 |

These are `SMAA.hlsl`'s own presets (`GetSMAASettings`, `SMAASettings`; a unit test checks them against it). High is the first with diagonals and corners: on Sponza it differs from Medium in about 11k pixels. Ultra's lower threshold catches fainter edges, and starts taking texture contrast for edges (102k changed pixels against High's 34k), so it isn't the default. SMAA 1x works on single frames like FXAA, so it leaves detail thinner than a pixel (e.g. a 1-pixel diagonal line) as it is, where FXAA's subpixel softening blurs it. SMAA's temporal and multisampled modes, which handle such detail, aren't implemented.

### `DebugViewStage`

With `RenderView::Debug` at `AmbientOcclusion`, overwrites the view's finished image with the ambient occlusion alone, in grey (`Pixel_DebugAmbientOcclusion.hlsl`), after anti-aliasing and before the debug lines. Otherwise it draws nothing. (`IndirectDiffuse` is the forward pass's own; see [`ForwardRenderStage`](#forwardrenderstage).)

### `PickRenderStage`

Finds the object at one pixel of the main view, and how far away its surface is, for the Editor's click selection and for placing meshes dropped into the SceneView. It only does work on frames where the view's `Frame.Pick` holds a `RenderPickRequest { X, Y, Result, DepthResult }`. `Frame` is the view's `RenderFrameRequests`, what it's asked for in its next render alone; `RenderEngine` clears it after each render (`RenderView::ClearFrameRequests`).

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
sequenceDiagram
    participant Ed as Editor (SceneViewPanel)
    participant View as main RenderView
    participant Pick as PickRenderStage
    participant RT as Render thread
    Ed->>View: Frame.Pick = { pixel, ID and depth TexelReadbacks }
    Note over Pick: next frame
    Pick->>Pick: stretch that pixel over a 1x1 R32G32_UINT target<br/>and a 1x1 depth target<br/>(Matrix4x4::CreateSubRectProjection)
    Pick->>Pick: draw nearby objects' pick IDs<br/>(frustum culling skips the rest)
    Pick->>RT: Renderer::ReadTexel the ID, then the depth
    RT->>RT: copy to staging textures, Map, store values
    RT-->>Ed: TexelReadback::IsReady = true
    Ed->>Ed: pick ID - 1 = GameObjectID<br/>depth -> world position
```

- **Cheap by design:** 1×1 targets mean nothing to resize with the window, the one-pixel frustum culls nearly everything, and only 12 bytes come back (the 8-byte ID and the 4-byte depth).
- **64-bit IDs:** pick IDs are U64 because `GameObjectID` is, so the ID target is `R32G32_UINT` and `Pixel_PickID.hlsl` writes a `uint2`, low half then high.
- **Depth:** `DepthResult` is optional. It gets the depth target's texel (D24S8), which `RenderPickRequest::DecodeDepth` turns into 0 at the near plane to 1 at the far plane. The depth target is cleared to 1, so 1 means nothing is drawn there. The Editor's `ScenePicker` unprojects it with the camera it asked with (`ViewProjection::Unproject`) to find where the surface is.
- `Pixel_PickID.hlsl` writes each `RenderObject::GetPickID()`. Objects with ID 0 still draw, so they hide what's behind them. Cutout pixels are clipped as in the shadow pass, so clicks go through them.
- The readback makes the render thread wait for the GPU, but only on a click frame. See [`ReadTexel`](Low-Level-Renderer-Module.md#reading-back-from-the-gpu-readtexel-readtexture-and-readbackbuffer).

### `DebugDrawRenderStage`

Draws the rendered scene's debug lines, queued with `RenderScene::DrawLine()` / `DrawWireBox()` / `DrawWireSphere()` or `RenderEngine`'s versions for the main scene (bounds boxes, camera frustums, a directional light's direction, point light ranges, the editor grid), on top of the display colour. A view with `DrawsDebug` off (a `ViewCapture`'s) skips it. They're drawn after tonemapping so they keep their exact colours. They depth-test against the scene; lines with a `DebugLine::occludedAlpha` above 0 are then drawn again with the depth test off (`EDepthState::Off`) at that opacity, from a second buffer, so their hidden parts still show, faintly. That also goes over their visible parts, which are already drawn more opaque, so it barely changes those. Lines can be semi-transparent: the stage turns on `EBlendState::AlphaBlend` for its draw and restores `Opaque` after. Each vertex also carries an optional distance fade (`FADECENTRE`, `FADERANGE`), which `Pixel_Line.hlsl` applies per pixel; pixels that fade to nothing are clipped so they don't write depth. The queue is cleared after the main view renders, so secondary views drawn earlier in the frame get them too. Compiled out of Retail builds.

### `OutlineRenderStage`

Draws a line around the outer edge of objects a view asks for, over the finished image: the Editor's selection outline ([Editor-Panels.md](../07-Editor/Editor-Panels.md#selection)). The engine doesn't add it; the Editor does. It only does work in a view whose `Frame.Outlines` (`RenderFrameRequests`) has something in it. Those requests are cleared after each render, so whoever wants an outline adds it every frame.

A request is a `RenderOutline` (`Graphics/RenderView.h`):

| Field | What it is |
|---|---|
| `Colour` | The line's colour, after tonemapping, as debug lines' are |
| `Width` | In pixels, up to `k_maxWidth` (4) |
| `OccludedOpacity` | How opaque the line is where the objects are behind the scene; 0 hides those parts |
| `Objects` | `RenderOutlineObject { LiveID, Shape }`: a render object, by `RenderObject::GetLiveID` so one that's gone matches nothing, and which of the outline's shapes it's in |

An outline is a **look**, and its objects make **shapes**: the objects with the same `Shape` (numbered from 0 in each outline) make one shape, and only that shape's outer edge is drawn. Where its objects overlap, or one has inner edges, there's no line. Each shape keeps its own edge, also where it's in front of another outlined shape. A view can have up to `k_maxOutlines` (8) looks. An object listed more than once goes in the first outline listing it, in the lowest shape it's listed in there.

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    Req[/"Frame.Outlines<br/>looks, objects in shapes"/] --> Collect["CollectOutlinedObjects<br/>shape IDs across the outlines,<br/>each object once"]
    Collect --> Mask["Mask pass: the outlined objects only,<br/>into a mask with its own depth<br/>(Pixel_OutlineMask)"]
    SDD[/"SceneDepthData"/] --> Mask
    Mask --> MaskTex[/"mask (R32_UINT)<br/>+ mask depth"/]
    MaskTex --> Lines["Outline pass: full screen,<br/>alpha-blended (Pixel_Outline)"]
    Lines --> DCD[/"DisplayColourData<br/>+ outlines"/]
```

**Shape IDs.** `CollectOutlinedObjects` numbers the shapes across all of the view's outlines, from 1, each outline's after the one before's, so no two outlines' shapes share an ID. It sorts the objects by `LiveID` and keeps each once, so the mask pass can find a render object's entry by binary search. Past `k_maxShapes` (2²³ − 1), the remaining shapes share the last ID. A view with more than 8 outlines, a wider line or more shapes than that logs one warning and draws what fits.

**The mask pass** draws only the outlined objects, each culled by the view's frustum as a whole and per draw, into a mask and a depth buffer of its own. Both are the size of the view's target and kept per view (`OutlineMaskState`, in `context.Persistent()`). With its own depth, the nearest outlined object at each pixel wins it. The vertex shader is the forward pass's, so where an object is the surface the prepass kept, the mask's depth matches the scene's. Cutout pixels are clipped, so a leaf's outline follows its cut-out shape. Each pixel of the mask packs:

| Bits | Holds |
|---|---|
| 0–7 | `OutlineID`: the outline's index + 1, which picks the line's look. 0 means no outlined object. |
| 8 | In front: the object is in front of the scene's depth here (within 2 steps of the 24-bit depth), so the line next to it is drawn fully, not at `OccludedOpacity` |
| 9–31 | `ShapeID`: which shape the object is in (`Common/Outline.hlsli`, `OutlineShapeShift`) |

**The outline pass** is full screen, over `DisplayColourData`, alpha-blended. Each pixel looks at the mask within `SearchRadius` (the widest line + 0.5, rounded up: 4 pixels for the Editor's 3-pixel line, so 9 × 9 texels). It skips neighbours in no shape, or in the pixel's own shape, which is what leaves out a shape's inner edges. A neighbour in another shape puts that shape's line on the pixel:
- coverage `saturate(Width + 0.5 − distance)`, solid within the width and fading over the half pixel past it;
- opacity 1 where that neighbour is in front of the scene, `OccludedOpacity` where it's behind;
- where several lines reach a pixel, the most opaque wins.

**Where two shapes touch**, the line goes on the farther one's side only. A pixel that's in a shape skips a neighbour whose mask depth is farther than its own (the mask's depth is bound as the pass's second input), so a nearer shape is outlined as if against the background, at one width, not two. The depth is only read on those pixels.

For example, with Sponza and the Tank inside it both selected: the camera is inside Sponza, so Sponza's mask covers the whole view and Sponza itself has no edge on screen, and no line. The Tank's line goes on the floor around it, where Sponza is behind it, and on the Tank's own side along the banner that's in front of it, which is Sponza's edge over the Tank.

```
   floor (Sponza)     Tank (nearer than the floor)     banner (Sponza, nearer than the Tank)
   . . . . . . ## | T T T T T T T T T T T T T T ## | B B B B B B
               ^^                               ^^
         the Tank's line,                  Sponza's line,
         on the floor                      on the Tank
   (## = line pixels, | = where the shapes meet)
```

Unit tests cover `CollectOutlinedObjects` (`UnitTests/Src/Engine/OutlineRenderStageTests.cpp`).

### `ImGuiRenderStage` and `FinalRenderTargetStage`

- **Editor:** ImGui draws the whole UI to the back buffer; the scene view panel shows the display colour target as an `ImGui::Image`, so the stage *reads* `DisplayColourData`.
- **Game:** ImGui draws over the display colour (*modifies* it), then `FinalRenderTargetStage` copies it to the back buffer.

Both are `MainOnly`: `ImGui::Render()` ends ImGui's frame, so it can only run once per frame.

## Writing a new stage

1. Add a data contract in `Graphics/RenderData/` if the stage produces something new.
2. Implement `IRenderStage`. In `Setup()`, declare everything and keep the ports:

    ```cpp
    void MyStage::Setup(RenderStageBuilder& builder)
    {
        m_sceneColour = builder.Reads<SceneColourData>();
        m_output = builder.Writes<MyData>();
        builder.RunsIn(ERenderViewFilter::MainOnly); // only if it must skip previews
    }

    void MyStage::Render(RenderContext& context)
    {
        const SceneColourData& scene = m_sceneColour.Get(context);
        // ... draw with Rendering::Renderer ...
        m_output.Publish(context, MyData{ /* handles */ });
    }
    ```

3. Load its shaders in `Initialize()` into `TypedResourceHandle` members, by the file's stem in `Assets/Shaders`: `m_pixelShader = LoadPixelShader("Pixel_Tonemap");` (and `LoadVertexShader(name, inputLayout)`). Draw with `m_pixelShader->GetPlatformObject()`. The members keep the shaders loaded until the stage is destroyed.
4. Register it: `RZE().GetRenderEngine().AddRenderStage<MyStage>()`. Where it lands in the order follows from the declarations; check the logged `Render pipeline:` line.

Keep per-view, across-frame state in `context.Persistent()`, and add new per-frame inputs to `RenderView`/`RenderContext` rather than reading globals.

## Key files

- `Engine\Src\Graphics\RenderStage.h`, `RenderStageBuilder.h`, `RenderPorts.h`, `RenderBlackboard.h`, `RenderContext.h`, `RenderWorkCounts.h`
- `Engine\Src\Graphics\RenderPipeline.h/.cpp`, `RenderPipelineCompiler.h/.cpp`
- `Engine\Src\Graphics\RenderData\` — `SceneLightingData.h`, `SceneDepthData.h`, `AmbientOcclusionData.h`, `SceneIrradianceData.h`, `SceneReflectionData.h`, `SceneColourData.h`, `TonemappedColourData.h`, `DisplayColourData.h`
- `Engine\Src\Graphics\AmbientOcclusion.h/.cpp` — `EAmbientOcclusion` levels and their GTAO settings
- `Engine\Src\Graphics\ProbeCapture.h/.cpp`, `IrradianceProbeGrid.h/.cpp`, `IrradianceProbeScheduler.h/.cpp`, `GlobalIllumination.h` — probe capture, the irradiance grid, which probes to capture and relight, the probe budgets (tests: `UnitTests\Src\Engine\ProbeCaptureTests.cpp`, `IrradianceProbeGridTests.cpp`, `IrradianceProbeSchedulerTests.cpp`)
- `Engine\Src\Graphics\ReflectionProbeObject.h/.cpp` — a reflection probe in a `RenderScene`
- `Engine\Src\Graphics\RenderStages\` — one `.h/.cpp` per stage
- `Engine\Src\Graphics\GraphicsLayouts.h` — the CPU side of shader buffers the stages share, in `namespace GraphicsLayouts`: the light and shadow layouts and their limits, `ViewLightingLayout`, an object's matrices (`ObjectBufferLayout`, the vertex shaders' `ObjectBuffer`), a material's parameters (`MaterialBufferLayout`, the pixel shaders' `MaterialBuffer`), and the probes' (`IrradianceVolumeLayout`, `ReflectionProbeBufferLayout`, and `ProbeListLayout`, which both probe stages' compute passes take). A layout only one stage's shaders use stays in that stage (`PickRenderStage::PickBufferLayout`, `OutlineRenderStage::MaskBufferLayout` and `OutlineBufferLayout`, `PostProcessRenderStage::ParamsLayout`, `AntiAliasingStage::FXAAParamsLayout` and `SMAAParamsLayout`, `AmbientOcclusionStage::ParamsLayout`); put new ones by the same rule.
- `Engine\Src\Graphics\AntiAliasing.h/.cpp` — `EAntiAliasingMethod`, `EAntiAliasingQuality` and `AntiAliasingMode`, their names, and each quality's FXAA and SMAA settings
- `Engine\Src\Graphics\FullScreenPass.h/.cpp` — `DrawFullScreenPass`
- `Engine\Src\Graphics\RenderView.h` — `RenderFrameRequests` (a view's pick request and outlines), `RenderOutline`, `RenderOutlineObject`
- `UnitTests\Src\Engine\OutlineRenderStageTests.cpp` — `CollectOutlinedObjects`
- `Assets\Shaders\` — `Pixel_ShadowCaster`, `Pixel_DepthPrepass`, `Pixel_NewRenderer*`, `Pixel_ProbeCapture` (with `Vertex_ProbeCapture`), `Pixel_LuminanceLog`, `Pixel_ExposureAdapt`, `Pixel_Tonemap`, `Pixel_FXAA`, `Pixel_SMAAEdgeDetection`, `Pixel_SMAABlendingWeights(NoDiagonals)`, `Pixel_SMAANeighborhoodBlending`, `Pixel_DebugAmbientOcclusion`, `Pixel_PickID`, `Pixel_Line`, `Pixel_OutlineMask`, `Pixel_Outline`; compute: `Compute_GTAO*`, `Compute_ProbeVisibility`, `Compute_ProbeRelight`, `Compute_ReflectionRelight`, `Compute_ReflectionPrefilter`
- `Assets\Shaders\Common\` — `Lighting.hlsli` (surface shading), `LightResources.hlsli` (lights, shadows, sky), `PixelResources.hlsli` (the forward pass's bindings), `GTAO.hlsli`, `Probes.hlsli` (capture packing, face layouts, probe lists), `ProbeLighting.hlsli`, `IrradianceVolume.hlsli`, `ReflectionProbes.hlsli`, `FullScreenQuad.hlsli` (the full-screen pixel shaders' input), `Outline.hlsli` (the outline mask's bits), `SMAA/` (upstream `SMAA.hlsl`, our `SMAA.hlsli` and `SMAABlendingWeights.hlsli`)
- `Externals\Src\SMAA\` — SMAA's area and search textures as C arrays (`AreaTex.h`, `SearchTex.h`), and its licence
