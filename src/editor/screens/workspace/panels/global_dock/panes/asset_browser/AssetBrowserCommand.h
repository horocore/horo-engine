#pragma once

/** @file AssetBrowserCommand.h @brief Requests emitted by the Asset Browser. */

#include "Horo/Editor/SourceFileOpenRequest.h"
#include "editor/screens/workspace/ai/AiAssetCreationRequests.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryCreationRequest.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserTransfer.h"

#include <filesystem>
#include <functional>
#include <string>
#include <variant>

namespace Horo::Editor {
    /** @brief Requests that act on the current Asset Browser directory or clipboard. */
    enum class AssetBrowserAction {
        Back,
        Forward,
        Parent,
        Refresh,
        CancelClipboard
    };

    /** @brief Single-path operations; the operation determines whether the path names an entry or directory. */
    struct AssetBrowserPathRequest final {
        enum class Action {
            Navigate,
            Delete,
            Duplicate,
            Copy,
            Cut,
            Paste,
            Reimport,
            Reveal,
            CreateLuaBehavior,
            CreateNativeBehavior
        };
        Action action;
        std::string path;
    };

    /** @brief A new name for an existing entry, folder or sequence. */
    struct AssetBrowserNameRequest final {
        enum class Action {
            Rename,
            CreateFolder,
            CreateSequence
        };
        Action action;
        std::string path;
        std::string name;
    };

    /** @brief Open import with a specific destination. The host still admits the path. */
    struct AssetBrowserImportRequest final {
        std::filesystem::path destination;
    };

    /** @brief Open the current registered source of a recent AI asset. */
    struct AssetBrowserRecentRequest final {
        Assets::AssetId asset;
    };

    /** @brief One request captured during an Asset Browser frame. */
    using AssetBrowserCommand = std::variant<std::monostate, AssetBrowserAction, AssetBrowserPathRequest, AssetBrowserNameRequest,
                                             ContentBrowserAssetTransferRequest, AssetBrowserImportRequest, AssetBrowserRecentRequest,
                                             SourceOpenRequest, BlackboardCreationRequest, StateMachineCreationRequest,
                                             TaskDecisionCreationRequest, EnvironmentQueryCreationRequest, InitialTreeQueryReviewRequest>;

    /** @brief Synchronous command output borrowed for the duration of a panel draw. */
    using AssetBrowserCommandSink = std::function<void(AssetBrowserCommand)>;
}  // namespace Horo::Editor
