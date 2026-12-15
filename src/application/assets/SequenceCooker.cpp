#include "SequenceCooker.h"

#include "Horo/Assets/AssetCookInputSnapshot.h"
#include "Horo/Assets/AssetCookService.h"
#include "Horo/Cinematic/CinematicErrors.h"
#include "Horo/Cinematic/CompositeClipPlan.h"

#include <algorithm>
#include <map>
#include <set>

namespace Horo::Application::PrefabCookDetail {
    namespace {
        using namespace Cinematic;
        using Assets::AssetId;
        using Documents = std::map<AssetId, SequenceAsset>;

        struct PreparedSequence {
            Sha256Digest digest;
            Assets::CookOutputSink output;
        };

        using Prepared = std::map<AssetId, PreparedSequence>;

        bool MatchesMedia(SequenceReferenceKind kind, std::string_view type) {
            switch (kind) {
                case SequenceReferenceKind::AudioClip:
                    return type == "core.audio" || type == "core.audio_clip";
                case SequenceReferenceKind::AnimationClip:
                    return type == "core.animation.clip";
                case SequenceReferenceKind::BindingDescriptor:
                    return type == "core.binding_descriptor";
                default:
                    return false;
            }
        }

        struct SequenceClosure {
            const Documents &documents;
            const Assets::AssetCookInputSnapshot &inputs;
            std::vector<const SequenceAsset *> pending;
            std::set<AssetId> seen;
            std::vector<SequenceResolvedReference> media;
            std::size_t edges{};

