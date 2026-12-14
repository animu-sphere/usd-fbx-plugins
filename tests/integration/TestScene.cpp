// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdLux/distantLight.h>
#include <pxr/usd/usdLux/lightAPI.h>
#include <pxr/usd/usdLux/rectLight.h>
#include <pxr/usd/usdLux/shadowAPI.h>
#include <pxr/usd/usdLux/shapingAPI.h>
#include <pxr/usd/usdLux/sphereLight.h>

#include <array>
#include <cmath>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

namespace {

void CheckSceneElements(const UsdStageRefPtr& stage, const SdfPath& root, const GfVec3d& offset = GfVec3d(0))
{
    Check(stage, "open the scene fixture");
    const auto perspectivePath = root.AppendPath(SdfPath("Scene/Perspective/Camera"));
    const auto perspective = UsdGeomCamera::Get(stage, perspectivePath);
    Check(static_cast<bool>(perspective), "perspective camera schema");
    const auto camera = perspective.GetCamera(UsdTimeCode::Default());
    const auto frustum = camera.GetFrustum();
    Check(camera.GetProjection() == GfCamera::Perspective && std::abs(camera.GetFocalLength() - 0.5) < 1e-6
            && std::abs(camera.GetHorizontalAperture() - 0.381) < 1e-6
            && std::abs(camera.GetVerticalAperture() - 0.1905) < 1e-6
            && camera.GetClippingRange() == GfRange1f(0.25f, 40.0f)
            && std::abs(frustum.GetWindow().GetMax()[0] - 0.381) < 1e-6,
        "perspective camera focal length, field of view and meter clipping range");
    Check(GfIsClose(frustum.GetPosition(), GfVec3d(1.5, 3, -2) + offset, 1e-8)
            && GfIsClose(frustum.ComputeViewDirection(), GfVec3d(1, 0, 0), 1e-8)
            && GfIsClose(frustum.ComputeUpVector(), GfVec3d(0, 0, -1), 1e-8),
        "perspective camera position and optical axes");
    Check(GfIsClose(
              WorldPosition(stage, perspectivePath, GfVec3d(0), 11.25), GfVec3d(1.8, 3, -2) + offset, 1e-8)
            && GfIsClose(WorldPosition(stage, root.AppendPath(SdfPath("Scene/Perspective/Camera_1"))),
                GfVec3d(1, 4, -2) + offset, 1e-8),
        "animated camera geometry and independent FBX child");

    const auto ortho = UsdGeomCamera::Get(stage, root.AppendPath(SdfPath("Scene/Scene/Ortho/Camera")));
    Check(static_cast<bool>(ortho), "orthographic camera schema");
    const auto orthoCamera = ortho.GetCamera(UsdTimeCode::Default());
    Check(orthoCamera.GetProjection() == GfCamera::Orthographic
            && GfIsClose(orthoCamera.GetFrustum().GetWindow().GetSize(), GfVec2d(2.4, 1.2), 1e-8)
            && orthoCamera.GetClippingRange() == GfRange1f(0.1f, 50.0f),
        "orthographic meter view size and clipping range");

    const auto sunPath = root.AppendPath(SdfPath("Scene/Sun/Light"));
    const auto sun = UsdLuxDistantLight::Get(stage, sunPath);
    const UsdLuxLightAPI sunInputs(sun.GetPrim());
    GfVec3f color;
    float intensity = 0, angle = 0, softness = 0;
    bool enabled = false;
    Check(sun && sunInputs.GetColorAttr().Get(&color) && color == GfVec3f(0.25f, 0.5f, 1.0f)
            && sunInputs.GetIntensityAttr().Get(&intensity) && intensity == 2.5f
            && sun.GetAngleAttr().Get(&angle) && angle == 0.0f
            && UsdLuxShadowAPI(sun.GetPrim()).GetShadowEnableAttr().Get(&enabled) && enabled,
        "directional light parameters and shadow API");
    Check(GfIsClose(WorldPosition(stage, sunPath, GfVec3d(0, 0, -100)) - offset, GfVec3d(0, 0, 1), 1e-8),
        "directional light emission axis");

    const auto spotPath = root.AppendPath(SdfPath("Scene/Scene/Spot/Light"));
    const auto spot = UsdLuxSphereLight::Get(stage, spotPath);
    const UsdLuxShapingAPI shaping(spot.GetPrim());
    Check(spot && shaping && spot.GetTreatAsPointAttr().Get(&enabled) && enabled
            && shaping.GetShapingConeAngleAttr().Get(&angle) && angle == 30.0f
            && shaping.GetShapingConeSoftnessAttr().Get(&softness) && std::abs(softness - 0.6f) < 1e-6f,
        "spot light cone and point emitter");
    Check(GfIsClose(WorldPosition(stage, spotPath, GfVec3d(0, 0, -100)) - offset, GfVec3d(1, 0, 0), 1e-8),
        "rotated spot emission axis");
    const auto lightChild = spotPath.GetParentPath().AppendChild(TfToken("Light_1"));
    Check(static_cast<bool>(UsdGeomXform::Get(stage, lightChild)),
        "the light attachment and a colliding source child stay under their FBX model");
    const auto point = UsdLuxSphereLight::Get(stage, root.AppendPath(SdfPath("Scene/Point/Light")));
    Check(point && point.GetTreatAsPointAttr().Get(&enabled) && enabled
            && UsdLuxLightAPI(point.GetPrim()).GetIntensityAttr().Get(&intensity) && intensity == 0.0f,
        "disabled point light");
    const auto globe = UsdLuxSphereLight::Get(stage, root.AppendPath(SdfPath("Scene/Globe/Light")));
    Check(UsdLuxRectLight::Get(stage, root.AppendPath(SdfPath("Scene/Panel/Light"))) && globe
            && globe.GetTreatAsPointAttr().Get(&enabled) && !enabled
            && stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/Volume")))
            && !stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/Volume/Light"))),
        "rectangular and spherical area lights and skipped volume emitter");
}

void CheckSceneInstances(
    const UsdStageRefPtr& stage, const SdfPath& root, bool instanced, const GfVec3d& offset = GfVec3d(0))
{
    const auto first = stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/First/Geometry")));
    const auto second = stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/Second/Geometry")));
    const auto firstMesh = UsdGeomMesh(first.GetChild(TfToken("Mesh")));
    const auto secondMesh = UsdGeomMesh(second.GetChild(TfToken("Mesh")));
    Check(first && second && firstMesh && secondMesh && first.IsInstance() == instanced
            && second.IsInstance() == instanced && firstMesh.GetPrim().IsInstanceProxy() == instanced,
        "shared mesh instance and proxy");
    const auto sourceScope = UsdGeomScope::Get(stage, root.AppendChild(TfToken("__Prototypes")));
    if (instanced) {
        Check(first.GetPrototype() == second.GetPrototype() && first.GetPrototype(),
            "both meshes use a single native prototype");
        Check(sourceScope && sourceScope.GetPrim().IsAbstract(), "fixed mesh source scope stays abstract");
    } else {
        Check(!sourceScope, "expanded meshes do not need a prototype scope");
    }
    Check(static_cast<bool>(UsdGeomXform::Get(stage, root.AppendPath(SdfPath("Scene/__Prototypes")))),
        "prototype scope name collision preserves the source model");
    VtVec3fArray points;
    VtIntArray indices;
    Check(firstMesh.GetPointsAttr().Get(&points)
            && points == VtVec3fArray({{0, 0, 0}, {100, 0, 0}, {0, 100, 0}})
            && secondMesh.GetFaceVertexIndicesAttr().Get(&indices) && indices == VtIntArray({0, 1, 2}),
        "instanced mesh points and topology");
    Check(GfIsClose(WorldPosition(stage, firstMesh.GetPath(), GfVec3d(100, 0, 0)),
              GfVec3d(2, 0.5, 0) + offset, 1e-8)
            && GfIsClose(WorldPosition(stage, secondMesh.GetPath(), GfVec3d(100, 0, 0)),
                GfVec3d(1, 1, -2) + offset, 1e-8)
            && GfIsClose(WorldPosition(stage, root.AppendPath(SdfPath("Scene/First/Child"))),
                GfVec3d(1, 0, 0) + offset, 1e-8),
        "instance model and geometry transforms remain independent");
    CheckMaterialBinding(stage, firstMesh.GetPath(), root.AppendPath(SdfPath("Materials/Material_0")));
    CheckMaterialBinding(stage, secondMesh.GetPath(), root.AppendPath(SdfPath("Materials/Material_1")));
}

} // namespace

