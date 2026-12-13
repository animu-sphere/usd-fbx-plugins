# FBX scene semantics

## Paths and transforms

The default prim is `/Root`. Each FBX model becomes an Xform below that root. The importer sanitizes names with `TfMakeValidIdentifier` and assigns numeric suffixes in sibling order when names collide. An empty source name uses `Node` as its stem. The model prim preserves the source name as `displayName` and `customData.fbxSourceName`.

A model with a mesh reserves its `Geometry` child. The geometric transform is authored on that child and the mesh is authored at `Geometry/Mesh`. An FBX child of the model remains a sibling of the geometry branch and inherits only node transforms.

The stage records Y-up and meters. ufbx normalizes the FBX axes, handedness, and length units. The root Xform carries the space conversion, so references and payloads include the conversion. Mesh points are authored in their local geometry space. If all source axes are absent, the importer assumes right-handed Y-up. Incomplete or invalid source axes fail the read. Compose the normalized asset in a Y-up meter stage or supply an additional transform for the host convention.

Transforms use evaluated matrices in `xformOp:transform`. For special scale inheritance, the importer first checks whether ordinary hierarchy composition reproduces the evaluated world matrix. If a correction is needed, it inverts the parent matrix and verifies the reconstruction. A singular parent that needs compensation causes the entire read to fail and identifies the affected prim.

## Animation

The importer evaluates one FBX animation stack, also called a take, per USD layer. Use `Sdf.Layer.CreateIdentifier` to pass arguments to `Usd.Stage.Open`, references, or payloads. Arguments contribute to layer identity.

| Argument | Default | Accepted values |
|---|---|---|
| `animation` | `true` | Use `false` to open the static pose and skip loading animation curves. With animation disabled, stack selection and sampling settings have no effect. |
| `animationStack` | `first` | `first` selects the first stack in the FBX file. Other values match a stack name exactly and case-sensitively. An absent or ambiguous name fails the read. |
| `sampleRate` | `source` | `source` uses the FBX frame rate. A positive finite number sets the samples per second. |

The selected stack's local range, or its reference range when ufbx finds no local range, determines playback. A range reported as zero to zero uses the earliest and latest keys of the selected stack when keys are present. Both endpoints are sampled, including a stop between steps. Sampling starts at the source start time and advances in seconds at the chosen rate. USD time codes equal source seconds multiplied by the FBX frame rate, which is authored as both `framesPerSecond` and `timeCodesPerSecond`. This preserves negative starts, nonzero starts, and subframes. Files without stacks open with the static pose and USD's default timing.

The authored transform default values come from the static FBX pose. At numeric time codes, the importer adds evaluated matrix time samples to any node or geometry transform that differs from its default at a sampled time. It applies the same axis, unit, and scale-inheritance rules as for the static pose. USD interpolates the authored matrices between samples. This approximates FBX interpolation, including rotation, stepped keys, and scale compensation between samples. Increase `sampleRate` to sample motion more closely.

References and payloads use USD's normal time-code conversion and any arc offset or scale. Set the host stage's playback range to include the composed motion. The imported layer authors timing metadata for direct opens, and metadata-only reads report the default take's timing without authoring prims.

Per read, animation is limited to 10,000 sample times, 50 million estimated evaluations of elements and connections, and one million authored matrix samples. ufbx evaluation uses separate 256 MiB temporary and result allocation limits. Invalid timing, exceeded limits, and transforms that cannot be represented in USD fail the read. Use a lower `sampleRate` or `animation=false` when sampling exceeds the evaluation budget. The importer covers node and mesh geometry transforms. Skinning, blend shapes, visibility, and material or camera property animation are outside its current coverage.

## Meshes and bounds on work

The mesh mapping preserves polygon boundaries and point indices. When converting handedness, ufbx reverses each face around its first corner and reorders its corner indices, normals, and UV assignments together. Each mesh uses subdivision scheme `none`.

Source normals use the mesh `normals` attribute with `faceVarying` interpolation. Source UV sets use indexed `texCoord2f[]` primvars with `faceVarying` interpolation and retain the source coordinates. The first set is `primvars:st`. Additional sets use sanitized source names, `uv` for an empty name, and numeric suffixes for collisions, including with `st`. Each primvar records its original set name in `customData.fbxSourceName`. Missing normals or UV sets leave the corresponding attributes unauthored. Unmapped corners in a UV set, including explicit FBX `-1` indices, point to a dedicated `(0, 0)` entry marked with `unauthoredValuesIndex`.

The read fails for malformed point or attribute indices, polygons with fewer than three corners, or authored geometry values outside their finite USD float range. The converter limits each asset to 128 MiB of input, 256 MiB of ufbx temporary allocations, 128 levels of FBX hierarchy, and 100,000 authored nodes. The ufbx result limit is 768 MiB for full scenes and 256 MiB for metadata and embedded-media reads. Cumulative mesh budgets include three million points, 12 million face corners, 256 MiB of normal and UV arrays including UV indices, and 100,000 UV sets. Repeated geometry counts toward those budgets. Node and UV set names have a limit of 1,024 bytes each.

ufbx's external file loading stays disabled. USD consumers resolve texture assets through Ar. [Materials and textures](MATERIALS.md)
