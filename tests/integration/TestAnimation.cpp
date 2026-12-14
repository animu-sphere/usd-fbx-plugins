// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/xform.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

namespace {

void CheckStackMetadata(const SdfLayerHandle& layer, unsigned int selected)
{
    auto data = layer->GetCustomLayerData();
    Check(data["fbxAnimationStacks"] == VtValue(VtStringArray({"Travel", "Turn Left"}))
            && data["fbxAnimationStackIndex"] == VtValue(selected),
        "animation stacks in source order and selected index");
}

void CheckAnimationSamples(
    const UsdStageRefPtr& stage, const SdfPath& path, const std::vector<double>& expected)
{
    const auto prim = stage->GetPrimAtPath(path);
    std::vector<double> samples;
    Check(prim && prim.GetAttribute(TfToken("xformOp:transform")).GetTimeSamples(&samples)
            && std::equal(samples.begin(), samples.end(), expected.begin(), expected.end(),
                [](double actual, double wanted) { return GfIsClose(actual, wanted, 1e-9); }),
        "transform sample times");
}

void CheckTravelAnimation(const UsdStageRefPtr& stage)
{
    Check(stage && stage->HasAuthoredTimeCodeRange() && stage->GetStartTimeCode() == 7.5
            && stage->GetEndTimeCode() == 11.25 && stage->GetFramesPerSecond() == 30
            && stage->GetTimeCodesPerSecond() == 30,
        "source frame rate and nonzero fractional playback range");
    const SdfPath mover("/Root/Scene/Mover");
    const auto geometry = mover.AppendChild(TfToken("Geometry"));
    const auto compensated = mover.AppendChild(TfToken("Compensated"));
    const auto regular = mover.AppendChild(TfToken("Regular"));
    const std::vector<double> expected{7.5, 8.5, 9.5, 10.5, 11.25};
    CheckAnimationSamples(stage, mover, expected);
    CheckAnimationSamples(stage, geometry, expected);
    CheckAnimationSamples(stage, compensated, expected);
    CheckAnimationSamples(stage, regular, {});
    CheckAnimationSamples(stage, SdfPath("/Root"), {});
    Check(GfIsClose(WorldPosition(stage, mover), {1, 0, 0}, 1e-9), "static default transform");
    Check(GfIsClose(WorldPosition(stage, mover, {0, 0, 0}, 8.5), {1.4, 0, 0}, 1e-9),
        "source centimeters and animated translation");
    // At the stop time the parent has scale 2.5 along X and translates by 250 cm.
    // The 80 cm geometry offset inherits scale, while the compensated child's own X basis does not.
    Check(GfIsClose(WorldPosition(stage, geometry, {0, 0, 0}, 11.25), {4.5, 0, 0}, 1e-9),
        "animated geometric translation");
    Check(GfIsClose(WorldPosition(stage, compensated, {100, 0, 0}, 11.25), {6, 1, 0}, 1e-9),
        "animated scale compensation and geometric transform isolation");
    Check(GfIsClose(WorldPosition(stage, regular, {100, 0, 0}, 11.25), {7.5, 1, 0}, 1e-9),
        "standard animated parent composition");
}

} // namespace

