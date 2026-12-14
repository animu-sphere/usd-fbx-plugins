# FBX scene semantics

## Paths and transforms

The default prim is `/Root`. A full read always creates `/Root/Scene`, an identity Xform that contains the FBX model hierarchy. Each model becomes an Xform, including nulls, groups, and models with identity transforms. The importer preserves the FBX parent-child relationships. It sanitizes names with `TfMakeValidIdentifier` and assigns numeric suffixes in sibling order when names collide. An empty source name uses `Node` as its stem. The model prim preserves the source name as `displayName` and `customData.fbxSourceName`.

Generated resources use fixed sibling paths `/Root/Materials`, `/Root/Skeletons`, and `/Root/__Prototypes`, each created on demand. An FBX model named `Materials` lives under `/Root/Scene/Materials`. Prim paths may change if an FBX re-export changes sibling order or internal element IDs. [v0.6.1 path migration](../releases/v0.6.1.md)

A model with a mesh reserves its `Geometry` child. The geometric transform is authored on that child and the mesh is authored at `Geometry/Mesh`. An FBX child of the model remains a sibling of the geometry branch and inherits only node transforms.

The stage records Y-up and meters. ufbx normalizes the FBX axes, handedness, and length units. The root Xform carries the space conversion, so references and payloads include the conversion. Mesh points are authored in their local geometry space. If all source axes are absent, the importer assumes right-handed Y-up. Incomplete or invalid source axes fail the read. Compose the normalized asset in a Y-up meter stage or supply an additional transform for the host convention.

Transforms use evaluated matrices in `xformOp:transform`. For special scale inheritance, the importer first checks whether ordinary hierarchy composition reproduces the evaluated world matrix. If a correction is needed, it inverts the parent matrix and verifies the reconstruction. A singular parent that needs compensation causes the entire read to fail and identifies the affected prim.

## Animation

The importer evaluates one FBX animation stack, also called a take, per USD layer. Use `Sdf.Layer.CreateIdentifier` to pass arguments to `Usd.Stage.Open`, references, or payloads. Arguments contribute to layer identity.

| Argument | Default | Accepted values |
|---|---|---|
| `animation` | `true` | Use `false` to open the static pose and skip loading animation curves. With animation disabled, stack selection and sampling settings have no effect. |
| `animationStack` | `first` | `first` selects the first stack in the FBX file. Other values match a stack name exactly and case-sensitively. An absent or ambiguous name fails the read. |
| `animationStackIndex` | unset | Use a zero-based decimal index in source order. An out-of-range index fails when animation is enabled. Supplying both selectors always fails. |
| `sampleRate` | `source` | `source` uses the FBX frame rate. A positive finite number sets the samples per second. |

When a take is selected, the layer's `customLayerData` includes `fbxAnimationStacks` (a string array in source order) and `fbxAnimationStackIndex` (the selected unsigned index). Metadata-only reads expose the same keys without sampling motion. Both keys are absent for static imports. Use the index for duplicate or empty names and for a take literally named `first`. Recheck indices after re-exporting an FBX because the exporter may reorder stacks.

To play different takes together, create a separate layer identifier for each take and reference or payload each identifier at a different prim path. Exporting an imported layer preserves the list as source metadata and includes motion samples only for the selected take.

The selected stack's local range, or its reference range when ufbx finds no local range, determines playback. A range reported as zero to zero uses the earliest and latest keys of the selected stack when keys are present. Both endpoints are sampled, including a stop between steps. Sampling starts at the source start time and advances in seconds at the chosen rate. USD time codes equal source seconds multiplied by the FBX frame rate, which is authored as both `framesPerSecond` and `timeCodesPerSecond`. This preserves negative starts, nonzero starts, and subframes. Files without stacks open with the static pose and USD's default timing.

The authored transform default values come from the static FBX pose. At numeric time codes, the importer adds evaluated matrix time samples to any node or geometry transform that differs from its default at a sampled time. It applies the same axis, unit, and scale-inheritance rules as for the static pose. USD interpolates the authored matrices between samples. This approximates FBX interpolation, including rotation, stepped keys, and scale compensation between samples. Increase `sampleRate` to sample motion more closely.

References and payloads use USD's normal time-code conversion and any arc offset or scale. Set the host stage's playback range to include the composed motion. The imported layer authors timing metadata for direct opens, and metadata-only reads report the default take's timing without authoring prims.

