#pragma once

/** @file SoundGeneratorDocument.h
 * @brief Revision-pinned graph editing and compiled preview captures for procedural audio.
 */

#include "Horo/Audio/SoundGeneratorCompiler.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <memory>

namespace Horo::Editor {
    /** @brief Redirect an existing speaker output without changing the target layout. */
    struct SetGeneratorOutput final {
        std::uint32_t channel{};
        Audio::GeneratorNodeId node;
    };

    /** @brief A record inserts or replaces by ID. A bare ID removes that record. */
    using GeneratorEdit =
        std::variant<Audio::GeneratorNode, Audio::GeneratorLink, Audio::GeneratorNodeId, Audio::GeneratorLinkId, SetGeneratorOutput>;
    inline constexpr std::size_t MaximumGeneratorEdits = 64;

    /** @brief Control-thread owner of one editable graph. Only validated programs can become preview candidates.
     * @details The host attaches a captured plan through normal voice preparation and retains it through retirement.
     *          Document edits never mutate the program already used by a callback.
     */
    class SoundGeneratorDocument final {
    public:
        /** @brief Compile and own an independent copy of the input graph.
         * @param identity Host asset document. @param source Borrowed authored records. @param profile Immutable preview target.
         * @return Document or identity, compilation or allocation error.
         */
        [[nodiscard]] static Result<std::unique_ptr<SoundGeneratorDocument>> Open(DocumentIdentity identity,
                                                                                  const Audio::SoundGeneratorSource &source,
                                                                                  const Audio::GeneratorProfile &profile);
        /** @brief Release document-owned state without invalidating independently retained plans. */
        ~SoundGeneratorDocument();
        SoundGeneratorDocument(const SoundGeneratorDocument &) = delete;
        SoundGeneratorDocument &operator=(const SoundGeneratorDocument &) = delete;

        /** @brief Borrow the current source, valid until the next accepted document change. */
        [[nodiscard]] Audio::SoundGeneratorSource Source() const noexcept;
        /** @brief Retain the current immutable program.
         * @param instance Expected document instance. @param revision Expected source revision.
         * @return Pinned program or null for a stale request.
         */
        [[nodiscard]] std::shared_ptr<const Audio::CompiledSoundGenerator> Capture(DocumentInstanceId instance,
                                                                                   std::uint64_t revision) const noexcept;
        /** @brief Apply an ordered transaction. Only the complete candidate must be connected and acyclic.
         * @param instance Expected document instance. @param revision Expected source revision.
         * @param edits At most MaximumGeneratorEdits commands. @param budget Optional compiler budget detail.
         * @return Success at a fresh revision or rejection preserving the current source, program and history.
         */
        [[nodiscard]] Result<void> Apply(DocumentInstanceId instance, std::uint64_t revision, std::span<const GeneratorEdit> edits,
                                         Audio::GeneratorBudgetRejection *budget = nullptr);
        /** @brief Recompile the preceding graph at a new revision.
         * @param instance Expected document instance. @param revision Expected source revision. @return Success or typed failure.
         */
        [[nodiscard]] Result<void> Undo(DocumentInstanceId instance, std::uint64_t revision);
        /** @brief Recompile the next retained graph at a new revision.
         * @param instance Expected document instance. @param revision Expected source revision. @return Success or typed failure.
         */
        [[nodiscard]] Result<void> Redo(DocumentInstanceId instance, std::uint64_t revision);

    private:
        struct State;
        /** @brief Adopt a successfully compiled graph and its history. */
        explicit SoundGeneratorDocument(std::unique_ptr<State> state) noexcept;
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Editor
