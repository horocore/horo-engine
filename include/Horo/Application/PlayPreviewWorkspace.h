#pragma once
/** @file PlayPreviewWorkspace.h
 * @brief Owner-thread lease for an admitted local multiplayer preview run.
 */
#include "Horo/Application/PlayTopology.h"

#include <memory>
#include <span>

namespace Horo::Application {
    /** @brief Generation of the preview owner and its unique nonzero invocation identity. */
    struct PlayPreviewRun final {
        std::uint64_t generation{};
        std::uint64_t id{};
        bool operator==(const PlayPreviewRun &) const noexcept = default;
    };

    /** @brief Host-private destinations for one child. Keep project inputs read-only and outside these roots. */
    struct PlayPreviewChild final {
        std::filesystem::path working;
        std::filesystem::path settings;
        std::filesystem::path cache;
        std::filesystem::path saves;
        std::filesystem::path diagnostics;
    };

    /** @brief Unique host ownership of child directories and cooperative listener exclusion.
     *
     * All local preview hosts must share a private scratch root protected from rename or replacement.
     * The child server must still bind the requested loopback port and report readiness before clients start.
     * A child receives only its own destinations. The host must enforce that contract and grant read-only
     * source access independently. Never expose the scratch root or these native paths in editor projections.
     *
     * Destroying a live lease without Release leaves the run and its port marker quarantined. After a crash,
     * stop all preview owners using this scratch root and confirm all descendants have exited. Only then may
     * the machine owner retire the matching port-<port>.owner marker in horo-preview after checking its
     * run-<generation>-<id> contents against the retained run. Never infer termination from lock availability.
     */
    class PlayPreviewWorkspace final {
    public:
        /** @brief Revalidate the complete plan and prepare all destinations before any child starts.
         * @param plan Admitted topology with the effective machine listener port.
         * @param catalog Current portable profiles.
         * @param user Current machine overrides.
         * @param capabilities Current preview permissions and generation.
         * @param scratchRoot Existing normalized absolute host-owned directory outside the project.
         * @param run Fresh invocation under the same preview generation.
         * @return Exclusive workspace, or a typed admission, stale identity or storage failure.
         */
        [[nodiscard]] static Result<std::unique_ptr<PlayPreviewWorkspace>> Acquire(
            const PlayTopologyPlan &plan, const PlayTopologyCatalog &catalog, const PlayTopologyUserSettings &user,
            const PlayTopologyCapabilities &capabilities, const std::filesystem::path &scratchRoot, PlayPreviewRun run);

        PlayPreviewWorkspace(const PlayPreviewWorkspace &) = delete;
        PlayPreviewWorkspace &operator=(const PlayPreviewWorkspace &) = delete;

        /** @brief Captured intent. @return Owned immutable plan for launch revalidation. */
        [[nodiscard]] const PlayTopologyPlan &Plan() const noexcept {
            return plan_;
        }

        /** @brief Captured run identity. @return Generation and invocation required for terminal handoff. */
        [[nodiscard]] PlayPreviewRun Run() const noexcept {
            return run_;
        }

        /** @brief Child destinations. @return Plan order while live, empty after terminal release. */
        [[nodiscard]] std::span<const PlayPreviewChild> Children() const noexcept {
            return children_;
        }

        /** @brief Release the listener claim and prune only known empty temporary directories.
         * @param terminal Owner attestation that every child in this exact run either never started or has
         * terminated together with its descendants, including any interrupted launches.
         * @return Success once, or a stale lease or storage error. Child data and diagnostics are preserved.
         */
        [[nodiscard]] Result<void> Release(PlayPreviewRun terminal);

    private:
        PlayPreviewWorkspace(const PlayTopologyPlan &plan, PlayPreviewRun run, std::shared_ptr<DurableFileSystem> files,
                             const std::filesystem::path &root);
        [[nodiscard]] bool Prepare();
        [[nodiscard]] bool OwnsPort() const;

        PlayTopologyPlan plan_;
        PlayPreviewRun run_;
        std::shared_ptr<DurableFileSystem> files_;
        std::vector<PlayPreviewChild> children_;
        std::string identity_;
        std::filesystem::path directory_;
        std::filesystem::path lockPath_;
        std::filesystem::path marker_;
        ExclusiveFileLock port_;
    };
}  // namespace Horo::Application
