#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/Platform.h"
#include "SequenceReplayFixture.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {
    using namespace SequenceReplay;
    using namespace Horo::Editor;

    /** @brief Create, record, scrub and save via the admitted source document path. */
    std::string Author() {
        SequenceAssetData take{CurrentSequenceSchemaVersion, Identity(), {1, 1}, "Take", 11, {24, 1}};
        take.tracks.push_back({{1, 1}, SequenceTrackType::CameraCut, 0});
        const auto initial = Require(SequenceAsset::Create(std::move(take)));
        const auto source = Require(SerializeSequenceAsset(initial));
        constexpr auto name = "take.hsequence";
        if (std::filesystem::exists(name))
            throw std::runtime_error("Expected a fresh fixture directory");
        std::ofstream(name, std::ios::binary) << source;
        DocumentIdentityRegistry registry;
        SourceFileOpenService opener(std::filesystem::current_path(), registry);
        const auto opened = Require(opener.Open({.path = name}));
        const auto &path = opened.location.absolutePath;
        auto document = std::make_shared<const SequenceDocument>(Require(SequenceDocument::Open(opened.document.value().identity, path)));
        SequenceHistory history;
        for (const auto frame : {0U, 10U}) {
            const std::array samples{SequenceHistory::Sample{{7, SequenceChannel::TranslationX}, static_cast<float>(frame)},
                                     SequenceHistory::Sample{{7, SequenceChannel::LightIntensity}, 3}};
            document = Require(history.Record(document, SequenceTimelineState{.playhead = frame, .recording = true}, samples));
        }
        const std::array cuts{SequenceTimelineState{.playhead = 0, .cameraObject = 1, .edit = SequenceEdit::SetCamera},
                              SequenceTimelineState{.playhead = 5, .cameraObject = 2, .edit = SequenceEdit::SetCamera},
                              SequenceTimelineState{.playhead = 10, .cameraObject = 1, .edit = SequenceEdit::SetCamera}};
        document = Require(history.Apply(document, cuts));
        Replay(document->asset, Runtime::CameraViewDomain::EditorPreview);
        NativeDurableFileSystem files;
        Require(document->Save(opener.ProjectRoot(), path, files));
        std::ifstream saved(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(saved), {}};
    }
}  // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 2 || std::filesystem::exists(argv[1]))
            return 1;
        const auto source = Author();
        const auto target = Target();
        const auto id = Identity();
        SequenceAssetData parent{CurrentSequenceSchemaVersion, ParentIdentity(), {2, 1}, "Intro", 21, {48, 1}};
        parent.tracks = {
            {{1, 1}, SequenceTrackType::SubSequence, 1, {{id, SequenceReferenceKind::SubSequence}}, {}, {{0, 21, 11, {1, 1}, true}}}};
        const auto root = Require(SerializeSequenceAsset(Require(SequenceAsset::Create(std::move(parent)))));
        const std::array children{Require(ParseSequenceAsset(source))};
        const std::array members{Require(CookSequenceMember(source, {id, target, ComputeSha256(std::as_bytes(std::span(source)))})),
                                 Require(CookSequenceMember(root, {ParentIdentity(), target, ComputeSha256(std::as_bytes(std::span(root))),
                                                                   SequenceCookTier::Standard, children}))};
        const std::array chunks{
            Assets::AssetChunkDefinition{.id = Require(Assets::AssetChunkId::Parse("core")), .assets = {id, ParentIdentity()}}};
        const auto bytes = Require(Assets::BuildAssetArchive(Require(Assets::AssetChunkPlan::Create(chunks)), target, members));
        std::ofstream archive(argv[1], std::ios::binary);
        archive.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        archive.close();
        return archive ? 0 : 1;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
