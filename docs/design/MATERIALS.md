# FBX materials and textures

`AuthorMaterials` groups face assignments and reuses networks by FBX material ID and resolved UV primvar names. `MaterialChannels` maps FBX properties to shader inputs. `TextureSource` resolves texture paths, wrapping, and UV transforms. `AuthorPreviewSurface` and `AuthorMaterialX` write the Sdf shader graphs. `MaterialBinding` writes binding relationships and face subsets.

## Scene structure

```text
/Root                              Xform or SkelRoot and default prim
  /Scene                           Xform containing the source hierarchy
    /Model                         FBX model Xform
      /Geometry                    Xform for the geometric transform
        /Mesh                      Mesh
          /Material_0              GeomSubset, when a face subset needs a binding
  /Materials                       Scope
    /Material_0                    Material, with outputs:surface and outputs:mtlx:surface
      /preview                     NodeGraph, with outputs:surface
        /surface                   UsdPreviewSurface
        /diffuseColorPrimvar       UsdPrimvarReader_float2
        /diffuseColorTransform     UsdTransform2d, when needed
        /diffuseColorTexture       UsdUVTexture
      /mtlx                        NodeGraph, with outputs:surface
        /surface                   MaterialX OpenPBR Surface
        /base_colorPrimvar         MaterialX geompropvalue
        /base_colorTransform       MaterialX transformmatrix, when needed
        /base_colorTexture         MaterialX image
        /base_colorTint            MaterialX multiply, when needed
```

