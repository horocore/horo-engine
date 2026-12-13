#include "Horo/Application/SaveProfileProgression.h"

#include "Horo/Foundation/Logging/LogContext.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using Document = Result<SaveProfileDocument>;
        using Commit = Result<SaveOperationCommitOutcome>;
        using Kind = ProfileFactKind;
        using Source = ProfileCaptureSource;
        constexpr std::size_t MaximumFacts = 4096;

        bool Matches(const SaveNamespaceAccessRequest &a, const SaveNamespaceAccessRequest &b) noexcept {
            return a.expected == b.expected && a.expectedRevision == b.expectedRevision;
        }

        bool ValidFacts(std::span<const SaveProfileFact> facts) noexcept {
            if (facts.size() > MaximumFacts)
                return false;
            const SaveProfileFact *previous = nullptr;
            for (const auto &fact : facts) {
                if (!fact.key.IsValid() || (previous && previous->key >= fact.key) || fact.kind > Kind::CachedStatistic)
                    return false;
                if ((fact.kind == Kind::Unlock || fact.kind == Kind::CachedAchievement) && fact.value > 1)
                    return false;
                previous = &fact;
            }
            return true;
        }

        bool ValidCapture(const SaveProfileCapture &capture, const SaveProfileRequest &request) noexcept {
            if (!Matches(capture.binding, request.binding) || (capture.changes.empty() && !capture.settings) ||
                !ValidFacts(capture.changes))
                return false;
            const bool platform = capture.source == Source::PlatformRefresh;
            if (platform ? (request.stage.has_value() || capture.settings.has_value()) : capture.source != Source::GameSession)
                return false;
            if (capture.settings && !capture.settings->IsValid())
                return false;
            return std::ranges::all_of(capture.changes, [platform](const auto &fact) {
                return platform == (fact.kind == Kind::CachedAchievement || fact.kind == Kind::CachedStatistic);
            });
        }

        bool ValidPolicy(const SaveProfileRequest &request) noexcept {
            if (request.policy == ProfileCommitPolicy::Independent)
                return !request.stage;
            if (request.policy != ProfileCommitPolicy::WithStagedSave || !request.stage)
                return false;
            const auto &stage = *request.stage;
            return Matches(stage.binding, request.binding) && stage.operation != 0 && stage.kind == SaveOperationKind::Save &&
                   stage.slot.IsValid() && stage.generation.IsValid();
        }

        /** @brief Both inputs are strictly sorted. Never change a key's authority or drop unchanged facts. */
        bool Merge(SaveProfileDocument &document, const SaveProfileCapture &capture) {
            std::vector<SaveProfileFact> merged;
            merged.reserve(std::min(MaximumFacts, document.facts.size() + capture.changes.size()));
            auto current = document.facts.begin();
            auto patch = capture.changes.begin();
            while (current != document.facts.end() || patch != capture.changes.end()) {
                if (merged.size() == MaximumFacts)
                    return false;
                if (patch == capture.changes.end() || (current != document.facts.end() && current->key < patch->key)) {
                    merged.push_back(*current++);
                    continue;
                }
                auto next = *patch++;
                if (current != document.facts.end() && current->key == next.key) {
                    if (current->kind != next.kind)
                        return false;
                    if (capture.source == Source::GameSession)
                        next.value = std::max(current->value, next.value);
                    ++current;
                }
                merged.push_back(next);
            }
            document.facts = std::move(merged);
            if (capture.settings)
                document.settings = capture.settings;
            ++document.revision;
            return true;
        }
    }  // namespace

    Document ReadSaveProfile(ISaveProfileOwner &owner, const SaveNamespaceAccessRequest binding) {
        const Log::ScopedDiagnosticSuppression suppress;
        if (!std::holds_alternative<UserProfileOwner>(binding.expected.owner))
            return Document::Failure(MakeError(SaveErrors::NamespaceInvalid));
        auto access = ValidateSaveNamespaceAccess(binding, owner.Binding());
        if (access.HasError())
            return Document::Failure(access.ErrorValue());
        try {
            auto result = owner.Read(binding);
            if (result.HasError())
                return result;
            const auto &doc = result.Value();
            if (doc.scope != binding.expected || ValidateSaveNamespaceAccess(binding, owner.Binding()).HasError())
                return Document::Failure(MakeError(SaveErrors::NamespaceStale));
            if ((doc.revision == 0 && (doc.settings || !doc.facts.empty())) || (doc.settings && !doc.settings->IsValid()) ||
                !ValidFacts(doc.facts))
                return Document::Failure(MakeError(SaveErrors::OperationInvalid));
            return result;
        } catch (const std::bad_alloc &) {
            return Document::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        } catch (...) {
            return Document::Failure(MakeError(SaveErrors::NamespaceUnavailable));
        }
    }

    Commit CommitSaveProfile(ISaveProfileOwner &owner, const SaveProfileRequest request) {
        const Log::ScopedDiagnosticSuppression suppress;
        if (!ValidPolicy(request) || request.expectedRevision == std::numeric_limits<std::uint64_t>::max())
            return Commit::Failure(MakeError(SaveErrors::OperationInvalid));
        if (request.stage && !owner.SupportsAtomicProfileAndSlot())
            return Commit::Failure(MakeError(SaveErrors::CompositionUnsupported));
        auto current = ReadSaveProfile(owner, request.binding);
        if (current.HasError())
            return Commit::Failure(current.ErrorValue());
        auto doc = std::move(current).Value();
        if (doc.revision != request.expectedRevision)
            return Commit::Failure(MakeError(SaveErrors::GenerationStale));
        try {
            const auto capture = owner.Capture();
            if (!ValidCapture(capture, request) || !Merge(doc, capture))
                return Commit::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
        } catch (const std::bad_alloc &) {
            return Commit::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
        auto access = ValidateSaveNamespaceAccess(request.binding, owner.Binding());
        if (access.HasError())
            return Commit::Failure(access.ErrorValue());
        // A provider exception after entering its visibility gate cannot establish that publication failed.
        try {
            return owner.Publish(request.binding, request.expectedRevision, doc, request.stage);
        } catch (...) {
            return Commit::Success(SaveOperationCommitOutcome::Unknown);
        }
    }
}  // namespace Horo::Application
