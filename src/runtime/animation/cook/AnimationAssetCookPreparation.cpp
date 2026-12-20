#include "AnimationAssetCookState.h"
#include "AnimationClipPayloadBinding.h"
#include "AnimationGraphSourceInternal.h"

#include <algorithm>
#include <format>
#include <memory>

namespace Horo::Animation {
    namespace {
        std::string_view Text(const Assets::AssetCookPinnedSource &source) noexcept {
            return {reinterpret_cast<const char *>(source.bytes.data()), source.bytes.size()};
        }

        AnimationCookedContext Context(const AnimationAssetCookLimits &limits, const CancellationToken &cancellation) {
            return {limits.codec, cancellation, true};
        }

        /** @brief Keeps dependency identity available when the registry capture lacks its source. */
        Error MissingDependency(Assets::AssetId id, std::string_view type) {
            const auto &reason = AnimationAssetErrors::Unavailable;
            auto error = MakeError(reason, std::format("{} Include {} {} in the cook inputs.", reason.summary, type, id.ToString()));
            error.diagnostics.push_back(
                {.code = DiagnosticCode{reason.code.Value()}, .message = error.message, .path = "/dependencies/" + id.ToString()});
            return error;
        }

        /** @brief Attaches one project-relative navigation note without replacing the originating code or graph findings. */
        Result<void> SourceFailure(const Assets::AssetRecord &record, const AssetCookTargetId &target, Error error) {
            const auto &path = record.sourcePath.String();
            for (auto &finding : error.diagnostics)
                if (finding.location.source.empty() || finding.location.source == "animation.graph")
                    finding.location.source = path;
            const auto missing = error.code.Value() == AnimationAssetErrors::Unavailable.code.Value();
            const auto action = missing ? "Check the declared dependencies." : "Check the pinned source and cook settings.";
            const auto &name = target.Value();
            const auto identity = name.size() <= 128 ? name : FormatSha256(ComputeSha256(std::as_bytes(std::span{name})));
            error.diagnostics.push_back(
                {.code = DiagnosticCode{error.code.Value()},
                 .severity = DiagnosticSeverity::Note,
                 .message = std::format("Cooking {} {} for {}. {}", record.type.Value(), record.id.ToString(), identity, action),
                 .location = {.source = path},
                 .path = missing ? "/dependencies" : ""});
            return Result<void>::Failure(std::move(error));
        }
    }  // namespace

    PreparedAnimationCook::State::State(const Assets::AssetCookInputSnapshot &source, AssetCookTargetId selected,
                                        AnimationAssetCookLimits policy)
        : capture(source), target(std::move(selected)), limits(std::move(policy)) {}

    const PreparedAnimationCook::State::Entry *PreparedAnimationCook::State::Find(Assets::AssetId id) const noexcept {
        const auto found = std::ranges::find(entries, id, &Entry::id);
        return found == entries.end() ? nullptr : std::to_address(found);
    }

    const PreparedAnimationCook::State::Skeleton *PreparedAnimationCook::State::FindSkeleton(SkeletonId id) const noexcept {
        const auto found = std::ranges::find_if(skeletons, [&](const auto &value) {
            return value.owner->Data().skeleton == id;
        });
        return found == skeletons.end() ? nullptr : std::to_address(found);
    }

    Result<void> PreparedAnimationCook::State::Add(AnimationCookedPayload payload, Assets::AssetTypeId type) {
        if (entries.size() >= limits.maximumAssets || payload.bytes.size() > limits.maximumPreparedBytes - preparedBytes)
            return Result<void>::Failure(MakeError(AnimationAssetErrors::Capacity));
        if (payload.dependencies.size() > limits.maximumReferences - preparedReferences)
            return Result<void>::Failure(MakeError(AnimationAssetErrors::Capacity));
        if (Find(payload.asset))
            return Result<void>::Failure(MakeError(AnimationAssetErrors::Malformed));
        preparedBytes += payload.bytes.size();
        preparedReferences += payload.dependencies.size();
        entries.emplace_back(payload.asset, std::move(type), std::move(payload));
        return Result<void>::Success();
    }

    Result<void> PreparedAnimationCook::State::PrepareSkeletons(const CancellationToken &cancellation) {
        for (const auto &source : capture.Sources()) {
            if (source.record.type.Value() != "core.animation.skeleton")
                continue;
            const auto context = Context(limits, cancellation);
            auto skeleton =
                DeserializeSkeletonAnimationSource(Text(source), SkeletonId::Create(source.record.id).Value(), context, limits.source);
            if (skeleton.HasError())
                return SourceFailure(source.record, target, std::move(skeleton).ErrorValue());
            auto payload = EncodeSkeletonAnimationPayload(skeleton.Value(), context);
            if (payload.HasError())
                return SourceFailure(source.record, target, std::move(payload).ErrorValue());
            if (auto added = Add(std::move(payload).Value(), source.record.type); added.HasError())
                return SourceFailure(source.record, target, std::move(added).ErrorValue());
            auto owner = std::make_shared<const SkeletonAsset>(std::move(skeleton).Value());
            const auto generation = SkeletonAssetGeneration::Create(nextGeneration++).Value();
            skeletons.emplace_back(std::move(owner), generation);
        }
        return Result<void>::Success();
    }

