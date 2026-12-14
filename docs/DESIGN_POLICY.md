# usd-fbx-plugins Design Policy

- Status — Draft RFC
- Date — 2026-12-13
- Project — `animu-sphere/usd-fbx-plugins`
- Related projects — `usd-gltf-plugins` and OpenStrata

## 1. Vision

Connect FBX assets to the OpenUSD pipeline through a read-only `SdfFileFormat` without a required Autodesk FBX SDK dependency. Use USD references, payloads, and overrides so authors can edit in USD while retaining the source FBX.

```python
from pxr import Usd
stage = Usd.Stage.Open("character.fbx")
```

```sh
usdview character.fbx
usdcat character.fbx -o character.usda
```

These examples describe the intended workflow. Current coverage is tracked in the [capability matrix](compatibility/CAPABILITY_MATRIX.md).

## 2. Principles

| Principle | Policy |
|---|---|
| SDK-free | Build and run without the Autodesk FBX SDK. |
| USD-native | Prefer standard USD schemas and composition. |
| Fidelity first | Prioritize evaluated transforms, deformation, and animation. |
| Resolver-native | Use ArResolver and ArAsset for asset I/O. |
| Read-only | Author edits in USD layers and preserve the source FBX. |
| Evidence-driven | Back capability claims with tests, diagnostics, and a capability matrix. |
| OpenStrata-native | Align the runtime, ABI, build, and distribution with OpenStrata. |
| Minimal dependencies | Avoid unnecessary schemas, scene-sized intermediate representations, and shared infrastructure. |

## 3. Technical choices

| Area | Initial proposal |
|---|---|
| FBX backend | Vendor ufbx at a fixed commit. |
| Languages | C++20 and C99. |
| Build | CMake and OpenStrata. |
| OpenUSD | Evaluate 26.08 against OpenStrata runtime and ABI requirements. |
| Platforms | Validate Windows, Linux, and macOS in CI before making support claims. |
| License | Consider Apache-2.0 and retain third-party licenses. |
| File format | Verify supported ASCII and binary FBX versions with fixtures. |
| Materials | MaterialX OpenPBR with a universal UsdPreviewSurface fallback. |
| Animation | UsdGeom time samples and UsdSkel. |

Use ufbx for parsing, FBX semantics, and animation evaluation. Verify the USD representation independently of ufbx's feature coverage. The Autodesk FBX SDK may be used as an independent reference evaluator. Record dependency revisions and licenses and keep network access out of the build.

## 4. Architecture

| Component | Responsibility |
|---|---|
| `fbxCore` | Load, own, evaluate, and validate FBX scenes without USD dependencies. |
| `fbxUsdAuthoring` | Map FBX semantics to standard USD schemas. |
| `usdFbxFileFormat` | Register the format, validate arguments, read bytes through ArAsset, and populate the layer. |
| `usdFbxPackageResolver` | Resolve embedded media, pending a feasibility study. |
| `fbxInspect` | Optional future diagnostic CLI. |

OpenUSD calls the file format. The file format gets bytes through ArResolver and ArAsset, passes them to `fbxCore`, and passes the parsed scene to `fbxUsdAuthoring`. Keep ufbx types out of the public ABI. Use RAII and small normalized values where needed. Component boundaries are logical and may be linked into one shared plugin.

Author a temporary layer and publish its data after conversion succeeds. Verify metadata-only reads, reload, and concurrent reads. Register the format as read-only.

## 5. Workspace layout

Use `libs/` for the core and authoring components, `plugins/` for OpenUSD plugins, `third_party/ufbx/` for the vendored parser, `cmake/` for build helpers, `tests/` for fixtures and verification, and `docs/` for design, workspaces, compatibility, and the roadmap. Add scripts and CI configuration as the workflow requires them. Align exact manifest and workspace conventions with the verified OpenStrata and `usd-gltf-plugins` versions.

## 6. FBX to USD mapping

