#pragma once

/** @file PCGWorkspaceState.h @brief Owner-thread PCG document and preview lifecycle state for the editor workspace. */

#include "Horo/Editor/PCGGraphDocumentService.h"
#include "PCGPreviewWorkspace.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace Horo {
    class JobSystem;
}

namespace Horo::Editor {
    struct EditorWorkspaceProceduralServices;
    class PCGPreviewSession;

    /** @brief Owns graph sessions and their preview workers on the workspace owner thread. */
    struct PCGWorkspaceState final {
        /** @brief Copies the host's immutable configuration and constructs the canonical document service.
         * @param root Validated project root. @param owner Workspace session incarnation.
         * @param procedural Host configuration borrowed during construction; the migrator outlives this state.
         * @param scheduler Borrowed preview jobs capability, or null when unavailable.
         * @param mutations Borrowed project mutation owner. @param files Borrowed durable source writer.
         * @pre The scheduler, mutation owner and durable writer outlive this state when supplied. */
        PCGWorkspaceState(const std::filesystem::path &root, Assets::AssetId owner, const EditorWorkspaceProceduralServices &procedural,
                          JobSystem *scheduler, const ProjectMutationCoordinator *mutations, DurableFileSystem *files);

        /** @brief Associates one isolated preview session with its live document route. */
        struct Preview final {
            Preview(DocumentInstanceId document, std::unique_ptr<PCGPreviewSession> session) noexcept;
            ~Preview();
            Preview(Preview &&) noexcept;
            Preview &operator=(Preview &&) noexcept;

            DocumentInstanceId document;
            std::unique_ptr<PCGPreviewSession> session;
        };

        PCGGraphDocumentService documents;
        JobSystem *jobs{};
        std::optional<PCGPreviewInputs> previewInputs;
        std::vector<Preview> previews; /**< Destroys workers before releasing preview inputs and the graph service. */
        std::uint64_t nextPreviewWorld{1};
        float autosaveElapsedSeconds{};
        float autosaveRetrySeconds{};
        bool autosaveErrorPresented{};
        bool shutdown{};
    };
}  // namespace Horo::Editor
