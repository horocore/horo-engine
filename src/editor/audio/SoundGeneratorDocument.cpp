#include "Horo/Editor/SoundGeneratorDocument.h"

#include "Horo/Audio/AudioErrors.h"
#include "Horo/Editor/SemanticDocumentHistory.h"

#include <algorithm>
#include <limits>
#include <new>
#include <optional>
#include <utility>
#include <vector>

namespace Horo::Editor {
    namespace {
        using namespace Audio;
        using Inverse = std::optional<GeneratorEdit>;

        /** @brief Keep records in stable ID order so removal and undo restore the exact source order. */
        template <typename Record> Inverse SetRecord(std::vector<Record> &records, const Record &value, const std::size_t limit) {
            if (!value.id.IsValid())
                return {};
            const auto found = std::ranges::lower_bound(records, value.id, {}, &Record::id);
            if (found != records.end() && found->id == value.id)
                return std::exchange(*found, value);
            if (records.size() >= limit)
                return {};
            records.insert(found, value);
            return value.id;
        }

        /** @brief Removal requires an exact match and retains the removed record for replay. */
        template <typename Record, typename Id> Inverse RemoveRecord(std::vector<Record> &records, const Id id) {
            const auto found = std::ranges::find(records, id, &Record::id);
            if (found == records.end())
                return {};
            const auto removed = *found;
            records.erase(found);
            return removed;
        }

        /** @brief Detached authored storage. Speaker output order is independent of node order. */
        struct Graph final {
            std::vector<GeneratorNode> nodes;
            std::vector<GeneratorLink> links;
            std::vector<GeneratorNodeId> outputs;

            explicit Graph(const SoundGeneratorSource &source)
                : nodes(source.nodes.begin(), source.nodes.end()), links(source.links.begin(), source.links.end()),
                  outputs(source.outputs.begin(), source.outputs.end()) {
                std::ranges::sort(nodes, {}, &GeneratorNode::id);
                std::ranges::sort(links, {}, &GeneratorLink::id);
            }

            /** @brief Form a temporary view with the exact compiler identity. */
            SoundGeneratorSource View(const GeneratorAssetId asset, const std::uint64_t revision) const noexcept {
                return {asset, revision, 1, nodes, links, outputs};
            }

            /** @brief Update a detached candidate and return the exact inverse command. */
            Inverse Change(const GeneratorEdit &edit) {
                if (const auto *node = std::get_if<GeneratorNode>(&edit))
                    return SetRecord(nodes, *node, MaximumGeneratorNodes);
                if (const auto *link = std::get_if<GeneratorLink>(&edit))
                    return SetRecord(links, *link, MaximumGeneratorLinks);
                if (const auto *id = std::get_if<GeneratorNodeId>(&edit))
                    return RemoveRecord(nodes, *id);
                if (const auto *id = std::get_if<GeneratorLinkId>(&edit))
                    return RemoveRecord(links, *id);
                const auto *output = std::get_if<SetGeneratorOutput>(&edit);
                if (!output || output->channel >= outputs.size())
                    return {};
                return SetGeneratorOutput{output->channel, std::exchange(outputs[output->channel], output->node)};
            }
        };

        /** @brief Store semantic edits only. Old programs stay alive solely through explicit preview owners. */
        struct Transaction final {
            std::vector<GeneratorEdit> forward;
            std::vector<GeneratorEdit> inverse;
            std::size_t bytes{};
        };

        enum class Action : std::uint8_t {
            Apply,
            Undo,
            Redo
        };

        /** @brief Report a rejected command without publishing a partial candidate. */
        Result<void> Reject(const ErrorCodeDescriptor &error) {
            return Result<void>::Failure(MakeError(error));
        }
    }  // namespace

    /** @brief The published graph and program always have the same revision. */
    struct SoundGeneratorDocument::State final {
        DocumentIdentity identity;
        Graph graph;
        std::shared_ptr<const Audio::CompiledSoundGenerator> program;
        SemanticDocumentHistory<Transaction> history{{64, 1024 * 1024}};

        /** @brief Correlate a host request before borrowing a graph or undo entry. */
        bool Matches(const DocumentInstanceId instance, const std::uint64_t revision) const noexcept {
            return identity.instance == instance && program->Revision() == revision;
        }