| FBX | USD | Considerations |
|---|---|---|
| Scene and nodes | SdfLayer and UsdGeomXform | Stable default prim and paths. |
| Mesh | UsdGeomMesh | Preserve polygon topology by default. |
| Normals, UVs, and colors | Normals and primvars | Resolve FBX mapping and reference modes. |
| Per-face material assignment | UsdGeomSubset | Preserve assignments by face. |
| Materials and textures | UsdShadeMaterial and shader networks | Document approximations of DCC-specific appearances. |
| Skeleton and skin | UsdSkelSkeleton, SkelRoot, and BindingAPI | Align bind, rest, and geometry bind transforms. |
| Blend shapes | UsdSkelBlendShape | Validate in-betweens and multiple targets. |
| Animation stack | Xform time samples and UsdSkelAnimation | One take supplies both Xform and joint animation. |
| Camera | UsdGeomCamera | Convert space and camera parameters. |
| Light | UsdLux | Account for differences in light quantities and units. |
| Instance | Internal reference and instanceable prim | Verify that instances can share the content. |
| User properties | `userProperties:fbx:*` or custom data | Validate types, collisions, and size. |
| Axes and units | Stage metadata and authored conversion | Verify both direct open and composition. |

Prefer standard schemas. Define prim-name sanitization, collision handling, source-name preservation, and stable reference targets early.