The Material connects its universal surface output to `preview.outputs:surface` and its MaterialX surface output to `mtlx.outputs:surface`. Each NodeGraph contains its terminal shader and all auxiliary nodes. [OpenUSD MaterialX architecture](https://openusd.org/dev/api/_page__material_x__in__hydra__u_s_d.html) · [usd-gltf-plugins material graph design](https://github.com/animu-sphere/usd-gltf-plugins/blob/419966567e422cc85408c2c902b23e849a7e110f/docs/architecture/MATERIAL_FACTORS.md)

Materials are authored on demand under the fixed `/Root/Materials` Scope and named `Material_{index}` using the zero-based FBX material index. The source name is preserved as `displayName` and `customData.fbxSourceName`. When a shared material needs different primvar names or a texture fallback on another mesh, an additional material with a numeric suffix holds that graph. A top-level FBX model named `Materials` keeps its name at `/Root/Scene/Materials`.

Bindings use each FBX model's material slots. A single material covering the mesh binds directly. Per-face assignments use the `materialBind` family of face subsets. A complete family is a partition. A family with unassigned faces is non-overlapping. Material and shader targets stay below the default prim so they compose through references and payloads.

## Preview Surface mapping

Diffuse and emissive constants use the color multiplied by its factor. Roughness and metallic use ufbx's PBR values and clamp to the unit interval. Lambert gets roughness 1 when the source has no roughness. Phong uses ufbx's shininess conversion in the metallic workflow. Its legacy specular color, reflection and exponent textures are omitted from Preview Surface. For legacy transparency, opacity is one minus the transparency factor times the mean of the transparent RGB components. An explicit PBR opacity takes precedence. Preview Surface approximates the appearance with base color, metallic, roughness, emission, opacity, and normals.

The supported texture inputs are diffuse color, emissive color, metallic, roughness, opacity, and tangent-space normal. Color maps sample RGB as sRGB with the authored color and factor applied as tint. Scalar maps sample red as raw data. Normal maps sample raw RGB and remap the unit interval to signed components. Normal-map tangent frames depend on the renderer. [UsdPreviewSurface specification](https://openusd.org/release/spec_usdpreviewsurface.html)

Textures select a UV set by its FBX name. An empty or `default` selector uses the first set if there is no exact match. Wrap modes map to repeat or clamp. An FBX inverse UV transform that fits a 2D scale, rotation and translation uses `UsdTransform2d`. An unsupported transform or missing UV set leaves the corresponding constant or shader fallback in use.

## MaterialX mapping

| `materialMode` | Authored surface outputs |
|---|---|
| `openpbr` (default) | MaterialX OpenPBR Surface and universal Preview Surface |
| `standardSurface` | MaterialX Standard Surface and universal Preview Surface |
| `preview` | Universal Preview Surface |

Pass the value in the Sdf file format arguments, for example with `Sdf.Layer.CreateIdentifier("asset.fbx", {"materialMode": "standardSurface"})`. The materials use standard MaterialX node IDs. Rendering the MaterialX graph requires a consumer with the matching node definitions, such as a MaterialX-enabled OpenUSD 26.08 runtime with MaterialX 1.39.5. Graph authoring uses the OpenUSD SDK without linking to MaterialX. [MaterialX third-party support](https://materialx.org/ThirdPartySupport.html)

The MaterialX graph maps base color, metalness, roughness, emission, opacity, and tangent-space normals. It also maps the explicit FBX values ufbx exposes for diffuse roughness, specular weight, specular color, specular IOR, transmission weight and tint, coat weight, color and roughness, and the thin-walled flag. MaterialX keeps physical transmission and opacity on distinct inputs. Lambert uses zero specular weight. Phong uses ufbx's roughness approximation and maps legacy transparency to opacity. Scalar opacity is repeated across RGB for Standard Surface.

For the OpenPBR properties recognized by ufbx, the MaterialX graph retains separate base weight and base color, as well as emission color and the source luminance multiplied by its weight when authored. Standard Surface uses that numeric luminance as relative emission strength. For other FBX materials, emission factors are folded into color and used with unit emission strength. This preserves relative factors without calibrating legacy emission to physical luminance. Height and displacement maps, layered textures, subsurface and fuzz lobes, and arbitrary DCC graphs remain outside the current mapping.

MaterialX uses the same file paths and UV selection for external and embedded images. A MaterialX matrix node carries the supported inverse UV transform. Color images carry sRGB metadata and use a multiply node for tint. Scalar images sample red and tangent-space normal images feed a MaterialX normal-map node. Texture fallback values and named UV sets follow the same source mapping as Preview Surface. Renderer handling of transmission, tangent frames, and color management can affect the resulting appearance.

## External images

External image paths are anchored to the FBX layer using `./` and forward slashes. FBX relative image paths take precedence over the original export path. The importer excludes absolute paths, URIs, package delimiters, and parent-directory components supplied by the FBX. A missing image retains its authored path and can resolve when placed beside the asset. Image opening is delegated to the active ArResolver and the consumer's image reader.

External DDS textures keep their FBX paths. The viewing runtime needs an image reader for the DDS compression formats used by the asset. In the tested OpenStrata CY2026 macOS runtime, Storm resolved the Bistro DDS paths and used shader fallback values when decoding failed.

## Embedded images

An embedded PNG or JPEG is authored as `./source.fbx[images/<texture index>.<png or jpg>]` with the extension selected from the image signature. The `UsdFbxPackageResolver` serves the encoded bytes through ArAsset. Import produces no extracted image files. The FBX and its plugin remain dependencies when a USD layer points to this image.

The resolver retains the most recently opened media scene within an Ar resolution cache scope. An open ArAsset keeps its bytes valid beyond the scope. A request outside that scope reads the current source, and an entry whose index or format changed fails to resolve. Media reads are limited to 128 MiB of input and 256 MiB each for ufbx temporary and result allocations. Material authoring is limited to 20,000 material prims and 100,000 subsets per asset.

OpenUSD 26.08 dispatches a nested package request to the outer resolver. For an FBX layer inside USDZ, external images adjacent to the layer resolve within the archive. Embedded images in that FBX use material fallbacks and emit warnings.

## Verification

`look.fbx` is a project-authored ASCII FBX 7.4 fixture. It encodes Lambert, Phong, and a ShaderFX-style PBR material, a shared mesh with reordered slots, a UV set reused at a different index, an embedded PNG and JPEG, and the project-authored `textures/swatch.png`. `openpbr.fbx` is a project-authored ASCII FBX 7.4 fixture with the OpenPBR property layout recognized by ufbx for 3ds Max materials. Tests check input values, composed graph connections, mode selection, USDC export, and decode the images with Hio when available. [Capability matrix](../compatibility/CAPABILITY_MATRIX.md)
