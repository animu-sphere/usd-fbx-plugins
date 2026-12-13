# OpenUSD FBX Plugins

Open FBX as a read-only OpenUSD layer using ufbx. The bootstrap imports static node transforms and polygon meshes into standard USD schemas. It supports editing through USD references, payloads, and overrides.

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

With an OpenStrata CY2026 `usd` runtime for OpenUSD 26.08 installed, use `ost build` and `ost test` at the workspace root, or `ost plugin build plugins/usdFbxFileFormat` for a staged plugin bundle.

See the [capability matrix](docs/compatibility/CAPABILITY_MATRIX.md) for tested coverage, the [workspace guide](docs/architecture/WORKSPACE.md) for build and runtime details, and the [roadmap](docs/ROADMAP.md) for later milestones.

The project is licensed under [Apache-2.0](LICENSE). The bundled [ufbx source and license information](third_party/ufbx/README.md) is recorded separately.
