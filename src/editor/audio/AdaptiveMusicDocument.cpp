#include "Horo/Editor/AdaptiveMusicDocument.h"

#include "Horo/Editor/SemanticDocumentHistory.h"

#include <algorithm>
#include <limits>
#include <type_traits>
#include <utility>

namespace Horo::Editor {
    namespace {
        using namespace Audio;
        using Status = AdaptiveMusicStatus;
        enum class Action : std::uint8_t {
            Apply,
            Undo,
            Redo
        };

        /** @brief Retain only the changed record in each direction, never a transport or a compiled plan. */
        struct Change final {
            AdaptiveMusicEdit before;
            AdaptiveMusicEdit after;
            std::size_t bytes{};
        };

        /** @brief Bound nested collections before copying an externally supplied command. */
        bool Bounded(const AdaptiveMusicEdit &edit) noexcept {
            if (const auto *segment = std::get_if<AdaptiveMusicSegment>(&edit))
                return segment->stems.size() <= MaximumScheduledAudioCommands;
            if (const auto *rule = std::get_if<AdaptiveMusicRule>(&edit))
                return rule->conditions.size() <= MaximumAdaptiveMusicParameters;
            return !edit.valueless_by_exception();
        }

        /** @brief Dynamic storage charged in addition to the fixed variant payload. */
        std::size_t PayloadBytes(const AdaptiveMusicEdit &edit) noexcept {
            if (const auto *segment = std::get_if<AdaptiveMusicSegment>(&edit))
                return segment->stems.capacity() * sizeof(AdaptiveMusicStem);
            if (const auto *rule = std::get_if<AdaptiveMusicRule>(&edit))
                return rule->conditions.capacity() * sizeof(AdaptiveMusicCondition);
            return 0;
        }

        /** @brief Locate the exact authored row in a detached candidate and capture its inverse. */
        template <typename Record> bool Replace(std::vector<Record> &records, const Record &next, AdaptiveMusicEdit &before) {
            const auto found = std::ranges::find(records, next.id, &Record::id);
            if (found == records.end())
                return false;
            before = *found;
            *found = next;
            return true;
        }

        /** @brief Dispatch on record type because stable numeric IDs may overlap across tables. */
        bool Replace(AdaptiveMusicDefinition &candidate, const AdaptiveMusicEdit &edit, AdaptiveMusicEdit &before) {
            return std::visit([&]<typename Record>(const Record &next) {
                if constexpr (std::is_same_v<Record, AdaptiveMusicState>)
                    return Replace(candidate.states, next, before);
                else if constexpr (std::is_same_v<Record, AdaptiveMusicSegment>)
                    return Replace(candidate.segments, next, before);
                else if constexpr (std::is_same_v<Record, AdaptiveMusicParameter>)
                    return Replace(candidate.parameters, next, before);
                else
                    return Replace(candidate.rules, next, before);
            }, edit);
        }
    }  // namespace

    /** @brief All mutation occurs on the document owner thread. */
    struct AdaptiveMusicDocument::State final {
        DocumentIdentity identity;
        Audio::AdaptiveMusicDefinition source;
        SemanticDocumentHistory<Change> history{{64, 1024 * 1024}};

        /** @brief Prepare a complete validated replacement before advancing either source or history. */
        Status Publish(const AdaptiveMusicEdit &edit, const Action action) {
            if (source.revision == std::numeric_limits<std::uint64_t>::max() || !Bounded(edit))
                return Status::LimitExceeded;
            auto next = source;
            AdaptiveMusicEdit before;
            if (!Replace(next, edit, before))
                return Status::InvalidRequest;
            ++next.revision;
            if (const auto status = ValidateAdaptiveMusicDefinition(next); status != Status::Valid)
                return status;
            if (action != Action::Apply) {
                history.DidReplay(action == Action::Redo);
            } else {
                Change change{std::move(before), edit};
                change.bytes = sizeof(Change) + PayloadBytes(change.before) + PayloadBytes(change.after);
                auto prepared = history.Prepare(std::move(change));
                if (!prepared)
                    return Status::LimitExceeded;
                history.Commit(*prepared);
            }
            static_assert(std::is_nothrow_move_assignable_v<Audio::AdaptiveMusicDefinition>);
            source = std::move(next);
            return Status::Valid;
        }