        /** @brief Run every mutation against detached storage, then commit with nonthrowing transfers. */
        Result<void> Commit(const Action action, const std::span<const GeneratorEdit> edits, GeneratorBudgetRejection *budget) try {
            if (edits.empty() || edits.size() > MaximumGeneratorEdits)
                return Reject(AudioErrors::GraphBuildFailed);
            if (program->Revision() == std::numeric_limits<std::uint64_t>::max())
                return Reject(AudioErrors::GraphStaleCandidate);
            auto candidate = graph;
            Transaction transaction;
            for (const auto &edit : edits) {
                auto inverse = candidate.Change(edit);
                if (!inverse)
                    return Reject(AudioErrors::GraphBuildFailed);
                if (action == Action::Apply)
                    transaction.inverse.push_back(std::move(*inverse));
            }
            const auto view = candidate.View(program->Asset(), program->Revision() + 1);
            auto compiled = CompiledSoundGenerator::Compile(view, program->Profile(), budget);
            if (!compiled.HasValue())
                return Result<void>::Failure(compiled.ErrorValue());
            auto next = std::make_shared<const CompiledSoundGenerator>(std::move(compiled).Value());
            if (action == Action::Apply) {
                std::ranges::reverse(transaction.inverse);
                transaction.forward.assign(edits.begin(), edits.end());
                transaction.bytes =
                    sizeof(Transaction) + (transaction.forward.capacity() + transaction.inverse.capacity()) * sizeof(GeneratorEdit);
                auto prepared = history.Prepare(std::move(transaction));
                if (!prepared)
                    return Reject(AudioErrors::MemoryBudgetExceeded);
                history.Commit(*prepared);
            } else {
                history.DidReplay(action == Action::Redo);
            }
            static_assert(std::is_nothrow_move_assignable_v<Graph>);
            graph = std::move(candidate);
            program = std::move(next);
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {  // Use the same rejection path as validation failures.

            return Reject(AudioErrors::MemoryAllocationFailed);
        }

        /** @brief Revalidate undo and redo with the same production compiler. */
        Result<void> Replay(const DocumentInstanceId instance, const std::uint64_t revision, const Action action) {
            if (!Matches(instance, revision))
                return Reject(AudioErrors::GraphStaleCandidate);
            const auto *entry = history.Next(action == Action::Redo);
            if (!entry)
                return Reject(AudioErrors::GraphBuildFailed);
            return Commit(action, action == Action::Redo ? entry->forward : entry->inverse, nullptr);
        }
    };

    /** @copydoc SoundGeneratorDocument::SoundGeneratorDocument */
    SoundGeneratorDocument::SoundGeneratorDocument(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

    /** @copydoc SoundGeneratorDocument::~SoundGeneratorDocument */
    SoundGeneratorDocument::~SoundGeneratorDocument() = default;

    /** @copydoc SoundGeneratorDocument::Open */
    Result<std::unique_ptr<SoundGeneratorDocument>> SoundGeneratorDocument::Open(DocumentIdentity identity,
                                                                                 const Audio::SoundGeneratorSource &source,
                                                                                 const Audio::GeneratorProfile &profile) try {
        using Opened = Result<std::unique_ptr<SoundGeneratorDocument>>;
        if (!identity.IsValid() || identity.key.kind != DocumentKind::Asset)
            return Opened::Failure(MakeError(AudioErrors::GraphStaleCandidate));
        auto compiled = CompiledSoundGenerator::Compile(source, profile);
        if (!compiled.HasValue())
            return Opened::Failure(compiled.ErrorValue());
        auto plan = std::make_shared<const CompiledSoundGenerator>(std::move(compiled).Value());
        auto state = std::make_unique<State>(State{std::move(identity), Graph{source}, std::move(plan)});
        return Opened::Success(std::unique_ptr<SoundGeneratorDocument>{new SoundGeneratorDocument(std::move(state))});
    } catch (const std::bad_alloc &) {  // Keep allocation errors in the document result.

        return Result<std::unique_ptr<SoundGeneratorDocument>>::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
    }

    /** @copydoc SoundGeneratorDocument::Source */
    Audio::SoundGeneratorSource SoundGeneratorDocument::Source() const noexcept {
        return state_->graph.View(state_->program->Asset(), state_->program->Revision());
    }

    /** @copydoc SoundGeneratorDocument::Capture */
    std::shared_ptr<const Audio::CompiledSoundGenerator> SoundGeneratorDocument::Capture(const DocumentInstanceId instance,
                                                                                         const std::uint64_t revision) const noexcept {
        return state_->Matches(instance, revision) ? state_->program : nullptr;
    }

    /** @copydoc SoundGeneratorDocument::Apply */
    Result<void> SoundGeneratorDocument::Apply(const DocumentInstanceId instance, const std::uint64_t revision,
                                               const std::span<const GeneratorEdit> edits, Audio::GeneratorBudgetRejection *budget) {
        if (budget)
            *budget = {};
        if (!state_->Matches(instance, revision))
            return Reject(AudioErrors::GraphStaleCandidate);
        return state_->Commit(Action::Apply, edits, budget);
    }

    /** @copydoc SoundGeneratorDocument::Undo */
    Result<void> SoundGeneratorDocument::Undo(const DocumentInstanceId instance, const std::uint64_t revision) {
        return state_->Replay(instance, revision, Action::Undo);
    }

    /** @copydoc SoundGeneratorDocument::Redo */
    Result<void> SoundGeneratorDocument::Redo(const DocumentInstanceId instance, const std::uint64_t revision) {
        return state_->Replay(instance, revision, Action::Redo);
    }
}  // namespace Horo::Editor