Use `/Root` as the asset composition boundary and place the FBX model hierarchy under `/Root/Scene`. Preserve source parent-child relationships, including groups defined in the FBX. Organize generated resources in scopes alongside `Scene`. [FBX scene semantics](design/FBX_SEMANTICS.md#paths-and-transforms)

## 7. Transforms

Account for rotation order, pre/post rotations, rotation and scaling pivots, offsets, geometric transforms, inherit modes, and negative scales. Prefer evaluated matrices in `xformOp:transform`. Use authored TRS only after verifying its semantics and numeric error.

Keep geometric transforms on the geometry branch. Ordinary FBX children inherit the node transform and bypass the geometry branch.

Derive USD local transforms from evaluated world matrices when USD and FBX scale inheritance differ. Check representability before inverting a parent and define the treatment of singular parents. Apply axis, handedness, and unit conversions consistently to points, normals, winding, skeletons, bind poses, animation, and cameras. USD does not use stage units or up-axis metadata to transform referenced assets automatically. Test direct open and composition. The initial normalization policy is a design decision.

## 8. Animation and characters

- Implement node animation and UsdSkel in stages.
- Select an animation stack through a format argument and use a deterministic default.
- Evaluate FBX interpolation in ufbx and bake USD time samples. Start with fixed-rate sampling and consider error-based adaptive sampling later.
- Define source FPS, time codes per second, start and stop times, nonzero starts, and subframes.
- Verify joint ordering, bind and rest transforms, geometry bind transforms, weights, and unsupported skin link modes.
- Report approximation or unsupported data when UsdSkel TRS cannot represent evaluated transforms such as shear.
- Verify blend shape vertex mapping, in-betweens, and animated weights.

A scene-wide variant set may eventually select stacks. Define the composition contract for animation and timing first, including node or camera animation outside the UsdSkel animation source.

## 9. Materials and textures

Use ufbx material interpretation and normalize only the parameters needed for standard shader networks. Author OpenPBR Surface in the MaterialX render context and UsdPreviewSurface in the universal context. Standard Surface is an alternative for the MaterialX context.

Document Lambert and Phong approximations. Prefer explicit metallic and roughness inputs and preserve distinctions between opacity and transmission, texture color spaces, normal maps, UV sets, and texture transforms. Defer layered textures and arbitrary DCC shader graphs.

## 10. Asset resolution

Open source FBX through ArResolver and ArAsset, including non-filesystem assets. Anchor external textures to the source FBX asset identifier. Define access policy for absolute paths, missing files, and other external assets.

Evaluate package-relative identifiers such as `character.fbx[textures/body.png]` for embedded media. Verify interaction between SdfFileFormat and ArPackageResolver, nested packages, resolver contexts, cache invalidation, and image readers. Explicit extraction is a fallback. Avoid implicit `.fbm` output. Cache identity may depend on resolved identity, revisions, arguments, and resolver context.

Define portable USD distribution separately. Embedded texture references may require the FBX resolver after conversion. Verify explicit media materialization when distributing standalone USD.

## 11. Format arguments

The importer implements the three animation arguments, `materialMode`, `skinning`, `blendShapes`, `cameras`, `lights`, and `instancing`. The remaining entries describe proposals for later milestones. [Material options](design/MATERIALS.md#materialx-mapping) · [Animation options and timing](design/FBX_SEMANTICS.md#animation) · [Character options](design/FBX_SEMANTICS.md#characters) · [Blend shape options](design/FBX_SEMANTICS.md#blend-shapes) · [Scene options](design/FBX_SEMANTICS.md#cameras-and-lights)

| Argument | Proposed default | Purpose |
|---|---|---|
| `animation` | `true` | Load animation. |
| `animationStack` | `first` | Select a take by name. |
| `animationStackIndex` | unset | Select a take by zero-based index instead of name. |
| `sampleRate` | `source` | Select a sampling rate. |
| `materials` | `true` | Load materials. |
| `materialMode` | `openpbr` | Select OpenPBR, Standard Surface, or Preview Surface. |
| `skinning` | `true` | Author UsdSkel skinning. |
| `blendShapes` | `true` | Author UsdSkel blend shapes. |
| `cameras` and `lights` | `true` | Load scene elements. |
| `instancing` | `true` | Share compatible mesh geometry through native USD instances. |
| `triangulate` | `false` | Triangulate meshes. |
| `upAxis` and `metersPerUnit` | `source` | Select axis and unit policy, pending verification. |
| `strict` | `false` | Enforce stricter treatment of unsupported features. |
| `preserveUserProperties` | `true` | Preserve source user properties. |

Expose arguments as they are implemented and verified. Diagnose unknown or invalid arguments and ensure accepted values contribute to layer identity.

## 12. OpenStrata and glTF alignment

Follow `usd-gltf-plugins` conventions for workspace layout, build and packaging, vendored dependencies, read-only registration, standard schemas, capability reporting, and clean-install discovery. Develop FBX-specific transform and animation semantics, material interpretation, embedded-media resolution, and pathological-input tests in this project.

Use OpenStrata for runtime, ABI, dependency resolution, builds, packaging, and CI. Maintain a standalone CMake build and keep OpenStrata optional at runtime. Share format-plugin infrastructure after multiple implementations demonstrate the same need.

## 13. Security and reliability

Treat FBX and embedded content as untrusted. Set and verify budgets for file size, memory, hierarchy depth, vertex count, decompressed data, and animation samples as those features are introduced. Validate indices, finite values, topology, cycles, and resolution paths. Define where access controls belong in the plugin and where they belong in ArResolver.

Exercise plugin authoring with sanitizers, fuzzing, and regression tests in addition to parser tests. Include the affected node or feature in diagnostics and distinguish approximation, missing data, and failed conversion.

## 14. Capability matrix and tests

Use `Supported`, `Partial`, `Unsupported`, and `Untested`. Record file versions and encodings, source DCC and exporter versions, fixtures, runtime, and known limitations. Verify redistribution rights for fixtures. Candidate exporters include Blender, Maya, 3ds Max, MotionBuilder, Unity, Unreal Engine, and Mixamo.

Compare numeric results first and use renders as supplementary evidence. Compare ufbx and USD evaluations for world transforms, topology, UVs, joints, deformed vertices, and blend-shape weights. Use independent DCC or Autodesk FBX SDK reference values where possible.

Verify references, payloads, reload, arguments, the default prim, clean installation, plugin coexistence, ArAsset I/O, concurrent reads, and malformed input.

## 15. Roadmap

The [roadmap](ROADMAP.md) records provisional milestones and exit criteria. Security, diagnostics, and testing are part of every milestone. The milestones express development order and do not commit to release dates.

## 16. Initial exclusions

Defer FBX export and round-trip fidelity, a custom rig runtime, arbitrary DCC shader graphs, complete geometry-cache support, custom USD schemas, and custom imaging plugins. Revisit them through separate proposals when needed.

## 17. Bootstrap decisions

- Verify the reference commits, manifests, CI, and ABI conventions of OpenStrata and `usd-gltf-plugins`.
- Pin OpenUSD and ufbx and record licensing.
- Define the format ID, target, collision behavior, and read-only contract.
- Define the root prim, naming, coordinates, units, and geometric transforms.
- Verify ArAsset input and investigate embedded-media resolution.
- Create a redistributable fixture with independent expected values.
- Document workspace architecture, FBX semantics, capabilities, and the roadmap.

## 18. References

- [usd-gltf-plugins](https://github.com/animu-sphere/usd-gltf-plugins)
- [OpenStrata](https://github.com/animu-sphere/open-strata)
- [ufbx](https://github.com/ufbx/ufbx)
- [OpenUSD](https://github.com/PixarAnimationStudios/OpenUSD)
- [Adobe USD Fileformat plugins](https://github.com/adobe/USD-Fileformat-plugins)

This RFC translates the original design proposal. The [workspace](architecture/WORKSPACE.md) and [FBX semantics](design/FBX_SEMANTICS.md) documents record decisions made during implementation.
