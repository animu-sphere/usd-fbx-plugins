# Capability matrix

Verification uses pinned OpenUSD 26.08 runtimes on macOS arm64, Windows x86_64, and Linux x86_64. The project-authored `triangle.fbx` and `static-scene.fbx` fixtures use ASCII FBX 7.4. `static-scene-binary.fbx` encodes the same scene as the latter in binary FBX 7.5 with compressed arrays. Their numeric expectations derive from the source geometry and transform parameters.

Look development checks have run locally on macOS arm64 with OpenUSD 26.08. [Look fixture and graph conventions](../design/MATERIALS.md#verification)

The project-authored ASCII FBX 7.4 fixture `animation.fbx` has two takes and uses centimeters, Z-up, and 30 fps. Its transform and timing expectations come from hand-authored linear curves. Animation checks have run locally on macOS arm64 with OpenUSD 26.08.

The project-authored ASCII FBX 7.4 fixture `skinning.fbx` uses a three-point mesh and two weighted joints. Expected bind and rest matrices and deformed world-space points are calculated from the fixture's translations, 90-degree joint rotation, and a 1:3 weight blend. Character checks have run locally on macOS arm64 with OpenUSD 26.08.

The project-authored ASCII FBX 7.4 fixture `blend-shapes.fbx` uses two channels on a three-point mesh, with disjoint primary and in-between point indices and a jaw joint that rotates in opposite directions in two takes. A 60 fps host composes both takes with a payload offset and checks the resulting world-space points. Numeric expectations come from the fixture's offsets, animated weights, and joint transform. Facial animation checks have run locally on macOS arm64 with OpenUSD 26.08.

The project-authored ASCII FBX 7.4 fixture `scene.fbx` uses centimeters and Z-up. It includes two cameras, five supported light types and shapes, an unsupported volume light, and two models sharing a mesh with distinct transforms and materials. The expected lens and view dimensions, world transforms, and light parameters derive from the fixture values.

An additional local check opens Amazon Lumberyard Bistro v5.2 Exterior, Interior, and Interior Wine with the default animation settings. All three export directly to USDC and reopen in OpenUSD 26.08. The Wine variant exercises a partially mapped UV set. The asset is a manual verification input obtained separately from the project fixtures.

| Capability | Status | Evidence and limits |
|---|---|---|
| ASCII FBX 7.4 | Supported | The project fixtures open through `Usd.Stage.Open`, pass `usdchecker`, and export as USDA with `usdcat`. |
| Binary FBX 7.5 | Supported | The binary fixture opens and produces the same numeric results as the ASCII scene, including under references and payloads. It passes `usdchecker`. |
| Other FBX versions and encodings | Untested | Awaiting fixtures and numeric expectations. |
| Hierarchy, polygon topology, and evaluated transforms | Partial | Tests cover the fixed `/Root/Scene` boundary and collisions with generated resource and attachment names, triangles and quads, geometric transform isolation, axis and unit conversion, handedness, signed nonuniform scale, the three inherit modes, and rotation order with pre/post rotations, pivots, and offsets. |
| Reference, Payload, and USD overrides | Supported | Tests compose both encodings via the default prim in a translated Y-up meter stage and author a USD visibility override. |
| Read-only layer, metadata-only read, and reload | Supported | Integration checks layer permissions, USDA and USDC export, diagnostics, updated contents, and failed reload. |
| ArAsset I/O and concurrent reads | Supported | The CTest test resolver serves distinct memory-backed FBX URIs from multiple threads. |
| Same-extension plugin coexistence | Untested | OpenUSD registry rules apply. See [registration and layer lifetime](../architecture/WORKSPACE.md#registration-and-layer-lifetime). |
| Clean-install discovery | Supported | CTest installs to a fresh prefix and opens a stage through the installed registration. |
| Malformed input handling | Partial | Tests include malformed input, a failed reload, invalid point, normal, and UV indices, out-of-range UVs, and a singular parent requiring scale compensation. Authoring fuzzing and sanitizer coverage are pending. |
| Normals and UVs | Supported | Tests cover indexed face-corner normals, UV seams, partially mapped UV sets, direct per-point and constant UV sets, UV name collisions, and attribute ordering after handedness conversion. |
| Vertex colors | Unsupported | Scheduled for later work. |
| Material bindings and subsets | Supported | The look fixture checks direct bindings, face partitions, per-model slots on a shared mesh, and targets under references and payloads. |
| Preview Surface | Partial | Tests verify the universal output through the `preview` NodeGraph, with numeric Lambert, Phong, and PBR inputs. |
| MaterialX OpenPBR and Standard Surface | Partial | Tests verify the default OpenPBR surface and optional Standard Surface through the `mtlx` NodeGraph, including numeric FBX inputs, external and embedded images, references, payloads, and USDC export. [MaterialX mapping and limits](../design/MATERIALS.md#materialx-mapping) |
| External textures | Partial | Checks cover relative paths, named UV sets, an inverse UV transform, a missing image, relocation, and a texture beside the FBX in USDZ. Color and raw inputs use different color spaces. |
| Embedded PNG and JPEG | Partial | ArAsset and Hio checks cover standalone files and a memory-backed FBX. Tests exercise resolution across reload and the lifetime of an open image. OpenUSD 26.08 dispatch limits nested embedded images; those slots use material fallbacks. |
| Node and mesh geometry transform animation | Partial | Lists source takes in layer metadata, selects one by name or index, and bakes evaluated matrices. Tests cover duplicate names and invalid indices. Tests cover fractional and negative time codes, a custom sample rate, static opt-out, scale compensation, layer offsets and frame-rate conversion in composition, metadata-only reads, reload, and USDA export. [Animation options and limits](../design/FBX_SEMANTICS.md#animation) |
| Skeletal animation and linear skinning | Partial | UsdSkel tests check bind and rest transforms, normalized weights, unweighted points, and deformation under references and payloads and after USDC export. [Character mapping and limits](../design/FBX_SEMANTICS.md#characters) |
| Blend shapes, in-betweens, and weight animation | Partial | UsdSkel tests check sparse mapping, normal offsets, static and sampled weights, deformation with and without joint skinning, composition, and USDC export. [Blend shape mapping and limits](../design/FBX_SEMANTICS.md#blend-shapes) |
| Perspective and orthographic cameras | Partial | Checks verify source parenting and model transform overrides, view axes, focal length, projection, meter clipping ranges, animation of camera transforms, references, payloads, and USDC export. [Camera mapping and limits](../design/FBX_SEMANTICS.md#cameras-and-lights) |
| Point, directional, spot, and area lights | Partial | Checks cover standard UsdLux types, source parenting and model transform overrides, emission axes, color and intensity, shadow enablement, and cone shaping. Renderer photometry and volume light mapping remain outside this coverage. [Light mapping and limits](../design/FBX_SEMANTICS.md#cameras-and-lights) |
| Native mesh instances | Partial | Checks verify shared prototypes, distinct material bindings and transforms, instance proxies, opt-out, references, payloads, and USDC export. Meshes with multiple face slots or deformers stay expanded. [Instancing limits](../design/FBX_SEMANTICS.md#instancing) |
| Geometry caches, user properties, and other animated properties | Unsupported | Animation of visibility and properties of materials, cameras, and lights remains outside current coverage. |
| DCC exporter compatibility | Untested | Blender, Maya, 3ds Max, MotionBuilder, Unity, Unreal Engine, and Mixamo need separate evidence. |
| Interactive viewing and rendering | Partial | `usdview` rendered the Bistro scenes with Storm/Metal on macOS arm64. The tested runtime rendered the geometry with fallback values for DDS textures. |
| Windows x86_64 and Linux x86_64 | Supported | The workspace tests and the extracted bundle's binary fixture check pass on Windows Server 2022 and Ubuntu 24.04 with [the pinned OpenStrata runtimes](../../openstrata.ci.yaml). |
