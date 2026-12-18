#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SequenceTimelineModel.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/Platform.h"
#include "SequenceDocumentTestSupport.h"

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

namespace {
    using namespace Horo::Editor;

    struct Project {
        std::filesystem::path root = std::filesystem::temp_directory_path() /
                                     ("horo-sequence-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

        Project() {
            std::filesystem::create_directories(root);
        }

        ~Project() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }

        void Write(const std::string &bytes) const {
            std::ofstream output(root / "Başlangıç sequence.hsequence", std::ios::binary);
            output << bytes;
            REQUIRE(static_cast<bool>(output));
        }
    };

    std::string EmptyPropertySource() {
        using namespace Horo::Cinematic;
        auto data = SequenceDocumentTests::Asset().Data();
        data.tracks[1].keyframeCount = 0;
        const auto asset = SequenceAsset::Create(data);
        REQUIRE(asset.HasValue());
        auto bytes = SerializeSequenceAsset(asset.Value());
        REQUIRE(bytes.HasValue());
        return bytes.Value();
    }

    /** @brief Record one gesture, traverse it in both directions and move a key. */
    SequenceHistory::Snapshot RecordAndMove(SequenceHistory &history, const SequenceHistory::Snapshot &initial) {
        SequenceTimelineState first{.selectedTrack = 11, .value = 1, .edit = SequenceEdit::SetKey};
        auto last = first;
        last.playhead = 20;
        last.value = 5;
        const std::array recording{first, last};
        const auto recorded = history.Apply(initial, recording);
        REQUIRE(recorded.HasValue());
        CHECK(history.Dirty());
        CHECK(history.Step(recorded.Value(), false) == initial);
        CHECK_FALSE(history.Dirty());
        CHECK(history.Step(initial, true) == recorded.Value());
        auto move = last;
        move.edit = SequenceEdit::MoveKey;
        move.selectedFrame = 0;
        CHECK(history.Apply(recorded.Value(), std::span(&move, 1)).HasError());
        move.playhead = 10;
        auto moved = history.Apply(recorded.Value(), std::span(&move, 1));
        REQUIRE(moved.HasValue());
        return moved.Value();
    }
}  // namespace

TEST_CASE("Sequence opener owns a persistent typed document with exact revision", "[unit][editor][sequence]") {
    Project project;
    const std::string bytes = SequenceDocumentTests::Source();
    project.Write(bytes);
    DocumentIdentityRegistry registry;
    SourceFileOpenService opener(project.root, registry);
    WorkspacePanelHost host;
    host.AttachDocumentIdentityRegistry(registry);
    CHECK(opener.Classify("INTRO.HSEQUENCE").kind == SourceFileKind::Sequence);
    CHECK(Horo::Editor::ParseDocumentKind("sequence").Value() == DocumentKind::Sequence);
    const auto opened = opener.Open({.path = "Başlangıç sequence.hsequence", .origin = SourceOpenOrigin::AssetActivation});
    REQUIRE(opened.HasValue());
    REQUIRE(opened.Value().document);
    const auto identity = opened.Value().document->identity;
    CHECK(identity.key.kind == DocumentKind::Sequence);
    CHECK_FALSE(opened.Value().sourceSnapshot);
    auto source = SequenceDocument::Open(identity, opened.Value().location.absolutePath);
    REQUIRE(source.HasValue());
    CHECK(source.Value().asset.Data().tracks.size() == 4);
    CHECK(host.OpenDocument(identity.key).Value().identity == identity);
    CHECK(host.DocumentTabs().size() == 1);
    const auto again = opener.Open({.path = "./Başlangıç sequence.hsequence"});
    REQUIRE(again.HasValue());
    CHECK(again.Value().document->disposition == DocumentOpenDisposition::FocusExisting);
    CHECK(host.OpenDocument(identity.key).Value().disposition == DocumentOpenDisposition::FocusExisting);
    CHECK(host.DocumentTabs().size() == 1);
    project.Write(bytes + "\n");
    const auto changed = SequenceDocument::Open(identity, opened.Value().location.absolutePath);
    REQUIRE(changed.HasValue());
    CHECK(changed.Value().revision != source.Value().revision);
    REQUIRE(host.CloseDocument(identity.instance).HasValue());
    CHECK(host.DocumentTabs().empty());
    CHECK_FALSE(registry.Find(identity.instance));
}