            Result<void> Add(const SequenceAssetReference &ref) {
                if (++edges > SequenceSchemaHardLimits::References)
                    return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaLimitExceeded));
                const auto *input = inputs.Find(ref.asset);
                if (!input)
                    return Result<void>::Failure(MakeError(CinematicErrors::SequenceReferenceMissing, ref.asset.ToString()));
                const auto child = documents.find(ref.asset);
                const bool nested = ref.kind == SequenceReferenceKind::SubSequence;
                if (nested ? child == documents.end() : !MatchesMedia(ref.kind, input->record.type.Value()))
                    return Result<void>::Failure(MakeError(CinematicErrors::SequenceReferenceTypeMismatch, ref.asset.ToString()));
                if (!seen.insert(ref.asset).second)
                    return Result<void>::Success();
                if (nested)
                    pending.push_back(&child->second);
                else
                    media.push_back({ref.asset, ref.kind, SequenceReferenceAvailability::Available});
                return Result<void>::Success();
            }
        };

        /** @brief Traverse only the reachable closure. Admission limits apply per graph, independently of project size. */
        Result<void> ValidateGraph(const SequenceAsset &root, const Documents &documents, const Assets::AssetCookInputSnapshot &inputs,
                                   const CancellationToken &cancellation) {
            SequenceClosure closure{documents, inputs, {&root}, {root.Data().asset}, {}};
            for (std::size_t i = 0; i < closure.pending.size(); ++i) {
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(Assets::CookErrors::Cancelled));
                for (const auto &track : closure.pending[i]->Data().tracks) {
                    for (const auto &ref : track.references) {
                        if (auto added = closure.Add(ref); added.HasError())
                            return added;
                    }
                }
            }
            std::vector<SequenceAsset> children;
            children.reserve(closure.pending.size() - 1);
            for (std::size_t i = 1; i < closure.pending.size(); ++i)
                children.push_back(*closure.pending[i]);
            const auto plan = CompositeClipPlan::Create(root, SequenceCookTier::Standard, children, closure.media);
            if (plan.HasError())
                return Result<void>::Failure(plan.ErrorValue());
            return Result<void>::Success();
        }

        Result<Documents> ReadDocuments(const Assets::AssetCookInputSnapshot &inputs, const CancellationToken &cancellation) {
            Documents documents;
            for (const auto &input : inputs.Sources()) {
                if (cancellation.IsCancellationRequested())
                    return Result<Documents>::Failure(MakeError(Assets::CookErrors::Cancelled));
                if (input.record.type.Value() != "core.sequence")
                    continue;
                if (input.bytes.empty())
                    return Result<Documents>::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
                auto parsed = ParseSequenceAsset({reinterpret_cast<const char *>(input.bytes.data()), input.bytes.size()});
                if (parsed.HasError())
                    return Result<Documents>::Failure(parsed.ErrorValue());
                if (parsed.Value().Data().asset != input.record.id)
                    return Result<Documents>::Failure(MakeError(CinematicErrors::IdentityInvalid, input.record.id.ToString()));
                documents.emplace(input.record.id, std::move(parsed).Value());
            }
            return Result<Documents>::Success(std::move(documents));
        }

        class SequenceCooker final : public Assets::ICookerStrategy {
        public:
            explicit SequenceCooker(Prepared prepared) : prepared_(std::move(prepared)) {}

            [[nodiscard]] Assets::CookerCacheIdentity CacheIdentity() const noexcept override {
                return {.version = "1.0.0", .settingsSchemaVersion = 1};
            }

            [[nodiscard]] Result<std::optional<std::vector<AssetId>>> InputDependencies(
                const Assets::CookSourceView &source, const CancellationToken &cancellation) const override {
                using Return = Result<std::optional<std::vector<AssetId>>>;
                if (cancellation.IsCancellationRequested())
                    return Return::Failure(MakeError(Assets::CookErrors::Cancelled));
                const auto *output = Find(source);
                if (!output)
                    return Return::Failure(MakeError(CinematicErrors::IdentityInvalid));
                return Return::Success(output->dependencies);
            }

            [[nodiscard]] Result<Assets::CookOutputSink> Cook(const Assets::CookSourceView &source,
                                                              const CancellationToken &cancellation) const override {
                using Return = Result<Assets::CookOutputSink>;
                if (cancellation.IsCancellationRequested())
                    return Return::Failure(MakeError(Assets::CookErrors::Cancelled));
                const auto *output = Find(source);
                if (!output)
                    return Return::Failure(MakeError(CinematicErrors::IdentityInvalid));
                return Return::Success(*output);
            }

            [[nodiscard]] Result<void> ValidateCookedPayload(const Assets::CookSourceView &source,
                                                             std::span<const std::uint8_t> payload) const override {
                const auto *output = Find(source);
                if (!output || !std::ranges::equal(output->payload, payload))
                    return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
                return Result<void>::Success();
            }

        private:
            const Assets::CookOutputSink *Find(const Assets::CookSourceView &source) const {
                const auto it = prepared_.find(source.id);
                if (it == prepared_.end() || it->second.digest != source.sourceDigest)
                    return nullptr;
                return &it->second.output;
            }

            Prepared prepared_;
        };
    }  // namespace

    /** @copydoc MakeSequenceCooker */
    Result<Assets::CookerContribution> MakeSequenceCooker(const Assets::AssetCookInputSnapshot &inputs, const AssetCookTargetId &target,
                                                          const CancellationToken &cancellation) {
        using Return = Result<Assets::CookerContribution>;
        const auto documents = ReadDocuments(inputs, cancellation);
        if (documents.HasError())
            return Return::Failure(documents.ErrorValue());
        Prepared prepared;
        for (const auto &[id, asset] : documents.Value()) {
            const auto graph = ValidateGraph(asset, documents.Value(), inputs, cancellation);
            if (graph.HasError())
                return Return::Failure(graph.ErrorValue());
            const auto encoded = SerializeSequenceAsset(asset);
            if (encoded.HasError())
                return Return::Failure(encoded.ErrorValue());
            std::set<AssetId> dependencies;
            for (const auto &track : asset.Data().tracks)
                for (const auto &ref : track.references)
                    dependencies.insert(ref.asset);
            prepared.emplace(id, PreparedSequence{inputs.Find(id)->sourceDigest,
                                                  {{encoded.Value().begin(), encoded.Value().end()},
                                                   {dependencies.begin(), dependencies.end()},
                                                   {}}});
        }
        return Return::Success({"horo.builtin.sequence",
                                Assets::AssetTypeId::Parse("core.sequence").Value(),
                                {target},
                                std::make_shared<const SequenceCooker>(std::move(prepared))});
    }
}  // namespace Horo::Application::PrefabCookDetail
