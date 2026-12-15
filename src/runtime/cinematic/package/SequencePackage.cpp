#include "Horo/Cinematic/SequencePackage.h"

#include "Horo/Assets/AssetCook.h"
#include "Horo/Cinematic/CinematicErrors.h"
#include "Horo/Cinematic/CompositeClipPlan.h"

namespace Horo::Cinematic {
    namespace {
        constexpr std::string_view TypeName = "core.sequence";
        constexpr Assets::AssetCookLimits Limits{.maximumSourceBytes = SequenceSchemaHardLimits::SourceBytes,
                                                 .maximumArtifactBytes = SequenceSchemaHardLimits::SourceBytes + 4096};
    }  // namespace

    /** @copydoc CookSequenceMember */
    Result<Assets::AssetArchiveInput> CookSequenceMember(std::string_view source, const SequencePackageRequest &request) {
        using Return = Result<Assets::AssetArchiveInput>;
        auto parsed = ParseSequenceAsset(source);
        if (parsed.HasError())
            return Return::Failure(parsed.ErrorValue());
        if (parsed.Value().Data().asset != request.asset)
            return Return::Failure(MakeError(CinematicErrors::SequenceReferenceTypeMismatch));
        auto plan = CompositeClipPlan::Create(parsed.Value(), request.tier, request.children, request.media);
        if (plan.HasError())
            return Return::Failure(plan.ErrorValue());
        auto serialized = SerializeSequenceAsset(parsed.Value());
        if (serialized.HasError())
            return Return::Failure(serialized.ErrorValue());
        const auto &bytes = serialized.Value();
        Assets::AssetCookArtifact artifact{.id = request.asset,
                                           .type = Assets::AssetTypeId::Parse(TypeName).Value(),
                                           .target = request.target,
                                           .cacheKeyDigest = request.cacheKey,
                                           .sourceDigest = ComputeSha256(std::as_bytes(std::span(source))),
                                           .payloadDigest = ComputeSha256(std::as_bytes(std::span(bytes))),
                                           .payload = {bytes.begin(), bytes.end()}};
        auto envelope = Assets::EncodeCookedArtifact(artifact, Limits);
        if (envelope.HasError())
            return Return::Failure(envelope.ErrorValue());
        return Return::Success({request.asset, std::move(envelope).Value()});
    }

    /** @copydoc LoadSequenceMember */
    Result<SequenceAsset> LoadSequenceMember(const Assets::AssetArchiveProvider &archive, Assets::AssetId id,
                                             const CancellationToken &cancellation) {
        using Return = Result<SequenceAsset>;
        const auto length = archive.StoredByteLength(id);
        if (!length)
            return Return::Failure(MakeError(CinematicErrors::SequenceReferenceMissing));
        if (*length > Limits.maximumArtifactBytes)
            return Return::Failure(MakeError(CinematicErrors::SequenceSchemaLimitExceeded));
        auto bytes = archive.Load(id, cancellation);
        if (bytes.HasError())
            return Return::Failure(bytes.ErrorValue());
        auto decoded = Assets::DecodeCookedArtifact(bytes.Value(), Limits);
        if (decoded.HasError())
            return Return::Failure(decoded.ErrorValue());
        const auto &artifact = decoded.Value();
        if (artifact.id != id || artifact.target != archive.Target() || artifact.type != Assets::AssetTypeId::Parse(TypeName).Value())
            return Return::Failure(MakeError(CinematicErrors::SequenceReferenceTypeMismatch));
        const auto &payload = artifact.payload;
        if (payload.empty())
            return Return::Failure(MakeError(CinematicErrors::SequenceReferenceTypeMismatch));
        auto parsed = ParseSequenceAsset(std::string_view(reinterpret_cast<const char *>(payload.data()), payload.size()));
        if (parsed.HasValue() && parsed.Value().Data().asset != id)
            return Return::Failure(MakeError(CinematicErrors::SequenceReferenceTypeMismatch));
        return parsed;
    }
}  // namespace Horo::Cinematic