TEST_CASE("Sequence source errors preserve schema and path admission boundaries", "[unit][editor][sequence]") {
    Project project;
    project.Write("{}");
    SourceFileOpenService opener(project.root);
    CHECK(opener.Open({.path = "../outside.hsequence"}).HasError());
    CHECK(opener.Open({.path = "missing.hsequence"}).HasError());
    const auto opened = opener.Open({.path = "Başlangıç sequence.hsequence"});
    REQUIRE(opened.HasValue());
    CHECK(SequenceDocument::Open(opened.Value().document->identity, opened.Value().location.absolutePath).HasError());
    project.Write(std::string(Horo::Cinematic::SequenceSchemaHardLimits::SourceBytes + 1, ' '));
    CHECK(SequenceDocument::Open(opened.Value().document->identity, opened.Value().location.absolutePath).HasError());
}

TEST_CASE("Timeline navigation is bounded for empty enormous and invalid ranges", "[unit][editor][sequence]") {
    SequenceTimelineState state{.firstFrame = 999, .playhead = 999, .zoom = 2.0};
    state.Clamp(240);
    CHECK(state.firstFrame == 120);
    CHECK(state.playhead == 239);
    CHECK(state.FrameAt(240, 0) == 120);
    CHECK(state.FrameAt(240, 1) == 239);
    CHECK(state.FrameAt(240, 0.5) == 179);
    state.zoom = std::numeric_limits<double>::quiet_NaN();
    state.Clamp(240);
    CHECK(state.zoom == 1.0);
    CHECK(state.firstFrame == 0);
    state.Clamp(0);
    CHECK(state.playhead == 0);
    CHECK(state.FrameAt(0, 1) == 0);
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    CHECK(state.VisibleFrames(maximum) == maximum);
    CHECK(state.FrameAt(maximum, 1) == maximum - 1);
    CHECK(state.FrameAt(maximum, 0.5) < maximum);
    state.zoom = 1024;
    state.firstFrame = maximum;
    state.Clamp(maximum);
    CHECK(state.FrameAt(maximum, 1) == maximum - 1);
    const auto source = SequenceDocumentTests::Asset();
    const auto before = source.Data();
    state.playhead = state.FrameAt(source.Data().durationFrames, 0.8);
    CHECK(source.Data() == before);
    using enum Horo::Cinematic::SequenceTrackType;
    for (const auto type : {Transform, Property, CameraCut, Event})
        CHECK(IsTimelineTrackAvailable(type));
    for (const auto type : {Audio, SubSequence, Count})
        CHECK_FALSE(IsTimelineTrackAvailable(type));
}

