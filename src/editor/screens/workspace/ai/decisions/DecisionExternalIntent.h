#pragma once

/** @file DecisionExternalIntent.h @brief Reviewed source identity and intent for a Decision document conflict. */

#include "DecisionGraphDocumentFence.h"
#include "Horo/Assets/AssetSourceIdentity.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/ProcessDataImport.h"

#include <cstdint>
#include <optional>

namespace Horo::Editor {
    /** @brief Exact reviewed graph and layout sources observed for one open document revision. */
    struct DecisionExternalReview final {
        Assets::AssetSourceIdentity source;
        Assets::AssetSourceIdentity layout;
        std::uint64_t revision{};
        bool graphChanged{};
        bool layoutChanged{};
        std::optional<Assets::AssetSourceIdentity> interruptedSave;
        bool operator==(const DecisionExternalReview &) const = default;
    };

    /** @brief Explicit choices for the reviewed Decision source pair. */
    enum class DecisionExternalAction : std::uint8_t {
        Review,
        Reload,
        Merge,
        KeepDraft,
        AcceptDiskPair
    };

    namespace DecisionExternalErrors {
        extern HORO_ERROR_DESCRIPTOR_IMPORT const ErrorCodeDescriptor Overlap;
    }

    struct DecisionExternalRequest final {
        DecisionGraphDocumentFence fence;
        DecisionExternalAction action{DecisionExternalAction::Review};
        std::optional<DecisionExternalReview> reviewed;
    };
}  // namespace Horo::Editor
