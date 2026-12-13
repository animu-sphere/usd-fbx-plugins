# Static FBX semantics

## Paths and transforms

The default prim is `/Root`. Each FBX model becomes an Xform below that root. The importer sanitizes names with `TfMakeValidIdentifier` and assigns numeric suffixes in sibling order when names collide. An empty source name uses `Node` as its stem. The model prim preserves the source name as `displayName` and `customData.fbxSourceName`.

A model with a mesh reserves its `Geometry` child. The geometric transform is authored on that child and the mesh is authored at `Geometry/Mesh`. An FBX child of the model remains a sibling of the geometry branch and inherits only node transforms.

The stage records Y-up and meters. ufbx normalizes the FBX axes, handedness, and length units. The root Xform carries the space conversion, so references and payloads include the conversion. Mesh points are authored in their local geometry space. If all source axes are absent, the importer assumes right-handed Y-up. Incomplete or invalid source axes fail the read. Compose the normalized asset in a Y-up meter stage or supply an additional transform for the host convention.

Transforms use evaluated matrices in `xformOp:transform`. For special scale inheritance, the importer first checks whether ordinary hierarchy composition reproduces the evaluated world matrix. If a correction is needed, it inverts the parent matrix and verifies the reconstruction. A singular parent that needs compensation causes the entire read to fail and identifies the affected prim.

## Meshes and bounds on work

The mesh mapping preserves polygon boundaries and point indices. When converting handedness, ufbx reverses each face around its first corner and reorders its corner indices, normals, and UV assignments together. Each mesh uses subdivision scheme `none`.

Source normals use the mesh `normals` attribute with `faceVarying` interpolation. Source UV sets use indexed `texCoord2f[]` primvars with `faceVarying` interpolation and retain the source coordinates. The first set is `primvars:st`. Additional sets use sanitized source names, `uv` for an empty name, and numeric suffixes for collisions, including with `st`. Each primvar records its original set name in `customData.fbxSourceName`. Missing normals or UVs leave the corresponding attributes unauthored.

The read fails for out-of-range point or attribute indices, polygons with fewer than three corners, or authored geometry values outside their finite USD float range. The converter limits each asset to 128 MiB of input, 256 MiB each for ufbx temporary and result allocations, 128 levels of FBX hierarchy, and 100,000 authored nodes. Cumulative mesh budgets include two million points, eight million face corners, 256 MiB of normal and UV arrays including UV indices, and 100,000 UV sets. Repeated geometry counts toward those budgets. Node and UV set names have a limit of 1,024 bytes each.

The importer leaves external asset loading disabled and skips embedded media and animation data. Embedded-media package resolution is scheduled for the material milestone.
