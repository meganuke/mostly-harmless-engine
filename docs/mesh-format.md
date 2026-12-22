# Mesh format (`.mhmesh` v1)

This file specifies `.mhmesh`, the binary file the engine loads a cooked mesh from: the header, every blob, the version rules, and the tools that write and check it. It also says what the editor's mesh import writes.

The format is little-endian only. The game and the editor load it through `Asset::load`.

## Detection

`Asset::load` looks at the first bytes of the file. The extension (`.mhmesh` or `.json`) is only a hint: the first bytes decide.

| Lead bytes | Path |
| --- | --- |
| `MHMS` (`4D 48 4D 53`) | Binary `.mhmesh`, read by `parseMeshBinary` |
| `{` (after an optional BOM and whitespace) | Cooked mesh in JSON, read by `parseMesh` |

A cooked mesh in JSON also loads. The editor and the tools write `.mhmesh`, and scenes point at `.mhmesh` files.

## On-disk layout (v1)

All multi-byte integers and floats are little-endian. File offsets are absolute from byte 0.

### Fixed header and table of contents (68 bytes)

| Offset | Size | Field | v1 value / notes |
| ---: | ---: | --- | --- |
| 0 | 4 | `magic` | `u32`, bytes `M H M S` |
| 4 | 2 | `versionMajor` | `1` |
| 6 | 2 | `versionMinor` | `0` |
| 8 | 4 | `flags` | `0` |
| 12 | 4 | `vertexFormat` | `1` = Packed12F32, `2` = `mh::Vertex` |
| 16 | 4 | `stride` | `48` for format 1, `64` for format 2 |
| 20 | 4 | `vertexCount` | number of vertices |
| 24 | 4 | `indexType` | `0` = `u32`, `1` = `u16` |
| 28 | 4 | `indexCount` | number of indices |
| 32 | 4 | `submeshCount` | number of submesh records |
| 36 | 4 | `vertsOffset` | file offset of the vertex blob |
| 40 | 4 | `indicesOffset` | file offset of the index blob |
| 44 | 4 | `submeshesOffset` | file offset of the submesh table |
| 48 | 4 | `boundsOffset` | `0` = absent (v1 writers) |
| 52 | 4 | `skinOffset` | `0` = no skin. Otherwise the file offset of the skin blob |
| 56 | 4 | `morphOffset` | `0` = no blend shapes. Otherwise the file offset of the blend shape blob |
| 60 | 8 | `reserved[2]` | `{0,0}` |

### Vertex blob (`vertsOffset`)

**Format 1 (Packed12F32).** The blob is `vertexCount × 48` bytes. Each vertex is 12 × `f32` in this order:

| Floats | Field |
| --- | --- |
| 0–2 | position xyz |
| 3–5 | normal xyz |
| 6–7 | uv / texCoord |
| 8–10 | tangent xyz |
| 11 | bitangentSign |

The loader expands each vertex into `mh::Vertex` (the 64-byte GPU layout) with `color = (1,1,1)` and `alpha = 1`, the same defaults as the JSON path. Format 1 has no room for vertex colours.

**Format 2 (`mh::Vertex`).** The blob stores the `mh::Vertex` layout as it is: `vertexCount × 64` bytes, and `vertsOffset` is a multiple of 16. The load is one `memcpy`. `color` and `alpha` come from the file.

### Index blob (`indicesOffset`)

- `indexType == 0`: `indexCount × u32`
- `indexType == 1`: `indexCount × u16`, promoted to `uint32` in `Mesh`

An index that is not below `vertexCount` fails the load.

### Submesh table (`submeshesOffset`)

`submeshCount` records, tightly packed, with no padding:

| Field | Type |
| --- | --- |
| `nameLen` | `u16` |
| `name` | `nameLen` UTF-8 bytes (the material name; may be empty) |
| `indexOffset` | `u32` |
| `indexCount` | `u32` |

If `submeshCount == 0`, the loader makes one submesh that covers every index: `{ "", 0, indexCount }`. The JSON path does the same.

### Skin blob (`skinOffset`)

Absent when `skinOffset` is 0. A reader that ignores the slot still loads the bind-pose vertices.

| Field | Type |
| --- | --- |
| `nodeCount`, `bindingCount`, `vertexCount` | 3 × `u32`. `vertexCount` must match the header |
| nodes | `nodeCount` records, parents before children |
| bindings | `bindingCount` records |
| joints | `vertexCount × 4` × `u16`. `0xFFFF` means unused |
| weights | `vertexCount × 4` × `f32` |

Each node record:

| Field | Type |
| --- | --- |
| path length | `u16` |
| path | UTF-8 bytes. Empty is the imported root |
| parent | `i32`. `-1` for the root |
| position | `f32` xyz |
| rotation | `f32` xyzw |
| scale | `f32` xyz |

Each binding record:

| Field | Type |
| --- | --- |
| node index | `i32` |
| offset matrix | 16 × `f32`, column-major |

A rigid part uses the identity as its offset matrix. A bone uses its inverse bind matrix.

