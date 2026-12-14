# OpenUSD FBX Plugins

Open FBX as a read-only OpenUSD layer using ufbx. The importer maps node transforms, polygon meshes, normals, UV sets, materials, animated linear skinning, animated blend shapes, cameras, and lights to standard USD schemas. Compatible meshes share native USD prototypes. Geometry binds to shared materials under `/Root/Materials`. Materials use OpenPBR Surface in the `mtlx` NodeGraph and provide a universal Preview Surface in the `preview` NodeGraph. The importer supports editing through USD references, payloads, and overrides. [Materials and textures](docs/design/MATERIALS.md)

**Prim path change in v0.6.1.** FBX models now live under `/Root/Scene`, and the shared mesh sources moved to `/Root/__Prototypes`. References and payloads that target the `/Root` default prim keep their target. Update overrides and explicit paths to its descendants as needed. [v0.6.1 migration notes](docs/releases/v0.6.1.md)

## Build and install

Use CMake 3.22 or newer, a C++20 compiler, and an OpenUSD 26.08 SDK built for the same runtime and C++ ABI as the host application. The ufbx sources are included in the repository. The build works offline with an installed SDK.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/openusd
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix /path/to/install
```

Add `/path/to/install/plugin/resources/usdFbxFileFormat` to `PXR_PLUGINPATH_NAME`. Use the Python bindings or tools from the same OpenUSD runtime.

```python
from pxr import Usd

stage = Usd.Stage.Open("tests/fixtures/triangle.fbx")
print(stage.GetDefaultPrim().GetPath())  # /Root
```

```sh
usdcat tests/fixtures/triangle.fbx -o triangle.usda
```

Set `materialMode=standardSurface` to use MaterialX Standard Surface or `materialMode=preview` to author only the universal graph. MaterialX rendering requires a consumer that supports the authored MaterialX node definitions. [Material options and mapping](docs/design/MATERIALS.md#materialx-mapping)

Animated FBX files select the first take by default. Select a take by name with `animationStack` or by zero-based position with `animationStackIndex`. Read the names before opening a stage to distinguish duplicate takes. [Animation options and timing](docs/design/FBX_SEMANTICS.md#animation)

```python
from pxr import Sdf, Usd

path = "tests/fixtures/animation.fbx"
metadata = Sdf.Layer.OpenAsAnonymous(path, metadataOnly=True)
print(list(metadata.customLayerData.get("fbxAnimationStacks", [])))  # ['Travel', 'Turn Left']

asset = Sdf.Layer.CreateIdentifier(path, {"animationStackIndex": "1", "sampleRate": "16"})
stage = Usd.Stage.Open(asset)
print(stage.GetStartTimeCode(), stage.GetEndTimeCode())  # -3.75 0.0
```

Skinned characters and facial blend shapes use UsdSkel. Use `skinning=false` to disable joint deformation, `blendShapes=false` to disable morph targets, or `animation=false` to inspect the static pose with the enabled deformers applied. [Character mapping and limits](docs/design/FBX_SEMANTICS.md#characters) · [Blend shape mapping and limits](docs/design/FBX_SEMANTICS.md#blend-shapes)

Use `cameras=false` or `lights=false` to omit those scene elements. Use `instancing=false` to import distinct, individually overridable mesh prims. [Camera and light mapping](docs/design/FBX_SEMANTICS.md#cameras-and-lights) · [Mesh instancing](docs/design/FBX_SEMANTICS.md#instancing)

With an OpenStrata CY2026 `usd` runtime for OpenUSD 26.08 installed, use `ost build` and `ost test` at the workspace root, or `ost plugin build plugins/usdFbxFileFormat` for a staged plugin bundle.

The [release workflow](.github/workflows/release.yml) builds `usd` packages for Linux x86_64, macOS arm64, and Windows x86_64, plus a Windows x86_64 `lookdev` package for OpenStrata Formations. See [GitHub Packages](https://github.com/orgs/animu-sphere/packages/container/package/usd-fbx-plugins) for published packages and the [release process](docs/architecture/WORKSPACE.md#releases) for package pins and dry runs.

See the [capability matrix](docs/compatibility/CAPABILITY_MATRIX.md) for tested coverage, the [workspace guide](docs/architecture/WORKSPACE.md) for build and runtime details, and the [roadmap](docs/ROADMAP.md) for later milestones.

## Community

See [Contributing](CONTRIBUTING.md) and the [Code of Conduct](CODE_OF_CONDUCT.md) before opening a pull request. [Support](SUPPORT.md) lists ways to get help, and the [Security Policy](SECURITY.md) explains private vulnerability reporting.

The project is licensed under [Apache-2.0](LICENSE). The bundled [ufbx source and license information](third_party/ufbx/README.md) is recorded separately.