void CheckScene(const fs::path& fixture, const fs::path& scratch)
{
    const auto file = fixture.string();
    const SdfPath root("/Root");
    const auto stage = UsdStage::Open(file);
    CheckSceneElements(stage, root);
    CheckSceneInstances(stage, root, true);

    const auto host = UsdStage::CreateInMemory();
    host->SetTimeCodesPerSecond(30);
    const auto parent = UsdGeomXform::Define(host, SdfPath("/Parent"));
    const GfVec3d offset(3, 4, 5);
    Check(parent.AddTranslateOp().Set(offset), "scene composition host transform");
    const auto reference = host->OverridePrim(SdfPath("/Parent/Reference"));
    const auto payload = host->OverridePrim(SdfPath("/Parent/Payload"));
    Check(reference.GetReferences().AddReference(file) && payload.GetPayloads().AddPayload(file),
        "compose scene reference and payload");
    for (const auto& composedRoot : {reference.GetPath(), payload.GetPath()}) {
        CheckSceneElements(host, composedRoot, offset);
        CheckSceneInstances(host, composedRoot, true, offset);
    }
    const auto firstGeometry = reference.GetPath().AppendPath(SdfPath("Scene/First/Geometry"));
    const auto firstInstance = host->GetPrimAtPath(firstGeometry);
    const auto secondInstance =
        host->GetPrimAtPath(reference.GetPath().AppendPath(SdfPath("Scene/Second/Geometry")));
    Check(firstInstance.SetInstanceable(false) && !firstInstance.IsInstance() && secondInstance.IsInstance()
            && !firstInstance.GetChild(TfToken("Mesh")).IsInstanceProxy(),
        "USD override makes one shared mesh editable");

    const auto opticPaths = {SdfPath("Scene/Perspective/Camera"), SdfPath("Scene/Scene/Spot/Light")};
    for (const auto& relativePath : opticPaths) {
        const auto attachment = reference.GetPath().AppendPath(relativePath);
        const auto modelPath = attachment.GetParentPath();
        const auto position = WorldPosition(host, attachment);
        const UsdGeomXform model(host->GetPrimAtPath(modelPath));
        GfMatrix4d matrix;
        bool resetsXformStack = false;
        Check(model.GetLocalTransformation(&matrix, &resetsXformStack) && !resetsXformStack,
            "read composed optic model transform");
        matrix.SetTranslateOnly(matrix.ExtractTranslation() + GfVec3d(100, 0, 0));
        Check(model.MakeMatrixXform().Set(matrix)
                && GfIsClose(WorldPosition(host, attachment), position + GfVec3d(1, 0, 0), 1e-8),
            "camera and light attachments follow USD overrides on their models");
    }

    const auto disabled = UsdStage::Open(SdfLayer::CreateIdentifier(
        file, {{"cameras", "false"}, {"lights", "false"}, {"instancing", "false"}}));
    Check(disabled && !disabled->GetPrimAtPath(SdfPath("/Root/Scene/Perspective/Camera"))
            && !disabled->GetPrimAtPath(SdfPath("/Root/Scene/Scene/Spot/Light"))
            && UsdGeomXform::Get(disabled, SdfPath("/Root/Scene/Perspective/Camera_1"))
            && UsdGeomXform::Get(disabled, SdfPath("/Root/Scene/Scene/Spot/Light_1")),
        "disabling optics only removes the generated attachments, preserving source child paths");
    CheckSceneInstances(disabled, root, false);

    const auto exported = scratch / "scene.usdc";
    Check(stage->GetRootLayer()->Export(exported.string()), "export scene to USDC");
    const auto reopened = UsdStage::Open(exported.string());
    CheckSceneElements(reopened, root);
    CheckSceneInstances(reopened, root, true);
    const auto contents = ReadFile(fixture);
    auto leftHandedFov = contents;
    const std::string frontSign = R"("FrontAxisSign", "int", "Integer", "", -1)";
    const std::string apertureMode = R"("ApertureMode", "enum", "", "", 3)";
    leftHandedFov.replace(
        leftHandedFov.find(frontSign), frontSign.size(), R"("FrontAxisSign", "int", "Integer", "", 1)");
    leftHandedFov.replace(leftHandedFov.find(apertureMode), apertureMode.size(),
        R"("ApertureMode", "enum", "", "", 1
            P: "FieldOfView", "double", "Number", "A", 60)");
    const auto alternate = scratch / "scene-field-of-view.fbx";
    WriteFile(alternate, leftHandedFov);
    const auto alternateStage = UsdStage::Open(alternate.string());
    Check(alternateStage, "open a left-handed scene with a field-of-view camera");
    const auto alternateCamera =
        UsdGeomCamera::Get(alternateStage, SdfPath("/Root/Scene/Perspective/Camera"));
    Check(static_cast<bool>(alternateCamera), "read the field-of-view camera");
    const auto frustum = alternateCamera.GetCamera(UsdTimeCode::Default()).GetFrustum();
    Check(std::abs(frustum.GetWindow().GetMax()[0] - std::sqrt(1.0 / 3.0)) < 1e-6
            && std::abs(frustum.GetWindow().GetMax()[1] - std::sqrt(1.0 / 12.0)) < 1e-6
            && GfIsClose(frustum.GetPosition(), GfVec3d(1.5, 3, 2), 1e-8)
            && GfIsClose(frustum.ComputeViewDirection(), GfVec3d(1, 0, 0), 1e-8)
            && GfIsClose(frustum.ComputeUpVector(), GfVec3d(0, 0, 1), 1e-8),
        "horizontal field of view, aspect ratio, and left-handed camera basis");
    CheckInvalidScene(scratch, contents, R"("FarPlane", "double", "Number", "", 4000)",
        R"("FarPlane", "double", "Number", "", 10)", "invalid FBX camera");
    CheckInvalidScene(scratch, contents, R"("InnerAngle", "double", "Number", "A", 24)",
        R"("InnerAngle", "double", "Number", "A", 70)", "invalid FBX light");
}

} // namespace fbx::test
