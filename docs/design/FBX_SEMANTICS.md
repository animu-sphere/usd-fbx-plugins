# Bootstrap FBX semantics

## Paths and transforms

The default prim is `/Root`. Each FBX model becomes an Xform below that root. The importer sanitizes names with `TfMakeValidIdentifier` and assigns numeric suffixes in sibling order when names collide. An empty source name uses `Node` as its stem. The model prim preserves the source name as `displayName` and `customData.fbxSourceName`.

A model with a mesh reserves its `Geometry` child. The geometric transform is authored on that child and the mesh is authored at `Geometry/Mesh`. An FBX child of the model remains a sibling of the geometry branch and inherits only node transforms.

The stage records Y-up and meters. ufbx normalizes the FBX axes, handedness, and length units. The root Xform carries the space conversion, so references and payloads include the conversion. Mesh points are authored in their local geometry space. If all source axes are absent, the importer assumes right-handed Y-up. Incomplete or invalid source axes fail the read. Compose the normalized asset in a Y-up meter stage or supply an additional transform for the host convention.

Transforms use evaluated matrices in `xformOp:transform`. For special scale inheritance, the importer first checks whether ordinary hierarchy composition reproduces the evaluated world matrix. If a correction is needed, it inverts the parent matrix and verifies the reconstruction. A singular parent that needs compensation causes the entire read to fail and identifies the affected prim.

## Meshes and bounds on work

The mesh mapping preserves polygon counts, point indices, and winding. Each mesh uses subdivision scheme `none`. A mesh with invalid polygon indices, polygons with fewer than three corners, or points outside the finite `point3f` range fails the read.

The bootstrap limits each asset to 128 MiB of input, 256 MiB each for ufbx temporary and result allocations, 128 levels of FBX hierarchy, and 100,000 authored nodes. Authoring allows up to two million mesh points and eight million face corners cumulatively, including repeated geometry, and up to 1,024 bytes per node name. These are initial implementation limits.

The importer leaves external asset loading disabled and skips embedded media and animation data. Embedded-media package resolution is scheduled for the material milestone.