`bindingCount` and `nodeCount` are at most 4096. A truncated skin blob is ignored and the bind pose still loads.

### Blend shape blob (`morphOffset`)

Absent when `morphOffset` is 0.

| Field | Type |
| --- | --- |
| `morphCount` | `u32`, at most 4096 |

Then, for each shape, tightly packed:

| Field | Type |
| --- | --- |
| `nameLen` | `u16` |
| `name` | `nameLen` UTF-8 bytes |
| `moved` | `u32`: how many vertices the shape moves |
| `vertices` | `moved × u32`: which vertices |
| `positions` | `moved × 3 × f32`: what is added to each position at weight 1 |
| `normals` | `moved × 3 × f32`: what is added to each normal at weight 1 |

Only the vertices a shape moves are stored. The loader drops the whole blob when it is truncated or names a vertex the mesh does not have. The rest of the mesh still loads.

## Version rules

- A file whose major version is not 1 is rejected: the loader logs and returns `false` or a null asset.
- The minor version may grow when a new blob takes a slot of the table of contents. A v1 reader ignores an optional blob it does not know as long as the slots it does know stay `0`.
- An unknown `vertexFormat`, a wrong `stride` or a range that runs past the end of the file fails the load. It does not crash.
- A v1 loader skips `reserved[]` and a non-zero `boundsOffset`.

## Limits

- The format has no compression.
- v1 does not cap `submeshCount` or the `nameLen` of a submesh. A hostile file can make the loader allocate large vectors. Load `.mhmesh` files only from content you trust.

## Writer

```cpp
bool mh::meshHasVertexColor(const Mesh& mesh);
bool mh::writeMeshBinary(const Mesh& mesh, const std::filesystem::path& path);
bool mh::writeMeshBinary(const Mesh& mesh, const std::filesystem::path& path, std::uint32_t vertexFormat);
```

- `writeMeshBinary(mesh, path)` writes v1 with `indexType` `u32` and the reserved fields at zero. It picks the vertex layout itself.
- It writes format 2 when a vertex of the mesh has a colour other than white or an alpha other than 1 (`meshHasVertexColor`), because format 1 cannot hold them.
- It writes format 1 otherwise.
- The three-argument overload writes the format it is given, `1` or `2`.

The editor's cookers (`BlendImport`, `PrimitiveMesh`) write `.mhmesh` through this API.

### Offline tools

| Tool | What it does |
| --- | --- |
| `tools/json_mesh_to_mhmesh.py` | Converts any cooked JSON mesh to `.mhmesh`. |
| `tools/gen_cube_mhmesh.py` | Writes the cube. It is a thin wrapper over the converter. |
| `tools/verify_mhmesh.py` | Checks a format 1 file against the JSON mesh it came from. It does not read format 2. |

## Virtualized mesh (`.mhvmesh` v3)

A mesh with a virtualized form has a second file beside its `.mhmesh`, with the same name and the extension `.mhvmesh`: the mesh cut into clusters of triangles with coarser clusters over them, in pages (`VirtualMesh.h`, and Virtualized geometry in `ARCHITECTURE.md`). The editor cooks it from the `.mhmesh` (`buildVirtualMesh`, `writeVirtualMesh`) when the asset asks for it. `openVirtualMesh` reads everything before the pages through `mh::files` and keeps the file open; `readVirtualPage` then reads one page. `readVirtualMesh` reads all of it. A `VirtualGeometry` node object draws it.

Little-endian, with no padding between the blocks, which follow the header in this order. A pack stores the file as it is, not deflated, so that a page can be read from the pack by itself.

Version 2 is still read. Its only difference is a vertex's last word, which is the bitangent's sign as an `f32`, 1 or -1: such a vertex is white. The proxy vertices are the same in both.

### Header (88 bytes)

| Offset | Size | Field | Notes |
| ---: | ---: | --- | --- |
| 0 | 4 | `magic` | bytes `M H V M` |
| 4 | 4 | `version` | `2` |
| 8 | 4 | `flags` | `0` |
| 12 | 4 | `sourceTriangles` | triangles of the authored mesh |
| 16 | 4 | `materialCount` | |
| 20 | 4 | `clusterCount` | |
| 24 | 4 | `pageCount` | |
| 28 | 4 | `vertexCount` | of every page together |
| 32 | 4 | `clusterVertexCount` | of every page together |
| 36 | 4 | `triangleCount` | of every page together |
| 40 | 4 | `proxyVertexCount` | |
| 44 | 4 | `proxyIndexCount` | |
| 48 | 4 | `proxySubMeshCount` | |
| 52 | 4 | `materialBytes` | size of the material names block |
| 56 | 24 | `boundsMin`, `boundsMax` | 2 × `f32` xyz |
| 80 | 4 | `proxyError` | `f32`: how far the coarse form stands out of the authored mesh at most, in the mesh's units |
| 84 | 4 | `reserved` | `0` |

### Blocks