TEST_CASE("Sequence recording, timeline edits and file replacement retain one exact undo boundary", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    Project project;
    const auto bytes = EmptyPropertySource();
    project.Write(bytes);
    DocumentIdentityRegistry registry;
    SourceFileOpenService opener(project.root, registry);
    const auto opened = opener.Open({.path = "Başlangıç sequence.hsequence"});
    REQUIRE(opened.HasValue());
    REQUIRE(opened.Value().document);
    const auto identity = opened.Value().document->identity;
    const auto path = opened.Value().location.absolutePath;
    auto document = SequenceDocument::Open(identity, path);
    REQUIRE(document.HasValue());
    SequenceHistory history;
    const auto initial = std::make_shared<const SequenceDocument>(std::move(document).Value());
    const auto moved = RecordAndMove(history, initial);
    Horo::NativeDurableFileSystem files;
    SECTION("A matching file in a different project cannot acquire the draft") {
        Project other;
        other.Write(bytes);
        CHECK(moved->Save(opener.ProjectRoot(), other.root / path.filename(), files).HasError());
        CHECK(history.Dirty());
    }
    SECTION("External modifications retain the dirty draft") {
        project.Write(SequenceDocumentTests::Source());
        CHECK(moved->Save(opener.ProjectRoot(), path, files).HasError());
        REQUIRE(history.Dirty());
        const auto disk = SequenceDocument::Open(identity, path);
        REQUIRE(disk.HasValue());
        CHECK(disk.Value().asset.Data() == SequenceDocumentTests::Asset().Data());
        const auto refreshed = history.Reload(moved, path);
        REQUIRE(refreshed.HasValue());
        CHECK_FALSE(history.Dirty());
        const auto restored = history.Step(refreshed.Value(), false);
        CHECK(history.Dirty());
        CHECK(restored->asset.Data() == moved->asset.Data());
        CHECK(restored->revision == disk.Value().revision);
    }
    SECTION("Reopened curve and preview agree after moving the first key") {
        REQUIRE(moved->Save(opener.ProjectRoot(), path, files).HasValue());
        const auto disk = SequenceDocument::Open(identity, path);
        REQUIRE(disk.HasValue());
        CHECK(disk.Value().asset.Data() == moved->asset.Data());
        const auto curve = ScalarCurveView::Create(disk.Value().asset.Data().tracks[1].keys);
        REQUIRE(curve.HasValue());
        CHECK(curve.Value().Sample(15).Value().value == 3);
        CHECK(curve.Value().Sample(10).Value().value == 1);
    }
}

TEST_CASE("Moving a key across its neighbours keeps the lane ordered and undoable", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    const auto asset = ParseSequenceAsset(EmptyPropertySource());
    REQUIRE(asset.HasValue());
    const auto initial = std::make_shared<const SequenceDocument>(SequenceDocument{{}, asset.Value(), {}});
    SequenceHistory history;
    std::array<SequenceTimelineState, 3> writes{};
    for (std::size_t i = 0; i < writes.size(); ++i)
        writes[i] = {.playhead = 10 * i, .selectedTrack = 11, .value = static_cast<float>(i), .edit = SequenceEdit::SetKey};
    const auto recorded = history.Apply(initial, writes);
    REQUIRE(recorded.HasValue());
    auto move = writes.front();
    move.edit = SequenceEdit::MoveKey;
    move.playhead = 30;
    move.selectedFrame = 0;
    const auto right = history.Apply(recorded.Value(), std::span(&move, 1));
    REQUIRE(right.HasValue());
    const auto &keys = right.Value()->asset.Data().tracks[1].keys;
    REQUIRE(keys.size() == 3);
    CHECK(keys[0].time == 10);
    CHECK(keys[1].time == 20);
    CHECK(keys[2].time == 30);
    CHECK(keys[2].value == 0);
    move.playhead = 0;
    move.selectedFrame = 30;
    const auto left = history.Apply(right.Value(), std::span(&move, 1));
    REQUIRE(left.HasValue());
    CHECK(left.Value()->asset.Data() == recorded.Value()->asset.Data());
    CHECK(history.Step(left.Value(), false) == right.Value());
    move.edit = SequenceEdit::DeleteKey;
    CHECK(history.Apply(right.Value(), std::span(&move, 1)).HasError());
    CHECK(history.Step(right.Value(), true) == left.Value());
}

TEST_CASE("A property recording session coalesces changes across frames but never across sessions", "[editor][sequence]") {
    SequenceHistory history;
    const auto initial = std::make_shared<const SequenceDocument>(SequenceDocument{{}, SequenceDocumentTests::Asset(), {}});
    SequenceTimelineState edit{.edit = SequenceEdit::AddProperty};
    const auto added = history.Apply(initial, std::span(&edit, 1));
    REQUIRE(added.HasValue());
    edit.selectedTrack = added.Value()->asset.Data().tracks.back().id.stableValue;
    edit.edit = SequenceEdit::RecordKey;
    edit.compact = true;
    CHECK(history.Apply(added.Value(), std::span(&edit, 1)).HasError());
    edit.compact = false;
    auto current = added.Value();
    for (const auto frame : {2, 4, 4, 6}) {
        edit.playhead = frame;
        edit.value += 1;
        const auto result = history.Apply(current, std::span(&edit, 1));
        REQUIRE(result.HasValue());
        current = result.Value();
    }
    const auto &keys = current->asset.Data().tracks.back().keys;
    REQUIRE(keys.size() == 3);
    CHECK(keys[1].time == 4);
    CHECK(keys[1].value == 3);
    history.EndRecording();
    edit.playhead = 10;
    const auto next = history.Apply(current, std::span(&edit, 1));
    REQUIRE(next.HasValue());
    CHECK(history.Step(next.Value(), false) == current);
    CHECK(history.Step(current, false) == added.Value());
    CHECK(history.Step(added.Value(), false) == initial);
}