Per read, animation is limited to 10,000 sample times, 50 million estimated evaluations of elements and connections, and one million authored Xform matrices, joint poses, and blend weights combined. ufbx evaluation uses separate 256 MiB temporary and result allocation limits. Invalid timing, exceeded limits, and values that cannot be represented in USD fail the read. Use a lower `sampleRate` or `animation=false` when sampling exceeds the evaluation budget. Animation covers node and geometric transforms, skinning joints, and blend shape weights.

## Characters

Skinning is enabled by default. Pass `skinning=false` as an Sdf file format argument to disable joint deformation. Node and geometry transforms and enabled blend shapes still apply. A successfully bound mesh upgrades `/Root` to a `SkelRoot`. Each skinned mesh binds to a `Skeleton` in `/Root/Skeletons`. Joint tokens use paths relative to `/Root/Scene`, including unweighted ancestors of skin clusters. This preserves the existing joint names and ordering because `Scene` contributes no joint transform. Bones without a skin binding remain ordinary Xforms.

`bindTransforms` come from the clusters. For unweighted ancestors, the importer uses the FBX bind pose where available and the evaluated static transform otherwise. It expresses the mesh and joint bind transforms in the same space below `/Root`, so axis and unit conversion and composition apply once. `restTransforms` retain the evaluated static joint-local matrices. The geometry bind transform incorporates the FBX geometric transform. Per-control-point weights are normalized and padded with zeros to a fixed element size. Control points with no positive weights bind to a generated geometry joint, which follows the mesh and its geometric transform.

The selected take drives both ordinary Xforms and UsdSkel joints. Varying skeletons sample translation, quaternion rotation, and half-precision scale at the same times as the Xforms. OpenUSD uses the matrix rest pose at default time and evaluates the TRS samples at numeric time codes. Between samples, OpenUSD interpolates the TRS values. Animated poses with transforms that fail the TRS round-trip, such as shear, fail with a diagnostic. Use `animation=false` to read the matrix rest pose.

The importer supports one linear or rigid skin deformer per mesh with normalized cluster links. Dual-quaternion and blended skinning, other explicit link modes, and multiple skin deformers each produce a warning and skip joint deformation on the affected mesh. Invalid weights, singular bind transforms, and clusters that disagree on a common bind fail the read. The per-read skinning limits are 100,000 joints, 16 million influence slots including zero padding, and 10 million joint sample evaluations. Geometry caches and animation of visibility and materials are outside current coverage.

## Blend shapes

Blend shapes are enabled by default. Pass `blendShapes=false` as an Sdf file format argument to skip morph target and weight authoring. Each FBX blend channel with targets becomes a `BlendShape` prim below its mesh. The prim name uses a sanitized source name and a numeric suffix assigned in channel order. The original name is retained. Position and optional normal offsets use mesh-local control-point indices. Each channel has one sorted index array covering all its targets. Offsets for points absent from a target are zero. Per-point weights supplied by the FBX exporter are applied to the corresponding offsets.

The target with the largest absolute full weight becomes the primary shape at USD weight 1. The other full weights and the channel weight are divided by that primary full weight. This preserves signed and extrapolated weights. The primary and in-between offsets stay in the same geometry space as the mesh. The mesh binds its ordered targets through `SkelBindingAPI`. Joint transforms and blend weight animation share one `SkelAnimation` on a skinned mesh. A morph-only mesh binds to a jointless `Skeleton` next to the mesh under `Geometry`. Either binding upgrades `/Root` to a `SkelRoot`.

The default weight uses the static FBX channel value. When an evaluated weight differs from its default, the importer authors weights at the same times as the selected take's transforms. USD interpolates those weight samples between authored times. Use `animation=false` to keep the static expression. References and payloads remap the skeleton, animation, and blend shape relationship targets with the asset.

Invalid or duplicate control-point indices, offsets or channel weights outside finite USD float range, and normalized target weights within `1e-6` of zero or each other fail the read. Limits per read are 100,000 targets including in-betweens, 16 million source sparse offsets, 256 MiB of authored index and offset arrays, and 10 million channel sample evaluations.

## Cameras and lights