| Block | Size | Content |
| --- | --- | --- |
| Material names | `materialBytes` | For each material: `u16` length, then that many UTF-8 bytes. The names are the authored mesh's sub-meshes, in their order. Zeros to a multiple of four at the end. |
| Clusters | `clusterCount × 80` | See below. A page's clusters, then the next page's. |
| Cluster sources | `clusterCount × 4` | `u32`: for each cluster, the page whose clusters it replaces. `0xFFFFFFFF` for a cluster of the authored mesh. |
| Pages | `pageCount × 32` | See below. |
| Coarse vertices | `proxyVertexCount × 48` | The vertices of a coarse form of the whole mesh, as a page's. |
| Coarse indices | `proxyIndexCount × 4` | `u32` into the coarse vertices. |
| Coarse ranges | `proxySubMeshCount × 12` | `u32` material, `u32` first index, `u32` index count. |
| Page data | | For each page, in order: its vertices, its cluster vertices, its triangles. |

A page is the clusters of one group, which the group's coarser form replaces together. Page 0 holds the clusters nothing replaces. A page's record:

| Offset | Size | Field | Notes |
| ---: | ---: | --- | --- |
| 0 | 8 | `clusterFirst`, `clusterCount` | its clusters |
| 8 | 8 | `vertexFirst`, `vertexCount` | its vertices, counted over every page's |
| 16 | 8 | `clusterVertexFirst`, `clusterVertexCount` | its cluster vertices |
| 24 | 8 | `triangleFirst`, `triangleCount` | its triangles |

Each range starts where the page before it ends, so a page's data starts `vertexFirst × 48 + (clusterVertexFirst + triangleFirst) × 4` bytes into the page data. Its parts:

| Part | Size | Content |
| --- | --- | --- |
| Vertices | `vertexCount × 48` | Eleven `f32`, position xyz, normal xyz, uv, tangent xyz, and a `u32`: its top bit is set when the bitangent's sign is negative, bits 0 to 9, 10 to 19 and 20 to 29 are the red, green and blue of the vertex's colour, each the square root of the channel times 1023, and bit 30 is the opposite of bit 29 (`packVirtualShade`). A vertex that two pages or two materials use is there once for each. |
| Cluster vertices | `clusterVertexCount × 4` | `u32`: for each cluster, the vertices it uses, counted over every page's vertices (less `vertexFirst`, a place in this page's). |
| Triangles | `triangleCount × 4` | `u32`: three places in the cluster's vertices, eight bits each, the first in the low bits. |

A cluster record:

| Offset | Size | Field | Notes |
| ---: | ---: | --- | --- |
| 0 | 16 | `bounds` | `f32` centre xyz and radius, around its own triangles |
| 16 | 16 | `lodBounds` | the sphere of the group it was made from |
| 32 | 16 | `parentBounds` | the sphere of the group that replaces it |
| 48 | 4 | `lodError` | `f32`, in the mesh's units. `0` for the authored mesh |
| 52 | 4 | `parentError` | `f32`. `3e38` when nothing replaces it |
| 56 | 4 | `vertexOffset` | into the cluster vertices, within its page's |
| 60 | 4 | `triangleOffset` | into the triangles, within its page's |
| 64 | 4 | `vertexCount` | 192 at most |
| 68 | 4 | `triangleCount` | 128 at most |
| 72 | 4 | `material` | one material a cluster |
| 76 | 4 | `level` | `0` for the authored mesh |

The loader rejects a file with another magic or version (a version 1 file has to be cooked again), one that is cut short, and one that fails `checkVirtualMesh`: pages that do not follow one another or do not cover the clusters, a cluster outside its page or over its limits, a cluster in page 0 that something replaces or the other way round, an error that falls toward the root, or a parent's sphere that does not hold its cluster's. A page read by itself is refused when a place in it names a vertex the page does not have.

## What mesh import writes

The editor's mesh import writes the cooked `.mhmesh`, and PNG textures, next to the scene.

**Formats.** The importers built into Assimp are enabled: obj, gltf/glb, dae, stl, ply, 3ds and the rest of that set. USD is not included.

**Sources.** The original model, and the external textures it referenced, are copied under `Source/` in the project. `project.json` records that path as `source`.

- `Source/` stays in the project and in git.
- Content listings skip `Source/` by its folder name.
- An asset with no `source` is cooked only and cannot be reimported.

**Axis.** `project.json` records `axis` for each mesh. `blender` rotates Z-up to Y-up and is stored only for `.blend` files. Every other format stays `yup`.

**Textures.** Images cook to PNG. Albedo is tagged sRGB and other maps linear. The tag is metadata: the cook does not gamma-convert the pixels.

**Scale.** The first import of a source whose positions exceed 1000 units bakes a power-of-ten `importScale` into the cooked `.mhmesh` and stores that value on the mesh in `project.json`. A reimport bakes the stored scale and does not fit it again.

**Packaging.** **File > Build Game** copies the project files into the package and leaves `Source/` out. Content listings also skip the `Build` folder. On Windows the package is `<project>/Build/Windows/<name>.exe` with the runtime DLLs and shaders beside it, where `<name>` is the `executable` value of `project.json` (Project Settings > General); when that value is missing or unusable the file is `game.exe`.
