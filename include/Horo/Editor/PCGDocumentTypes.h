#pragma once

/** @file PCGDocumentTypes.h
 * @brief Detached PCG document snapshots, history intents and authoring drafts.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Assets/AssetSourceIdentity.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/PCGDocumentSessionId.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/PCG/PCGGraphAsset.h"
#include "Horo/PCG/PCGNodeCatalog.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace Horo::Editor {
    /** @brief Closed zero-mutation command/lifecycle rejection vocabulary. */
    enum class PCGDocumentCommandFailureReason : std::uint8_t {
        Invalid,
        Stale,
        Unauthorized,
        Limit,
        HistoryLimit,
        Closed,
        WrongThread,
        Cancelled,
        Dirty,
        Conflict,
        Busy,
        Exhausted
    };
    /** @brief Returns the stable descriptor for one rejection. @param reason Closed cause. @return Descriptor. */
    [[nodiscard]] const ErrorCodeDescriptor &PCGDocumentError(PCGDocumentCommandFailureReason reason) noexcept;

    /** @brief Immutable host-composed catalog projection retained by the document, never borrowed. */
    struct PCGDocumentCatalog final {
        std::uint64_t revision{};
        PCG::PCGOperationalTier tier{PCG::PCGOperationalTier::Baseline};
        PCG::PCGGraphSourceLimits limits;
        std::vector<PCG::PCGNodeTypeSupport> types;
    };

    /** @brief Complete source policy edit; no derived plan or preview values. */
    struct SetPCGGraphPolicy final {
        PCG::PCGGenerationMode mode{PCG::PCGGenerationMode::Offline};
        std::uint64_t seed{};
    };

    /** @brief Inserts/replaces one exact semantic node including its stable pin declarations. */
    struct PutPCGNode final {
        PCG::PCGGraphNode value;
    };

    /** @brief Removes one node; callers remove its references in the same atomic transaction. */
    struct RemovePCGNode final {
        PCG::NodeId id;
    };

    /** @brief Inserts/replaces one exact directed edge. */
    struct PutPCGEdge final {
        PCG::PCGGraphEdge value;
    };

    /** @brief Removes one stable directed edge. */
    struct RemovePCGEdge final {
        PCG::EdgeId id;
    };

    /** @brief Inserts/replaces one typed exposed-input binding. */
    struct PutPCGInput final {
        PCG::PCGExposedInput value;
    };

    /** @brief Removes one stable exposed-input binding. */
    struct RemovePCGInput final {
        PCG::ExposedInputId id;
    };

    /** @brief Closed semantic operations supported by source schema 1.1; output semantics live in typed nodes/pins. */
    using PCGDocumentOperation =
        std::variant<SetPCGGraphPolicy, PutPCGNode, RemovePCGNode, PutPCGEdge, RemovePCGEdge, PutPCGInput, RemovePCGInput>;

    /** @brief Exact command fence plus bounded coalesced transaction; cancelled gestures submit nothing. */
    struct PCGDocumentCommand final {
        DocumentSessionId session;
        std::uint64_t expectedRevision{};
        std::uint64_t catalogRevision{};
        bool canEdit{};
        std::vector<PCGDocumentOperation> operations;
        CancellationToken cancellation;
    };

    /** @brief Read-only immutable graph capture; validation/cook/bake cannot acknowledge a source save. */
    struct PCGDocumentSnapshot final {
        Assets::AssetId asset;
        DocumentIdentity identity;
        DocumentSessionId session;
        std::uint64_t revision{};
        std::uint64_t catalogRevision{};
        Sha256Digest state;
        Assets::AssetSourceIdentity acceptedSource;
        PCG::GraphGeneration acceptedGeneration;
        std::shared_ptr<const PCG::PCGGraphAsset> source;
        bool dirty{};
        bool externalConflict{};
    };

    /** @brief Transient typed property draft, never a source or history authority. */
    struct PCGNodePropertyDraft final {
        PCG::NodeId node;
        std::optional<PCG::PCGNodeAuthoringSettings> settings;
        std::optional<Error> diagnostic; /**< Unknown/malformed nodes stay visible and unchanged. */
    };

    /** @brief One explicit inspector gesture captured against exact document and catalog lifetimes.
     * @details Apply emits a single coalesced command; cancel destroys the draft. Reload, history,
     * catalog replacement and close invalidate application through the existing document fences.
     * Presentation fields may contain invalid intermediate values; no authored state changes until Execute succeeds. */
    struct PCGGraphAuthoringDraft final {
        PCGDocumentSnapshot baseline;
        std::uint64_t executableCatalogGeneration{};
        PCG::PCGGraphSourceData values;
        std::vector<PCGNodePropertyDraft> properties;

        /** @brief Captures owned typed controls without repairing unknown settings.
         * @param snapshot Exact source root. @param catalog Host-composed executable schema snapshot.
         * @return Detached draft or invalid capture failure. */
        [[nodiscard]] static Result<PCGGraphAuthoringDraft> Capture(const PCGDocumentSnapshot &snapshot,
                                                                    const PCG::PCGNodeCatalogSnapshot &catalog);
        /** @brief Checks all document, source and schema fences.
         * @param snapshot Current owner snapshot. @param catalog Current executable schemas.
         * @return True only while this gesture can still be applied. */
        [[nodiscard]] bool Matches(const PCGDocumentSnapshot &snapshot, const PCG::PCGNodeCatalogSnapshot &catalog) const noexcept;
        /** @brief Validates schema, capabilities, tier and values before emitting one atomic command.
         * @param current Current owner root. @param catalog Current executable schemas.
         * @param canEdit Explicit writable capability. @return One command or zero-mutation rejection.
         * @details Unsupported modes are preserved in the draft and rejected, never downgraded.
         * Unknown node payloads round-trip unchanged; unrelated supported edits remain possible. */
        [[nodiscard]] Result<PCGDocumentCommand> Command(const PCGDocumentSnapshot &current, const PCG::PCGNodeCatalogSnapshot &catalog,
                                                         bool canEdit) const;
    };
}  // namespace Horo::Editor