        /** @brief A fresh source revision prevents reusing preview evidence after undo or redo. */
        Status Replay(const DocumentInstanceId instance, const std::uint64_t revision, const Action action) {
            if (instance != identity.instance || revision != source.revision)
                return Status::StaleDefinition;
            const bool redo = action == Action::Redo;
            const auto *change = history.Next(redo);
            if (!change)
                return Status::InvalidRequest;
            return Publish(redo ? change->after : change->before, action);
        }
    };

    /** @copydoc AdaptiveMusicDocument::AdaptiveMusicDocument */
    AdaptiveMusicDocument::AdaptiveMusicDocument(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

    /** @copydoc AdaptiveMusicDocument::~AdaptiveMusicDocument */
    AdaptiveMusicDocument::~AdaptiveMusicDocument() = default;

    /** @copydoc AdaptiveMusicDocument::Open */
    std::unique_ptr<AdaptiveMusicDocument> AdaptiveMusicDocument::Open(DocumentIdentity identity,
                                                                       const Audio::AdaptiveMusicDefinition &source) {
        if (!identity.IsValid() || identity.key.kind != DocumentKind::Asset || ValidateAdaptiveMusicDefinition(source) != Status::Valid)
            return {};
        auto state = std::make_unique<State>(State{std::move(identity), source});
        return std::unique_ptr<AdaptiveMusicDocument>{new AdaptiveMusicDocument(std::move(state))};
    }

    /** @copydoc AdaptiveMusicDocument::Source */
    const Audio::AdaptiveMusicDefinition &AdaptiveMusicDocument::Source() const noexcept {
        return state_->source;
    }

    /** @copydoc AdaptiveMusicDocument::Apply */
    Status AdaptiveMusicDocument::Apply(const DocumentInstanceId instance, const std::uint64_t revision, const AdaptiveMusicEdit &edit) {
        if (instance != state_->identity.instance || revision != state_->source.revision)
            return Status::StaleDefinition;
        return state_->Publish(edit, Action::Apply);
    }

    /** @copydoc AdaptiveMusicDocument::Undo */
    Status AdaptiveMusicDocument::Undo(const DocumentInstanceId instance, const std::uint64_t revision) {
        return state_->Replay(instance, revision, Action::Undo);
    }

    /** @copydoc AdaptiveMusicDocument::Redo */
    Status AdaptiveMusicDocument::Redo(const DocumentInstanceId instance, const std::uint64_t revision) {
        return state_->Replay(instance, revision, Action::Redo);
    }

    /** @copydoc AdaptiveMusicDocument::Preview */
    AdaptiveMusicPreview AdaptiveMusicDocument::Preview(const DocumentInstanceId instance,
                                                        const AdaptiveMusicSimulation &simulation) const noexcept {
        const auto &source = state_->source;
        AdaptiveMusicPreview result{state_->identity.instance, source.revision, simulation.clock, {Status::StaleDefinition}, {}};
        if (instance != result.instance || simulation.timeline.definitionRevision != source.revision)
            return result;
        result.selection = SelectAdaptiveMusicRule(source, simulation.request, simulation.values);
        const auto &choice = result.selection;
        if (choice.status == Status::Selected) {
            Audio::AudioMusicTransitionScheduler scheduler{simulation.timeline};
            const Audio::AudioMusicTransitionRequest request{{simulation.timeline, 1},
                                                             choice.target,
                                                             simulation.fromFrame,
                                                             choice.prefetchFrames,
                                                             choice.fallback};
            result.transition = scheduler.Schedule(simulation.clock, request, simulation.boundaries, simulation.commands);
        }
        return result;
    }
}  // namespace Horo::Editor
