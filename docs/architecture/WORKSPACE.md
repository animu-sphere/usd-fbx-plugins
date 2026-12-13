# Workspace architecture

| Component | Responsibility |
|---|---|
| `libs/fbxCore` | Own the parsed scene, configure the vendored parser, and validate load settings independently of USD. |
| `libs/fbxUsdAuthoring` | Author a temporary layer with standard USD schemas from the evaluated FBX scene. |
| `plugins/usdFbxFileFormat` | Register the format, acquire the ArAsset, validate arguments, and publish complete layer data. |
| `tests` | Exercise the public USD entry points with project-authored fixtures and a memory-backed test resolver. |

The two libraries link statically into the plugin. The install tree contains the plugin, registration resources, manifest, and licenses. ufbx headers and symbols are internal to the build.

## Build and runtime

The workspace and standalone bundle use the same CMake targets. The workspace builds the CTest suite by default. The standalone bundle resolves its libraries and vendored source from the repository checkout. Generated `plugInfo.json` is written to `plugin/resources/usdFbxFileFormat/` in the build and install trees, with the shared library in `lib/`.

The OpenStrata manifest targets CY2026, the `usd` profile, and OpenUSD 26.08 with the runtime's C++ ABI. The configuration follows the workspace and runtime conventions in usd-gltf-plugins at commit `419966567e422cc85408c2c902b23e849a7e110f`. The CI generator is pinned to OpenStrata 0.23.20. [usd-gltf-plugins workspace](https://github.com/animu-sphere/usd-gltf-plugins/blob/419966567e422cc85408c2c902b23e849a7e110f/docs/architecture/WORKSPACE.md) · [OpenStrata 0.23.20](https://github.com/animu-sphere/open-strata/releases/tag/v0.23.20)

## Registration and layer lifetime

The plugin registers extension `fbx`, format ID `openstrata-fbx`, and target `usd`. The `usd` target allows the normal `Usd.Stage.Open` and composition paths to select the plugin. OpenUSD rejects duplicate registrations for the same extension and target. Configure plugin discovery so that only one provider of the `fbx`/`usd` pair is present in a process.

`Read` opens the resolved path through ArResolver and uses the ArAsset buffer. The file format releases the buffer after parsing. The plugin authors Sdf specs on a temporary layer so that authoring can run inside the change block OpenUSD uses during reload. The plugin installs new layer data after authoring succeeds. Reload failures preserve the preceding contents. Metadata-only reads author the pseudo-root metadata, including `defaultPrim`, without authoring prim specs.

File-format arguments specific to FBX are reserved for later milestones. Unknown arguments fail with a diagnostic. OpenUSD handles its standard `target` selector. The source layer disables editing and saving. Use USD layers for overrides. The imported data can be serialized or exported as USDA.