TEST_CASE("Timeline transport retains subframes and stops at the last source frame", "[editor][sequence]") {
    SequenceTimelineState state{.zoom = 4, .playing = true};
    state.Advance(10, 0.75);
    CHECK(state.playhead == 0);
    state.Advance(10, 1.5);
    CHECK(state.playhead == 2);
    CHECK(state.firstFrame == 2);
    state.Advance(10, std::numeric_limits<double>::infinity());
    CHECK(state.playhead == 2);
    state.Advance(10, 10.0);
    CHECK(state.playhead == 9);
    CHECK_FALSE(state.playing);
    CHECK(state.subframe == 0);
}

TEST_CASE("Camera key edits preserve count-only tracks and undo explicit replacements", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    SequenceHistory history;
    auto data = SequenceDocumentTests::Asset().Data();
    const auto legacy = std::make_shared<const SequenceDocument>(SequenceDocument{{}, SequenceDocumentTests::Asset(), {}});
    SequenceTimelineState edit{.playhead = 20, .cameraObject = 7, .edit = SequenceEdit::SetCamera};
    CHECK(history.Apply(legacy, std::span(&edit, 1)).HasError());
    data.tracks[2].keyframeCount = 0;
    const auto source = std::make_shared<const SequenceDocument>(SequenceDocument{{}, SequenceAsset::Create(data).Value(), {}});
    const auto first = history.Apply(source, std::span(&edit, 1));
    REQUIRE(first.HasValue());
    edit.cameraObject = 9;
    const auto second = history.Apply(first.Value(), std::span(&edit, 1));
    REQUIRE(second.HasValue());
    CHECK(second.Value()->asset.Data().tracks[2].cuts == std::vector<SequenceCameraKey>{{20, 9}});
    edit.edit = SequenceEdit::DeleteCamera;
    const auto removed = history.Apply(second.Value(), std::span(&edit, 1));
    REQUIRE(removed.HasValue());
    CHECK(removed.Value()->asset.Data().tracks[2].cuts.empty());
    CHECK(history.Step(removed.Value(), false) == second.Value());
    CHECK(history.Step(second.Value(), false) == first.Value());
}

TEST_CASE("Camera edits and history follow authored cuts after legacy lanes", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    auto data = SequenceDocumentTests::Asset().Data();
    data.tracks.push_back({{14, 1}, SequenceTrackType::CameraCut, 0, {}, {}});
    data.tracks.push_back({{15, 1}, SequenceTrackType::CameraCut, 1, {}, {}});
    data.tracks.back().cuts.push_back({20, 7});
    const auto asset = SequenceAsset::Create(data);
    REQUIRE(asset.HasValue());
    const auto source = std::make_shared<const SequenceDocument>(SequenceDocument{{}, asset.Value(), {}});
    SequenceTimelineState edit{.playhead = 20};
    RestoreTimelineSelection(source->asset, edit);
    CHECK(edit.cameraObject == 7);
    SequenceHistory history;
    edit.edit = SequenceEdit::DeleteCamera;
    const auto removed = history.Apply(source, std::span(&edit, 1));
    REQUIRE(removed.HasValue());
    CHECK(removed.Value()->asset.Data().tracks.back().cuts.empty());
    const auto restored = history.Step(removed.Value(), false);
    REQUIRE(restored == source);
    RestoreTimelineSelection(restored->asset, edit);
    CHECK(edit.cameraObject == 7);
    CHECK(history.Step(restored, true) == removed.Value());
    edit.edit = SequenceEdit::SetCamera;
    edit.cameraObject = 9;
    const auto added = history.Apply(removed.Value(), std::span(&edit, 1));
    REQUIRE(added.HasValue());
    const auto &tracks = added.Value()->asset.Data().tracks;
    CHECK(tracks[2].keyframeCount == 1);
    CHECK(tracks[2].cuts.empty());
    CHECK(tracks[4].cuts == std::vector<SequenceCameraKey>{{20, 9}});
}

