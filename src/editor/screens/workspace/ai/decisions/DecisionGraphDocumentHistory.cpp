#include "DecisionGraphDocumentHistory.h"

#include "Horo/Application/DecisionCookErrors.h"
#include "Horo/Assets/AssetSourcePublication.h"

#include <limits>
#include <utility>

namespace Horo::Editor {
    /** @copydoc DecisionGraphDocumentHistory::PrepareChange */
    Result<DecisionGraphDocumentHistory::Prepared> DecisionGraphDocumentHistory::PrepareChange(const DecisionGraphHistoryFence &current,
                                                                                               DecisionGraphDocumentRoot candidate,
                                                                                               std::size_t bytes,
                                                                                               std::uint64_t group) const {
        if (!Valid(current) || !candidate.graph || !candidate.layout || (group != 0 && current.conflict))
            return Result<Prepared>::Failure(MakeError(Application::DecisionCookErrors::Stale));
        auto prepared = history_.Prepare({current.root, candidate, bytes, group});
        if (!prepared)
            return Result<Prepared>::Failure(MakeError(Assets::AssetSourceErrors::Limit));
        return Result<Prepared>::Success(Prepared{this, serial_, current, std::move(candidate), std::move(prepared)});
    }

    /** @copydoc DecisionGraphDocumentHistory::PrepareReplay */
    Result<DecisionGraphDocumentHistory::Prepared> DecisionGraphDocumentHistory::PrepareReplay(const DecisionGraphHistoryFence &current,
                                                                                               bool redo, std::uint64_t group) const {
        const auto *entry = history_.Next(redo);
        if (!Valid(current) || !entry || entry->group != group || current.root != (redo ? entry->before : entry->after) ||
            (group != 0 && current.conflict))
            return Result<Prepared>::Failure(MakeError(Application::DecisionCookErrors::Stale));
        return Result<Prepared>::Success(Prepared{this, serial_, current, redo ? entry->after : entry->before, {}, redo});
    }

    /** @copydoc DecisionGraphDocumentHistory::CanPublish */
    bool DecisionGraphDocumentHistory::CanPublish(const Prepared &prepared, const DecisionGraphHistoryFence &current) const noexcept {
        return prepared.owner_ == this && prepared.serial_ == serial_ && (prepared.history_ || prepared.redo_) &&
               prepared.candidate_.graph && prepared.candidate_.layout && Valid(current) &&
               prepared.expected_.document.instance == current.document.instance &&
               prepared.expected_.document.revision == current.document.revision &&
               prepared.expected_.acceptedSource == current.acceptedSource && prepared.expected_.root == current.root &&
               prepared.expected_.conflict == current.conflict;
    }

    /** @copydoc DecisionGraphDocumentHistory::Publish */
    bool DecisionGraphDocumentHistory::Publish(Prepared &prepared, const DecisionGraphHistoryFence &current) noexcept {
        if (!CanPublish(prepared, current))
            return false;
        if (prepared.redo_)
            history_.DidReplay(*prepared.redo_);
        else
            history_.Commit(*prepared.history_);
        prepared.owner_ = nullptr;
        ++serial_;
        return true;
    }

    /** @copydoc DecisionGraphDocumentHistory::NextReferenceGroup */
    std::optional<std::uint64_t> DecisionGraphDocumentHistory::NextReferenceGroup(bool redo) const noexcept {
        const auto *entry = history_.Next(redo);
        return entry && entry->group ? std::optional{entry->group} : std::nullopt;
    }

    /** @copydoc DecisionGraphDocumentHistory::HasReplay */
    bool DecisionGraphDocumentHistory::HasReplay(bool redo) const noexcept {
        return history_.Next(redo) != nullptr;
    }

    /** @copydoc DecisionGraphDocumentHistory::RetireReferenceGroup */
    void DecisionGraphDocumentHistory::RetireReferenceGroup(std::uint64_t group) noexcept {
        if (group && history_.RetireUnavailable([group](const Entry &entry, bool) noexcept {
            return entry.group == group;
        }))
            ++serial_;
    }

    /** @copydoc DecisionGraphDocumentHistory::Valid */
    bool DecisionGraphDocumentHistory::Valid(const DecisionGraphHistoryFence &fence) noexcept {
        return fence.document.instance.IsValid() && fence.document.revision != 0 &&
               fence.document.revision != std::numeric_limits<std::uint64_t>::max() && fence.root.graph && fence.root.layout;
    }
}  // namespace Horo::Editor
