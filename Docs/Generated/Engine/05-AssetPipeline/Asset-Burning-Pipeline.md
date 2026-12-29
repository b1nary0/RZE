# Asset Burning Pipeline

RZE never loads `.obj` / `.fbx` models at runtime. A separate tool, **SourceAssetBurner**, converts ("burns") them ahead of time into RZE's own binary formats, and the engine only ever reads those.

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    subgraph Offline["Offline: SourceAssetBurner.exe"]
        Src["RZE/Assets/3D/**/*.obj<br/>(source models)"] --> Assimp["Assimp 6.0.5<br/>read + triangulate,<br/>convert units"]
        Assimp --> Imp["AssimpSourceImporter<br/>meshes, materials,<br/>size check"]
        Imp --> W1["MeshAssetWriter"]
        Imp --> W2["material writer"]
    end
    W1 --> Mesh[("ProjectData/Mesh/<br/>*.meshasset")]
    W2 --> Mat[("ProjectData/Material/&lt;Model&gt;/<br/>*.materialasset")]
    subgraph Runtime["Runtime: Engine"]
        Mesh --> RI["MeshAssetImporter /<br/>MaterialAssetImporter"]
        Mat --> RI
        RI --> Live["StaticMesh +<br/>MaterialInstance"]
    end
    Tex["RZE/Assets/** textures"] -.->|"referenced by path,<br/>not burned"| Live
```

The offline and runtime halves share only the binary format, not code paths. Loading the burned files is covered in [Asset-Import-Runtime.md](Asset-Import-Runtime.md).

## Running it

```powershell
.\RZE\_build\development\SourceAssetBurner.exe            # burn every .obj and .fbx under RZE\Assets\3D
.\RZE\_build\development\SourceAssetBurner.exe <file>     # burn one source file
```

`-flushlog`, before or after the file, writes each log line out at once. Into a file or a pipe, the last few KB are
otherwise lost if the burner crashes. CI's Linux burn uses it
([Building-And-Running.md](../01-GettingStarted/Building-And-Running.md#ci)).

It exits with 1 if any source fails to import (including an asset it couldn't write), or if the one file given isn't
there, so a build step (CI's burn step) fails with it. A model Assimp can't load logs Assimp's reason
(`Failed to load model from [path]: <reason>`, or `the scene is incomplete` when Assimp flags it so). A full burn
ends with a summary line: `imported N sources`, or `N of M sources failed to import`. Retail builds compile logging out, so there it prints nothing, but the exit code is the same.

It takes about a minute for everything (most of it New Sponza's FBX). **`ProjectData/` isn't tracked in git**, so burn once after cloning, and again after pulling any change to the importer, such as the coordinate fix below. Burns are **deterministic**: burning the same source twice gives byte-identical files.

## What the importer does (`AssimpSourceImporter`)

1. **Read** with Assimp: `aiProcessPreset_TargetRealtime_Fast | aiProcess_FlipUVs | aiProcess_OptimizeMeshes | aiProcess_OptimizeGraph | aiProcess_GlobalScale`.
2. **Walk the node graph** (`ProcessNode` / `ProcessMesh`): per-vertex position, normal, UV and tangent, plus indices, into `MeshData`. Missing normals are tolerated.
3. **Read materials**: shininess (Assimp 6 reports a raw Phong exponent, ×4 for the engine's Blinn-Phong), opacity, blend mode, tint and texture paths. glTF-style materials fall back to `BASE_COLOR` / `NORMAL_CAMERA`. Each source says these in its own way, so `SourceMaterialRules` (in the engine library, so it's unit tested) turns what Assimp reads into ours:
    - **Opacity:** OBJ's opacity first, then FBX's transparency factor, then 3ds Max's physical transparency.
    - **Blend mode:** a cutout mask makes a cutout, and a coverage mask (3ds Max's `transparency_map`) blends. Without a mask, anything short of solid blends.
    - **Tint:** white with a diffuse texture, since sources often keep a default grey beside one (Sponza's `Kd 0.588`), which would only darken it. Otherwise the diffuse colour (grey without one), mixed toward 3ds Max's transmission colour (`trans_color`) by how much transmits, so New Sponza's glass is light blue.

    A bit set records which textures exist:

    | Flag | Texture |
    |---|---|
    | `TEXTUREFLAG_ALBEDO` | diffuse / base colour |
    | `TEXTUREFLAG_SPECULAR` | specular |
    | `TEXTUREFLAG_NORMAL` | normal map |
    | `TEXTUREFLAG_OPACITY` | cutout mask |
    | `TEXTUREFLAG_HEIGHT` | height map |
    | `TEXTUREFLAG_OPACITY_IN_ALPHA` | the cutout is the diffuse texture's alpha |
    | `TEXTUREFLAG_INVERT_OPACITY` | the mask's white means see-through (3ds Max `transparency_map`) |

    These flags decide the material's pixel shader at runtime ([Materials-Meshes-Shaders.md](../04-Rendering/Materials-Meshes-Shaders.md)).
4. **Check the size**: if the model's largest dimension is under 1 cm or over 500 m, it logs a warning that the source probably isn't in metres. It still imports as-is; scale it per instance in the Editor, where the RenderComponent inspector shows the size in metres.
5. **Write** the mesh (`MeshAssetWriter`) to `AssetPaths::GetMesh(name)` and each material (deduplicated by output path) to `AssetPaths::GetMaterial(meshName, materialName)`. `AssetWriter::Write()` returns false if the file couldn't be written (logged, naming the file), and the source then fails to import. A writer opens its file, which empties it, only once the data is complete and matches the size it counted, so a miscounted asset doesn't replace a good one. An embedded texture that can't be written is left out with a warning; the import goes on.

Textures aren't converted: materials store paths back into `RZE\Assets\`, and `WriteTextureAsset()` is a stub. Paths in both formats (a mesh's material paths, a material's texture paths) are written with `Filepath::GetSerializedPath()`, always `\`, so the paths are the same whichever platform burned; readers take either separator, so older files with `/` or native separators still load.

## Units and handedness

The engine's conventions (`Utils/Math/Units.h`) are **1 unit = 1 metre, right-handed, +Y up, −Z forward**. The importer keeps models in that space:

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    S["Source model"] --> U{"Does the format<br/>declare a unit?"}
    U -->|"yes (e.g. FBX in cm)"| Scale["aiProcess_GlobalScale<br/>converts to metres"]
    U -->|"no (OBJ)"| Keep["taken as metres"]
    Scale --> H["Kept right-handed:<br/>no axis flip, so no mirroring"]
    Keep --> H
    H --> UV["FlipUVs: D3D's texture origin<br/>is top-left"]
    UV --> Check{"largest extent<br/>between 1 cm and 500 m?"}
    Check -->|no| Warn["warn: probably not metres"]
    Check -->|yes| Out["burn"]
    Warn --> Out
```

