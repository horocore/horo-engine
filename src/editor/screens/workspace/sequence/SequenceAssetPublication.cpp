#include "SequenceAssetPublication.h"

#include "Horo/Cinematic/CinematicErrors.h"
#include "Horo/Foundation/Paths.h"
#include "Horo/Foundation/Platform.h"
#include "editor/screens/workspace/docking/WorkspacePathText.h"

namespace Horo::Editor {
    /** @copydoc PrepareSequencePublication */
    Result<Application::PreparedAuthoredProjectAssetBatch> PrepareSequencePublication(const std::filesystem::path &root,
                                                                                      const std::filesystem::path &destination,
                                                                                      Assets::AssetId id,
                                                                                      Cinematic::SequenceAssetData data) {
        using Return = Result<Application::PreparedAuthoredProjectAssetBatch>;
        const auto path = ProjectPath::Parse(WorkspacePortablePathText(destination.lexically_relative(root)));
        if (path.HasError())
            return Return::Failure(path.ErrorValue());
        const auto type = Assets::AssetTypeId::Parse(SequenceSourceType);
        if (type.HasError())
            return Return::Failure(type.ErrorValue());
        // Derive the new sequence identity from the UUID in network byte order.
        std::uint64_t stable{};
        for (const auto byte : std::span(id.Bytes()).last<8>())
            stable = (stable << 8U) | byte;
        data.asset = id;
        data.sequence = {stable, 1};
        const auto asset = Cinematic::SequenceAsset::Create(std::move(data));
        if (asset.HasError())
            return Return::Failure(asset.ErrorValue());
        const auto encoded = Cinematic::SerializeSequenceAsset(asset.Value());
        if (encoded.HasError())
            return Return::Failure(encoded.ErrorValue());
        const auto bytes = std::as_bytes(std::span(encoded.Value()));
        return Return::Success({id.ToString(), root, {{id, type.Value(), path.Value(), {bytes.begin(), bytes.end()}}}});
    }

    /** @copydoc ReadSequenceCopySource */
    Result<Cinematic::SequenceAsset> ReadSequenceCopySource(const DurableFileSystem &files, const std::filesystem::path &source,
                                                            Assets::AssetId expected) {
        using Return = Result<Cinematic::SequenceAsset>;
        const auto read = files.ReadFileBounded(source, Cinematic::SequenceSchemaHardLimits::SourceBytes);
        if (read.HasError())
            return Return::Failure(read.ErrorValue());
        const auto &bytes = read.Value();
        if (bytes.empty())
            return Return::Failure(MakeError(Cinematic::CinematicErrors::SequenceSchemaMalformed));
        auto asset = Cinematic::ParseSequenceAsset({reinterpret_cast<const char *>(bytes.data()), bytes.size()});
        if (asset.HasValue() && asset.Value().Data().asset != expected)
            return Return::Failure(MakeError(Cinematic::CinematicErrors::SequenceReferenceTypeMismatch));
        return asset;
    }
}  // namespace Horo::Editor
