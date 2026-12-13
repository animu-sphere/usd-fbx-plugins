# Capability matrix

Local verification uses OpenUSD 26.08 on macOS arm64. The ASCII FBX 7.4 fixture `tests/fixtures/triangle.fbx` was authored for this repository. Expected transforms and vertex positions are calculated from its explicit axis, unit, translation, and rotation values. It has no DCC exporter.

| Capability | Status | Evidence and limits |
|---|---|---|
| ASCII FBX 7.4 | Supported | The project-authored static triangle fixture passes `usdchecker`, opens through `Usd.Stage.Open`, and exports as USDA with `usdcat`. |
| Binary FBX and other FBX versions | Untested | Awaiting redistributable fixtures and corresponding expectations. |
| Hierarchy, polygon topology, and evaluated transforms | Partial | Triangle, nested nodes, geometric transform isolation, name collisions, and axis and unit conversion have numeric coverage. Other transform modes and topology need more coverage. |
| Reference, Payload, and USD overrides | Supported | The fixture composes via its default prim in a Y-up meter stage. |
| Read-only layer, metadata-only read, and reload | Supported | Integration checks layer permissions, USDA export, diagnostics, updated contents, and failed reload. |
| ArAsset I/O and concurrent reads | Supported | The CTest test resolver serves distinct memory-backed FBX URIs from multiple threads. |
| Same-extension plugin coexistence | Untested | OpenUSD registry rules apply. See [registration and layer lifetime](../architecture/WORKSPACE.md#registration-and-layer-lifetime). |
| Clean-install discovery | Supported | CTest installs to a fresh prefix and opens a stage through the installed registration. |
| Malformed input handling | Partial | Invalid input and a failed reload are covered. Authoring fuzzing and sanitizer coverage are pending. |
| Normals, UVs, colors, and material subsets | Unsupported | Scheduled for static scene and look development work. |
| Materials, textures, and embedded-media resolution | Unsupported | Scheduled for look development. |
| Animation, skinning, and blend shapes | Unsupported | The bootstrap authors static meshes and nodes. |
| Cameras, lights, native instances, and user properties | Unsupported | Scheduled for later scene work. |
| DCC exporter compatibility | Untested | Blender, Maya, 3ds Max, MotionBuilder, Unity, Unreal Engine, and Mixamo need separate evidence. |
| Interactive viewing and rendering | Untested | The local headless runtime failed to start its renderer for both FBX and native USDA. |
| Windows and Linux | Untested | Hosted runtime results are pending. |
