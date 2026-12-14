# Workspace architecture

| Component | Responsibility |
|---|---|
| `third_party/ufbx` | Build the vendored FBX parser as a C99 static library. |
| `libs/fbxCore` | Own the parsed scene, configure the vendored parser, and evaluate animation independently of USD. |
| `libs/fbxUsdAuthoring` | Author a temporary layer with standard USD schemas from the evaluated FBX scene. |
| `plugins/usdFbxFileFormat` | Register the file format and package resolver, acquire the ArAsset, validate arguments, and publish complete layer data. |
| `tests` | Exercise the public USD entry points with project-authored fixtures and a memory-backed test resolver. |

Each internal library puts headers that other workspace targets use under `include/<library>/` and implementation files under `src/`. `fbxUsdAuthoring` exposes `fbxUsdAuthoring/AuthorScene.h` to the file format plugin. Its other headers live with their implementations under `src/`.

```text
usdFbxFileFormat  (SHARED)
├── Fbx::UsdAuthoring  (fbxUsdAuthoring, STATIC)
│   ├── Fbx::Core  (fbxCore, STATIC)
│   ├── Fbx::OpenUSD  (fbxOpenUSD, INTERFACE)
│   └── Fbx::ufbx  (fbxUfbx, STATIC)
├── Fbx::Core
│   └── Fbx::ufbx
├── Fbx::ufbx
└── Fbx::OpenUSD
```

The three static libraries and the OpenUSD wrapper targets are internal to the build. The OpenUSD wrapper uses a monolithic SDK when it exports `usd_m` or `usd_ms`, in that order, and otherwise links the required component targets. `Fbx::OpenUSDImaging` enables image decoding tests when the SDK exports `hio`.

## Scene authoring

`AuthorScene` selects animation, initializes the temporary Sdf layer, and authors the root and scene prims for a full read. It collects eligible mesh instances before traversing the FBX hierarchy. `AuthorNode` visits child models, writes static transforms, and attaches geometry, cameras, and lights. It reserves attachment names even when the corresponding options disable authoring.

After traversal, `AuthorScene` runs the instance, material, skinning, blend shape, and animation passes in that order. `SceneBindings` carries material targets, deformation targets, and node paths between passes. Regular meshes and instance prototypes debit a single mesh budget. Animation keeps its node and optics tracks separate from the bindings and uses one sample budget across skeleton, blend shape, optics, and node tracks. Borrowed ufbx references are scoped to the import.

The `fbxIntegration` executable invokes the geometry, composition, animation, skinning, blend shape, scene, and material checks in the same sequence for workspace and installed builds. `FbxTestResolver` is a separate module that supplies memory-backed fixtures to those checks.

## Build and runtime

The repository root is the workspace CMake entry point. It builds the CTest suite by default and accepts `-DBUILD_TESTING=OFF` for a plugin-only build. `fbx.clean_install` exercises the workspace install tree. `fbx.standalone_install` configures and builds from the plugin directory in a fresh build tree, then runs the same import suite against the installed plugin.

Use `plugins/usdFbxFileFormat` as the CMake source directory for a standalone build. CMake resolves the shared target definitions and vendored ufbx sources from the repository checkout. This entry point builds without CTest. Both entry points use `VERSION` for the project and plugin versions and reconfigure when it changes. Configure and build work offline with an installed SDK.

```sh
cmake -S plugins/usdFbxFileFormat -B build/standalone-release \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/openusd
cmake --build build/standalone-release --config Release
cmake --install build/standalone-release --config Release --prefix /path/to/install
```

The build and install trees place `plugInfo.json` in `plugin/resources/usdFbxFileFormat/` and the plugin library in `lib/` on every platform, including the Windows DLL. The install also includes `openstrata.plugin.yaml` at the prefix root and the project and ufbx licenses in both the plugin resource tree and `share/licenses/usd-fbx-plugins/`.

Use a separate build directory per configuration with multi-config generators. Debug and Release share the fixed output paths within a build directory, so one build can overwrite the other's plugin and test resolver. On macOS, the USD-facing C++ targets use default visibility so OpenUSD can match `VtValue` RTTI during USDC export. The plugin's linker option keeps its symbols private.

