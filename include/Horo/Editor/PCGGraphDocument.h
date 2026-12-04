#pragma once
/** @file PCGGraphDocument.h
 * @brief Single typed PCG source authority using shared semantic history and Assets persistence.
 */
#include "Horo/Assets/AssetSourceTypes.h"
#include "Horo/Editor/PCGDocumentTypes.h"
#include "Horo/Editor/SemanticDocumentHistory.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace Horo {
    class DurableFileSystem;
}

namespace Horo::Editor {
    class ProjectMutationCoordinator;

    /** @brief Private exact save capture, shared by source publication and recovery storage. */
    class PCGDocumentSave final {
    public:
        /** @brief Returns captured immutable authored state. @return Exact source/session fence. */
        [[nodiscard]] const PCGDocumentSnapshot &Snapshot() const noexcept {
            return snapshot_;
        }

        /** @brief Returns the single PCG codec's prepared source bytes. @return Immutable owned bytes. */
        [[nodiscard]] std::span<const std::byte> Bytes() const noexcept {
            return bytes_;
        }

    private:
        friend class PCGGraphDocument;
        PCGDocumentSnapshot snapshot_;
        std::vector<std::byte> bytes_;
        PCG::GraphGeneration publishedGeneration_;
        std::uint64_t replacementEpoch_{};
    };