TEST_CASE("Saving during continuous sequence recording preserves the saved undo boundary", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    SequenceHistory history;
    const auto source = std::make_shared<const SequenceDocument>(SequenceDocument{{}, SequenceDocumentTests::Asset(), {}});
    SequenceTimelineState state{.playhead = 3, .recording = true};
    std::array samples{SequenceHistory::Sample{{7, SequenceChannel::TranslationX}, 2}};
    const auto first = history.Record(source, state, samples);
    REQUIRE(first.HasValue());
    auto saved = std::make_shared<const SequenceDocument>(*first.Value());
    history.MarkSaved(saved);
    state.playhead = 6;
    samples.front().value = 11;
    const auto next = history.Record(saved, state, samples);
    REQUIRE(next.HasValue());
    REQUIRE(history.Dirty());
    const auto restored = history.Step(next.Value(), false);
    REQUIRE(restored == saved);
    CHECK_FALSE(history.Dirty());
    CHECK(history.Step(restored, true) == next.Value());
    CHECK(history.Dirty());
}

TEST_CASE("Bound scene channels remain distinct across reload and failed record batches", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    SequenceHistory history;
    const auto source = std::make_shared<const SequenceDocument>(SequenceDocument{{}, SequenceDocumentTests::Asset(), {}});
    SequenceTimelineState state{.playhead = 3, .recording = true};
    std::array samples{SequenceHistory::Sample{{7, SequenceChannel::TranslationX}, 2},
                       SequenceHistory::Sample{{9, SequenceChannel::TranslationX}, 3}};
    const auto first = history.Record(source, state, samples);
    REQUIRE(first.HasValue());
    state.playhead = 6;
    samples.back().value = std::numeric_limits<float>::infinity();
    CHECK(history.Record(first.Value(), state, samples).HasError());
    samples.back().value = 11;
    const auto second = history.Record(first.Value(), state, samples);
    REQUIRE(second.HasValue());
    const auto encoded = SerializeSequenceAsset(second.Value()->asset);
    REQUIRE(encoded.HasValue());
    const auto loaded = ParseSequenceAsset(encoded.Value());
    REQUIRE(loaded.HasValue());
    auto data = loaded.Value().Data();
    CHECK(data == second.Value()->asset.Data());
    REQUIRE(data.tracks.back().keys.size() == 2);
    CHECK(data.tracks.back().keys.back().value == 11);
    data.tracks.back().binding.object = 7;
    CHECK(SequenceAsset::Create(data).HasError());
    CHECK(history.Step(second.Value(), false) == source);
    state.compact = true;
    CHECK(history.Record(source, state, samples).HasError());
}

TEST_CASE("Curve points and lane markers snap within the same visible radius", "[unit][editor][sequence]") {
    using Horo::Cinematic::ScalarCurveKey;
    const std::array keys{ScalarCurveKey{99}, ScalarCurveKey{150}, ScalarCurveKey{153}, ScalarCurveKey{200}};
    const SequenceTimelineState state{.firstFrame = 100, .zoom = 2};
    CHECK(PickTimelineFrame(state, 400, keys, 49.5 / 199, 0.01) == 150);
    CHECK(PickTimelineFrame(state, 400, keys, 52.4 / 199, 0.02) == 153);
    CHECK(PickTimelineFrame(state, 400, keys, 51.25 / 199, 0.001) == 151);
    CHECK(PickTimelineFrame(state, 400, keys, 0, 0.02) == 100);
    CHECK(PickTimelineFrame(state, 400, keys, 1, 0.02) == 299);
    CHECK(PickTimelineFrame(state, 400, keys, std::numeric_limits<double>::quiet_NaN(), 0.01) == 100);
}