The OpenStrata manifest targets CY2026, the `usd` profile, and OpenUSD 26.08 with the runtime's C++ ABI. The configuration follows the workspace and runtime conventions in usd-gltf-plugins at commit `419966567e422cc85408c2c902b23e849a7e110f`. The CI generator is pinned to OpenStrata 0.23.20. [usd-gltf-plugins workspace](https://github.com/animu-sphere/usd-gltf-plugins/blob/419966567e422cc85408c2c902b23e849a7e110f/docs/architecture/WORKSPACE.md) · [OpenStrata 0.23.20](https://github.com/animu-sphere/open-strata/releases/tag/v0.23.20)

Pull requests and pushes to `main` run `ost build` and `ost test` on Linux x86_64 (Ubuntu 24.04), macOS arm64 (macOS 15), and Windows x86_64 (Windows Server 2022). The [CI matrix](../../openstrata.ci.yaml) pins the CLI checksums, runtime identities, Python 3.13, and the Linux packages required by the SDK's CMake exports. The Windows Lookdev cell on `main` also tests the runtime used by Merlin's host-session Formations. After editing the matrix, run `ost ci generate github --out .github/workflows/ost-source-ci.yml --force` with the pinned CLI.

## Releases

The [release workflow](../../.github/workflows/release.yml) runs when a `vX.Y.Z` tag is pushed. The tag must match `VERSION`, and the OpenStrata workspace and package manifest versions must agree. Both CMake builds use `VERSION` for the plugin's version. A manual run builds, tests, and uploads the same packages as workflow artifacts. Releases include `usd` packages on all three platforms and a separate Windows x86_64 `lookdev` package. The Lookdev package uses the exact OpenUSD 26.08 OpenGL runtime pinned by Merlin's Windows Formation.

Each release build uses the corresponding main CI cell, runs the workspace tests, and checks the static binary, textured, transform animation, skinning, blend shape, and scene fixtures with `usdchecker` using the extracted bundle. The archive carries the project and ufbx license files under the plugin resources. The GitHub Release draft contains the archives, matching package manifests, SPDX SBOMs, in-toto build provenance, OCI pins, and a shared `SHA256SUMS`. Publish the draft in GitHub after reviewing the assets.

Tag runs upload each tested package to `ghcr.io/animu-sphere/usd-fbx-plugins` under `usdFbxFileFormat-<version>-<target>` and record the OCI and OpenStrata artifact digests in the release notes and `package-pins.tsv`. Use the digest-pinned OCI reference with `ost artifact pull`. GitHub initially creates container packages as private. Set the package visibility to **Public** in its settings on initial setup so the workflow's anonymous resolution check can pass. [Package settings](https://github.com/orgs/animu-sphere/packages/container/usd-fbx-plugins/settings) · [GitHub visibility documentation](https://docs.github.com/en/packages/learn-github-packages/configuring-a-packages-access-control-and-visibility#configuring-visibility-of-packages-for-an-organization) · [usd-gltf-plugins release workflow](https://github.com/animu-sphere/usd-gltf-plugins/blob/main/.github/workflows/release.yml)

## Registration and layer lifetime

The plugin registers extension `fbx`, format ID `openstrata-fbx`, and target `usd`. The `usd` target allows the normal `Usd.Stage.Open` and composition paths to select the plugin. OpenUSD rejects duplicate registrations for the same extension and target. Configure plugin discovery so that only one provider of the `fbx`/`usd` pair is present in a process.

The same library registers `UsdFbxPackageResolver` for package-relative image paths in FBX. The resolver opens the source through ArAsset and uses a geometry-free parse to serve image bytes. [Embedded image paths and lifetime](../design/MATERIALS.md#embedded-images)

`Read` opens the resolved path through ArResolver and uses the ArAsset buffer. The file format releases the buffer after parsing. The plugin authors Sdf specs on a temporary layer so that authoring can run inside the change block OpenUSD uses during reload. The plugin installs new layer data after authoring succeeds. Reload failures preserve the preceding contents. Metadata-only reads author the pseudo-root metadata, including `defaultPrim`, without authoring prim specs.

The FBX format accepts `animation`, `animationStack`, `animationStackIndex`, `sampleRate`, `materialMode`, `skinning`, `blendShapes`, `cameras`, `lights`, and `instancing`. Unknown arguments fail with a diagnostic. OpenUSD handles its standard `target` selector. The source layer disables editing and saving. Use USD layers for overrides. The imported data can be serialized or exported as USDA. [Material options](../design/MATERIALS.md#materialx-mapping) · [Animation options and timing](../design/FBX_SEMANTICS.md#animation) · [Character options](../design/FBX_SEMANTICS.md#characters) · [Scene options](../design/FBX_SEMANTICS.md#cameras-and-lights)