Pass `cameras=false` or `lights=false` as Sdf file format arguments to omit the corresponding attachments. Both features are enabled by default. The FBX model remains an Xform at its original position in the hierarchy under `/Root/Scene`. Its `Camera` or `Light` child carries the geometric transform and basis conversion, so other FBX children inherit the model transform alone. The importer reserves generated names for supported attachments even when the options suppress authoring, so source child paths remain stable. The selected take can animate both the model and attachment transforms.

Perspective and orthographic cameras use `UsdGeomCamera`. The importer maps FBX's +X view axis and +Y up to USD's −Z view axis and +Y up. Perspective cameras use ufbx's evaluated gate or field of view and convert the focal length from millimeters. Orthographic cameras use ufbx's evaluated view size. The importer converts focal length and aperture to tenths of a meter and clipping distances to meters. It bakes the default FBX transform scale into the orthographic view size and clip distances because the USD camera frustum extracts a rigid view. Zero values for unspecified focal length and clip planes use 35 mm, 0.01 m, and 1000 m, respectively. Lens offsets, focus and depth of field, target constraints, stereo rig relationships, camera switching, and camera property animation are outside current coverage. [UsdGeomCamera](https://openusd.org/release/api/class_usd_geom_camera.html)

Directional lights use `DistantLight` with parallel rays. Point and spot lights use `SphereLight` with `treatAsPoint`. Spot lights use `ShapingAPI`, with half the FBX outer cone angle and cone softness derived from the ratio of the inner and outer angles. Rectangle and sphere area lights use the corresponding USD schemas with their default local dimensions and FBX transforms. The importer copies color, uses ufbx's FBX intensity divided by 100, sets intensity to zero when FBX disables emission, and maps shadow enablement through `ShadowAPI`. Renderer brightness and falloff are approximate. FBX decay, IES profiles, light property animation, and volume lights are outside current coverage. [UsdLuxShapingAPI](https://openusd.org/release/api/class_usd_lux_shaping_a_p_i.html)

## Instancing

Two or more models attached to the same FBX mesh share one authored geometry source when the mesh has a uniform face material slot and no skinning, blend shape, or cache deformers. The `Geometry` prim on each model references the same source under the abstract Scope `/Root/__Prototypes` and is instanceable. The `__` prefix marks authored sources for internal use. USD composes runtime prototypes from these sources and exposes mesh topology, normals, and UVs at `Geometry/Mesh` through instance proxies. The geometric transform and direct material binding stay local to each instance root, so models can use different transforms and materials while sharing geometry.

Meshes with multiple face slots or deformers retain individual mesh prims for their bindings and deformation. Pass `instancing=false` to author ordinary mesh prims for all geometry. USD overrides can also clear `instanceable` on an individual `Geometry` prim before editing its descendants. References and payloads of the default prim include the prototype sources and materials. [USD scenegraph instancing](https://openusd.org/release/api/_usd__page__scenegraph_instancing.html)

## Meshes and bounds on work

The mesh mapping preserves polygon boundaries and point indices. When converting handedness, ufbx reverses each face around its first corner and reorders its corner indices, normals, and UV assignments together. Each mesh uses subdivision scheme `none`.

Source normals use the mesh `normals` attribute with `faceVarying` interpolation. Source UV sets use indexed `texCoord2f[]` primvars with `faceVarying` interpolation and retain the source coordinates. The first set is `primvars:st`. Additional sets use sanitized source names, `uv` for an empty name, and numeric suffixes for collisions, including with `st`. Each primvar records its original set name in `customData.fbxSourceName`. Missing normals or UV sets leave the corresponding attributes unauthored. Unmapped corners in a UV set, including explicit FBX `-1` indices, point to a dedicated `(0, 0)` entry marked with `unauthoredValuesIndex`.

The read fails for malformed point or attribute indices, polygons with fewer than three corners, or authored geometry values outside their finite USD float range. The converter limits each asset to 128 MiB of input, 256 MiB of ufbx temporary allocations, 128 levels of FBX hierarchy, and 100,000 authored nodes. The ufbx result limit is 768 MiB for full scenes and 256 MiB for metadata and embedded-media reads. Cumulative mesh budgets include three million points, 12 million face corners, 256 MiB of normal and UV arrays including UV indices, and 100,000 UV sets. A native instance prototype counts once toward these budgets. Node and UV set names have a limit of 1,024 bytes each.

ufbx's external file loading stays disabled. USD consumers resolve texture assets through Ar. [Materials and textures](MATERIALS.md)