- **No mirroring.** The importer used to apply `aiProcess_MakeLeftHanded`, which negated Z on every mesh, so every model appeared as its mirror image (text read backwards). It no longer does. Front faces are now counter-clockwise, as authored, and normal mapping uses `bitangent = cross(normal, tangent)`. Existing scenes were mirrored across Z at the same time so their layouts didn't change.
- **Metres.** Existing scenes were rescaled once so that 1 unit = 1 m (e.g. Sponza's centimetre source now sits at scale 0.01, and characters are about 1.8 m tall).

## The binary mesh format

Defined in `Engine\Src\Asset\AssetImport\MeshAssetWriter.h/.cpp`:

```
MeshAssetFileHeader { uint16_t AssetVersion; size_t BufSize; size_t MeshCount; }   // zeroed first, so padding is deterministic
per mesh:
    name length + bytes
    material-path length + bytes
    vertex-data length + raw MeshVertex array bytes
    index-data length + raw U32 array bytes
```

Materials are hand-serialised with `ByteStream` to `ProjectData\Material\<Model>\<Material>.materialasset` (JSON was tried first and was too large). The format lives in `MaterialAssetWriter.h` and `MaterialAssetImporter.cpp` only:

```
U32 magic "RZMT", U16 version (2)
name (size_t length + bytes), MaterialProperties { Shininess, Opacity }, U8 texture flags, U8 blend mode,
float tint red, green, blue
size_t texture count, then each texture path (size_t length + bytes)
```

| Version | Added | Older files read as |
|---|---|---|
| 0 | (no header: starts with its size) | |
| 1 | magic and version, blend mode | cutout with an opacity mask, opaque without |
| 2 | tint | white with a diffuse texture, grey (0.5) without: what they drew with |

Older files keep loading, so a re-burn is only needed to pick up the new values.

## Output layout

- `RZE\ProjectData\Mesh\*.meshasset`
- `RZE\ProjectData\Material\<ModelName>\*.materialasset`

This is the "cooked" counterpart of `RZE\Assets\3D\`. The Editor and the Game both read it from the source tree (see [Building-And-Running.md](../01-GettingStarted/Building-And-Running.md)).

## Key files

- `SourceAssetBurner\Src\SourceAssetBurner\SourceAssetBurnerMain.cpp`
- `SourceAssetBurner\Src\SourceAssetBurner\Importers\SourceImporter.h`, `AssimpSourceImporter.h/.cpp`
- `Engine\Src\Asset\AssetImport\AssetWriter.h`, `MeshAssetWriter.h/.cpp`, `MaterialAssetWriter.h/.cpp`, `SourceMaterialRules.h/.cpp`
- `Utils\Src\Utils\Math\Units.h` — the unit and axis conventions