    Result<void> PreparedAnimationCook::State::PrepareClips(const CancellationToken &cancellation) {
        for (const auto &source : capture.Sources()) {
            if (source.record.type.Value() != "core.animation.clip")
                continue;
            const auto context = Context(limits, cancellation);
            auto portable =
                DeserializeClipAnimationSource(Text(source), AnimationClipId::Create(source.record.id).Value(), context, limits.source);
            if (portable.HasError())
                return SourceFailure(source.record, target, std::move(portable).ErrorValue());
            const auto *skeleton = FindSkeleton(portable.Value().skeleton);
            if (!skeleton)
                return SourceFailure(source.record, target,
                                     MissingDependency(portable.Value().skeleton.Asset(), "core.animation.skeleton"));
            const auto generation = nextGeneration++;
            auto clip = CookedInternal::BindClipPayload(std::move(portable).Value(), *skeleton->owner, skeleton->generation,
                                                        AnimationClipGeneration::Create(generation).Value(),
                                                        AnimationReferencePoseGeneration::Create(generation).Value());
            if (clip.HasError())
                return SourceFailure(source.record, target, std::move(clip).ErrorValue());
            const auto *skeletonPayload = Find(skeleton->owner->Data().skeleton.Asset());
            auto payload = EncodeClipAnimationPayload(clip.Value(), skeletonPayload->payload.bytes, context);
            if (payload.HasError())
                return SourceFailure(source.record, target, std::move(payload).ErrorValue());
            if (auto added = Add(std::move(payload).Value(), source.record.type); added.HasError())
                return SourceFailure(source.record, target, std::move(added).ErrorValue());
            clips.push_back(std::move(clip).Value());
        }
        return Result<void>::Success();
    }

    Result<std::vector<AnimationClipAsset>> PreparedAnimationCook::State::SelectClips(const std::set<AnimationClipId> &references) const {
        using Return = Result<std::vector<AnimationClipAsset>>;
        std::vector<AnimationClipAsset> selected;
        selected.reserve(references.size());
        for (const auto id : references) {
            const auto found = std::ranges::find_if(clips, [&](const auto &clip) {
                return clip.Data().descriptor.id == id;
            });
            if (found == clips.end())
                return Return::Failure(MissingDependency(id.Asset(), "core.animation.clip"));
            selected.push_back(*found);
        }
        return Return::Success(std::move(selected));
    }

    Result<void> PreparedAnimationCook::State::PrepareGraphs(const CancellationToken &cancellation) {
        for (const auto &source : capture.Sources()) {
            if (source.record.type.Value() != "core.animation.graph")
                continue;
            AnimationGraphCompileContext compile;
            compile.cancellation = cancellation;
            auto graph = DeserializeAnimationGraphSource(Text(source), AnimationGraphId::Create(source.record.id).Value(), compile);
            if (graph.HasError())
                return SourceFailure(source.record, target, std::move(graph).ErrorValue());
            const auto *skeleton = FindSkeleton(graph.Value().skeleton);
            if (!skeleton)
                return SourceFailure(source.record, target, MissingDependency(graph.Value().skeleton.Asset(), "core.animation.skeleton"));
            const auto references = GraphSourceDetail::ProjectDependencies(graph.Value());
            auto selected = SelectClips(references.clips);
            if (selected.HasError())
                return SourceFailure(source.record, target, std::move(selected).ErrorValue());
            compile.skeleton = skeleton->owner.get();
            compile.skeletonGeneration = skeleton->generation;
            compile.clips = selected.Value();
            auto program = AnimationGraphProgram::Compile(graph.Value(), compile);
            if (program.HasError())
                return SourceFailure(source.record, target, std::move(program).ErrorValue());
            std::vector<AnimationCookedDependencyInput> inputs;
            const auto *skeletonEntry = Find(graph.Value().skeleton.Asset());
            inputs.push_back({{skeletonEntry->id, skeletonEntry->type}, skeletonEntry->payload.bytes});
            for (const auto id : references.clips) {
                const auto *entry = Find(id.Asset());
                inputs.push_back({{entry->id, entry->type}, entry->payload.bytes});
            }
            std::ranges::sort(inputs, {}, [](const auto &value) {
                return value.metadata.id;
            });
            auto payload = EncodeGraphAnimationPayload(program.Value(), inputs, Context(limits, cancellation));
            if (payload.HasError())
                return SourceFailure(source.record, target, std::move(payload).ErrorValue());
            auto added = Add(std::move(payload).Value(), source.record.type);
            if (added.HasError())
                return SourceFailure(source.record, target, std::move(added).ErrorValue());
        }
        return Result<void>::Success();
    }

    Result<void> PreparedAnimationCook::State::Build(const CancellationToken &cancellation) {
        entries.reserve(limits.maximumAssets);
        if (auto made = PrepareSkeletons(cancellation); made.HasError())
            return made;
        if (auto made = PrepareClips(cancellation); made.HasError())
            return made;
        if (auto made = PrepareGraphs(cancellation); made.HasError())
            return made;
        std::ranges::sort(entries, {}, &Entry::id);
        return Result<void>::Success();
    }
}  // namespace Horo::Animation