    /** @brief Owner-thread graph specialization; detached roots survive close and replacement.
     * @details Host supplies one never-reused session, one registry AssetId, and immutable catalog.
     * Shared SemanticDocumentHistory retains exact semantic element deltas. Assets owns bytes and
     * durable publication; shared ProjectMutation remains held through the entire native operation.
     * No jobs, compiler, evaluator, widget, target or callbacks are owned. Allocations happen before
     * visible root swaps; bad_alloc propagates without committing authored/history state.
     */
    class PCGGraphDocument final {
    public:
        /** @brief Opens one bounded source through the canonical codec; migration remains dirty.
         * @param asset Stable registry asset. @param identity Workspace routing identity.
         * @param session Fresh host-issued lifetime. @param capture Exact durable bytes and identity.
         * @param catalog Owned semantic support. @param history Finite reversible retention budgets.
         * @param migrator Explicit older-schema migration hook, borrowed only for opening.
         * @return Document or typed zero-admission failure; missing nodes remain inert and round-trip losslessly.
         */
        [[nodiscard]] static Result<PCGGraphDocument> Open(Assets::AssetId asset, DocumentIdentity identity, DocumentSessionId session,
                                                           const Assets::AssetSourceCapture &capture, PCGDocumentCatalog catalog,
                                                           SemanticHistoryLimits history = {},
                                                           const PCG::IPCGGraphSourceMigrator *migrator = nullptr);
        ~PCGGraphDocument();
        PCGGraphDocument(PCGGraphDocument &&) noexcept;
        PCGGraphDocument &operator=(PCGGraphDocument &&) noexcept;
        PCGGraphDocument(const PCGGraphDocument &) = delete;
        PCGGraphDocument &operator=(const PCGGraphDocument &) = delete;
        /** @brief Captures the current immutable root. @return Snapshot or closed/thread error. */
        [[nodiscard]] Result<PCGDocumentSnapshot> Snapshot() const;
        /** @brief Executes one complete transaction against exact session/catalog/source revision.
         * @param command Typed finite intent and admission fence. @return Success or zero-mutation failure.
         */
        [[nodiscard]] Result<void> Execute(const PCGDocumentCommand &command);
        /** @brief Restores exact semantic values without compiler/evaluator work.
         * @param fence Exact command header with no operations. @param redo Replay direction.
         * @return Success or zero-mutation history/admission failure.
         */
        [[nodiscard]] Result<void> Replay(const PCGDocumentCommand &fence, bool redo);
        /** @brief Captures validated codec bytes and exact save fence without marking clean.
         * @param fence Exact command header, permission and cancellation. @return Save ticket or rejection.
         */
        [[nodiscard]] Result<PCGDocumentSave> CaptureSave(const PCGDocumentCommand &fence) const;
        /** @brief Publishes captured source through shared project/native exclusive authority.
         * @param save Exact private capture. @param root Canonical project root. @param path Canonical source.
         * @param mutations Shared project coordinator. @param files Tracked native durable implementation.
         * @param cancellation Cooperative observer. @return Durable or reconciliation receipt; failure never marks clean.
         * @details Edits during save remain dirty; close/reload/catalog replacement fence late receipts.
         */
        [[nodiscard]] Result<Assets::AssetSourcePublication> Save(const PCGDocumentSave &save, const std::filesystem::path &root,
                                                                  const std::filesystem::path &path,
                                                                  const ProjectMutationCoordinator &mutations, DurableFileSystem &files,
                                                                  CancellationToken cancellation = {});
        /** @brief Observes incoming source identity without replacing authored state/history.
         * @param identity Exact independently captured source identity. @return Success or lifecycle rejection.
         */
        [[nodiscard]] Result<void> ObserveExternal(const Assets::AssetSourceIdentity &identity);
        /** @brief Explicitly replaces a clean or authorized-discard root and invalidates old save tickets/history.
         * @param fence Exact admission fence. @param capture Complete incoming source. @param discardDirty Explicit loss decision.
         * @param migrator Explicit migration hook. @return Success or zero-mutation failure.
         */
        [[nodiscard]] Result<void> Reload(const PCGDocumentCommand &fence, const Assets::AssetSourceCapture &capture, bool discardDirty,
                                          const PCG::IPCGGraphSourceMigrator *migrator = nullptr);
        /** @brief Admits a read-only recovered source only via an explicit semantic transaction.
         * @param fence Exact live admission fence. @param recovered Canonical read-only candidate.
         * @param expectedBase Exact recovery accepted durable base; different current source rejects.
         * @return Success with bounded reversible history, or zero-mutation failure; never writes source.
         */
        [[nodiscard]] Result<void> AcceptRecovery(const PCGDocumentCommand &fence, const PCG::PCGGraphAsset &recovered,
                                                  const Assets::AssetSourceIdentity &expectedBase);
        /** @brief Replaces catalog support without losing unknown payloads; invalidates pending captures.
         * @param catalog Strictly newer owned support projection. @return Success or zero-mutation failure.
         */
        [[nodiscard]] Result<void> ReplaceCatalog(PCGDocumentCatalog catalog);
        /** @brief Resolves shared save/discard/cancel close policy. @param discardDirty Explicit loss decision.
         * @return Success or dirty/busy/thread failure. Detached readers remain valid.
         */
        [[nodiscard]] Result<void> Close(bool discardDirty = false);
        /** @brief Reports finite semantic history usage. @return Retained undo count. */
        [[nodiscard]] std::size_t UndoCount() const noexcept;
        /** @brief Reports finite semantic history usage. @return Retained redo count. */
        [[nodiscard]] std::size_t RedoCount() const noexcept;

    private:
        friend class PCGGraphDocumentService;

        /** @brief Validates catalog and tier limits through the canonical model before owner publication. */
        [[nodiscard]] static Result<void> ValidateCatalog(const PCGDocumentCatalog &catalog);

        struct CatalogReplacement final {
            PCGDocumentCatalog catalog;
            std::shared_ptr<const PCG::PCGGraphAsset> source;
        };

        [[nodiscard]] Result<CatalogReplacement> PrepareCatalog(PCGDocumentCatalog catalog) const;
        void CommitCatalog(CatalogReplacement &replacement) noexcept;
        struct State;
        explicit PCGGraphDocument(std::unique_ptr<State> state) noexcept;
        [[nodiscard]] Result<void> CheckAccess() const;
        [[nodiscard]] Result<void> Admit(const PCGDocumentCommand &command) const;
        [[nodiscard]] Result<void> Commit(PCG::PCGGraphSourceData candidate, CancellationToken cancellation);
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Editor