void CheckAnimation(const fs::path& fixture, const fs::path& scratch)
{
    const auto file = fixture.string();
    const auto stage = UsdStage::Open(file);
    CheckTravelAnimation(stage);
    const auto metadata = SdfLayer::OpenAsAnonymous(file, true);
    Check(metadata && metadata->GetRootPrims().empty() && metadata->GetDefaultPrim() == TfToken("Root")
            && metadata->GetStartTimeCode() == 7.5 && metadata->GetEndTimeCode() == 11.25
            && metadata->GetTimeCodesPerSecond() == 30 && metadata->GetFramesPerSecond() == 30,
        "metadata-only animation timing");

    CheckStackMetadata(metadata, 0);
    CheckStackMetadata(stage->GetRootLayer(), 0);
    const SdfPath mover("/Root/Scene/Mover");
    const auto travel = UsdStage::Open(
        SdfLayer::CreateIdentifier(file, {{"sampleRate", "20"}, {"animationStack", "Travel"}}));
    Check(travel && travel->GetTimeCodesPerSecond() == 30 && travel->GetStartTimeCode() == 7.5
            && travel->GetEndTimeCode() == 11.25 && travel->GetRootLayer() != stage->GetRootLayer(),
        "custom sampling preserves timing and has distinct layer identity");
    CheckAnimationSamples(travel, mover, {7.5, 9, 10.5, 11.25});
    Check(GfIsClose(WorldPosition(travel, mover, {0, 0, 0}, 9), {1.6, 0, 0}, 1e-9),
        "custom sample evaluates the corresponding source time");

    const auto turnId =
        SdfLayer::CreateIdentifier(file, {{"animationStack", "Turn Left"}, {"sampleRate", "16"}});
    const auto turn = UsdStage::Open(turnId);
    Check(turn && turn->GetStartTimeCode() == -3.75 && turn->GetEndTimeCode() == 0
            && turn->GetRootLayer() != travel->GetRootLayer(),
        "named take with negative start");
    CheckStackMetadata(turn->GetRootLayer(), 1);
    CheckAnimationSamples(turn, mover, {-3.75, -1.875, 0});
    const double diagonal = std::sqrt(0.5);
    Check(GfIsClose(WorldPosition(turn, mover, {100, 0, 0}, -1.875), {1 + diagonal, 0, -diagonal}, 1e-9),
        "rotation evaluated at subframe");

    const auto disabled = UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"animation", "false"}}));
    Check(disabled && !disabled->HasAuthoredTimeCodeRange()
            && !disabled->GetRootLayer()->HasTimeCodesPerSecond(),
        "static import of an animated asset");
    CheckAnimationSamples(disabled, mover, {});
    Check(GfIsClose(WorldPosition(disabled, mover, {100, 0, 0}, 11.25), {2, 0, 0}, 1e-9),
        "animation opt-out keeps the source pose");

    const auto host = UsdStage::CreateInMemory();
    host->SetTimeCodesPerSecond(24);
    const auto reference = host->OverridePrim(SdfPath("/Reference"));
    const auto payload = host->OverridePrim(SdfPath("/Payload"));
    Check(reference.GetReferences().AddReference(turnId, SdfPath(), SdfLayerOffset(10, 2)),
        "named animation reference with offset and scale");
    Check(payload.GetPayloads().AddPayload(file), "default animation payload");
    CheckAnimationSamples(host, SdfPath("/Reference/Scene/Mover"), {4, 7, 10});
    Check(GfIsClose(WorldPosition(host, SdfPath("/Reference/Scene/Mover"), {100, 0, 0}, 7),
              {1 + diagonal, 0, -diagonal}, 1e-9),
        "referenced samples follow USD time-code units and layer offset");
    Check(GfIsClose(WorldPosition(host, SdfPath("/Payload/Scene/Mover"), {0, 0, 0}, 9), {2.5, 0, 0}, 1e-9)
            && !host->HasAuthoredTimeCodeRange(),
        "payload samples retime into the host with its own playback range");

    const auto exported = scratch / "animation-export.usda";
    Check(stage->GetRootLayer()->Export(exported.string()), "animated USDA export");
    const auto reopened = UsdStage::Open(exported.string());
    CheckTravelAnimation(reopened);
    CheckStackMetadata(reopened->GetRootLayer(), 0);
    fs::remove(exported);

    const std::array<SdfLayer::FileFormatArguments, 11> invalidArgs{{{{"animation", "yes"}},
        {{"animationStack", "Missing"}}, {{"sampleRate", "0"}}, {{"sampleRate", "30fps"}},
        {{"sampleRate", "1000000"}}, {{"animationStackIndex", "-1"}}, {{"animationStackIndex", "2"}},
        {{"animationStackIndex", "1x"}}, {{"animationStackIndex", "4294967296"}},
        {{"animationStackIndex", ""}}, {{"animationStackIndex", "0"}, {"animationStack", "first"}}}};
    for (const auto& args : invalidArgs) {
        const TfErrorMark mark;
        Check(!SdfLayer::FindOrOpen(file, args) && !mark.IsClean(), "invalid animation option is diagnosed");
        mark.Clear();
    }

    const auto contents = ReadFile(fixture);
    CheckInvalidScene(scratch, contents, "AnimStack::Turn Left", "AnimStack::Travel",
        "ambiguous animation stack", {{"animationStack", "Travel"}});
    auto duplicate = contents;
    duplicate.replace(duplicate.find("Turn Left"), 9, "Travel");
    const auto duplicatePath = scratch / "duplicate-takes.fbx";
    WriteFile(duplicatePath, duplicate);
    const auto indexed = UsdStage::Open(SdfLayer::CreateIdentifier(
        duplicatePath.string(), {{"animationStackIndex", "1"}, {"sampleRate", "16"}}));
    Check(indexed && indexed->GetStartTimeCode() == -3.75, "select second of two identically named stacks");
    CheckAnimationSamples(indexed, mover, {-3.75, -1.875, 0});
    fs::remove(duplicatePath);
    CheckInvalidScene(scratch, contents, "17319809250", "0", "invalid animation stack time range");
    CheckInvalidScene(scratch, contents, "a: 1,2.5", "a: 1,0", "at time code 11.250000");

    const auto path = scratch / "animation-reload.fbx";
    WriteFile(path, contents);
    const auto reloaded =
        UsdStage::Open(SdfLayer::CreateIdentifier(path.string(), {{"animationStack", "Travel"}}));
    CheckTravelAnimation(reloaded);
    auto unbounded = contents;
    const auto stop = unbounded.find("17319809250");
    const auto start = unbounded.find("11546539500");
    const auto values = unbounded.find("a: 100,250");
    Check(start != std::string::npos && stop != std::string::npos && values != std::string::npos,
        "animation reload fixture markers");
    unbounded.replace(values, 10, "a: 100,280");
    unbounded.replace(stop, 11, "0");
    unbounded.replace(start, 11, "0");
    WriteFile(path, unbounded);
    Check(reloaded->GetRootLayer()->Reload(true), "animation reload with key-derived range");
    Check(reloaded->GetStartTimeCode() == 7.5 && reloaded->GetEndTimeCode() == 11.25
            && GfIsClose(WorldPosition(reloaded, mover, {0, 0, 0}, 11.25), {2.8, 0, 0}, 1e-9),
        "key-derived range and reevaluated transform after reload");
    WriteFile(path, "truncated input");
    const TfErrorMark mark;
    Check(!reloaded->GetRootLayer()->Reload(true) && !mark.IsClean(),
        "invalid animated reload reports failure");
    mark.Clear();
    Check(GfIsClose(WorldPosition(reloaded, mover, {0, 0, 0}, 11.25), {2.8, 0, 0}, 1e-9),
        "failed reload preserves previous animation");
    fs::remove(path);
}

} // namespace fbx::test