TEST_CASE("Curve edits preserve authored interpolation and signed time handles through recording and Compact", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    auto source = ParseSequenceAsset(EmptyPropertySource());
    REQUIRE(source.HasValue());
    const auto initial = std::make_shared<const SequenceDocument>(SequenceDocument{{}, std::move(source).Value(), {}});
    SequenceHistory history;
    const std::array edits{SequenceTimelineState{.selectedTrack = 11,
                                                 .value = 0,
                                                 .outgoing = 2,
                                                 .outgoingFrames = 2,
                                                 .interpolation = CurveInterpolation::HermiteSpline,
                                                 .edit = SequenceEdit::SetKey},
                           SequenceTimelineState{.playhead = 10,
                                                 .selectedTrack = 11,
                                                 .value = 10,
                                                 .incomingFrames = -2,
                                                 .interpolation = CurveInterpolation::Constant,
                                                 .edit = SequenceEdit::SetKey},
                           SequenceTimelineState{.playhead = 20, .selectedTrack = 11, .value = 20, .edit = SequenceEdit::SetKey}};
    const auto edited = history.Apply(initial, edits);
    REQUIRE(edited.HasValue());
    const auto bytes = SerializeSequenceAsset(edited.Value()->asset);
    REQUIRE(bytes.HasValue());
    const auto disk = ParseSequenceAsset(bytes.Value());
    REQUIRE(disk.HasValue());
    const auto &keys = disk.Value().Data().tracks[1].keys;
    REQUIRE(keys.size() == 3);
    const auto curve = ScalarCurveView::Create(keys);
    REQUIRE(curve.HasValue());
    CHECK(curve.Value().Sample(5).Value().value == 6.25F);
    CHECK(curve.Value().Sample(15).Value().value == 10);
    SequenceTimelineState update{.selectedTrack = 11, .value = 4, .edit = SequenceEdit::RecordKey};
    SECTION("Compact edits only the value of an advanced key") {
        update.compact = true;
        update.edit = SequenceEdit::SetKey;
    }
    SECTION("Recording does not reset an existing outgoing handle") {
        update.recording = true;
    }
    auto expected = keys.front();
    expected.value = update.value;
    const auto updated = history.Apply(edited.Value(), std::span(&update, 1));
    REQUIRE(updated.HasValue());
    CHECK(updated.Value()->asset.Data().tracks[1].keys.front() == expected);
    CHECK(history.Step(updated.Value(), false) == edited.Value());
}

TEST_CASE("Crossing cubic time handles reject the gesture without consuming the previous undo step", "[editor][sequence]") {
    using namespace Horo::Cinematic;
    auto source = ParseSequenceAsset(EmptyPropertySource());
    REQUIRE(source.HasValue());
    const auto initial = std::make_shared<const SequenceDocument>(SequenceDocument{{}, std::move(source).Value(), {}});
    SequenceHistory history;
    std::array edits{SequenceTimelineState{.selectedTrack = 11,
                                           .outgoing = 4,
                                           .outgoingFrames = 3,
                                           .interpolation = CurveInterpolation::CubicBezier,
                                           .edit = SequenceEdit::SetKey},
                     SequenceTimelineState{.playhead = 10,
                                           .selectedTrack = 11,
                                           .value = 8,
                                           .incoming = -4,
                                           .incomingFrames = -3,
                                           .edit = SequenceEdit::SetKey}};
    const auto edited = history.Apply(initial, edits);
    REQUIRE(edited.HasValue());
    const auto curve = ScalarCurveView::Create(edited.Value()->asset.Data().tracks[1].keys);
    REQUIRE(curve.HasValue());
    CHECK(curve.Value().Sample(5).Value().value == 4);
    edits[0].outgoingFrames = 8;
    CHECK(history.Apply(edited.Value(), edits).HasError());
    CHECK(history.Step(edited.Value(), false) == initial);
}
