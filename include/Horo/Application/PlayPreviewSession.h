#pragma once
/** @file PlayPreviewSession.h
 * @brief Owner-thread orchestration of a single generation of local multiplayer processes.
 */
#include "Horo/Application/PlayPreviewWorkspace.h"

#include <chrono>
#include <memory>

namespace Horo {
    class IExternalProcessRunner;
}

namespace Horo::Application {
    /** @brief Host-approved absolute executable and individual UTF-8 argument values. Never exposed to presentation. */
    struct PlayPreviewCommand final {
        std::string executable;
        std::vector<std::string> arguments;
    };

    /** @brief Host evidence from the selected participant's private readiness channel. */
    enum class PlayPreviewAdmission : std::uint8_t {
        Pending,
        Ready,
        Rejected
    };

    /** @brief Owner-thread capabilities. Implementations must not reenter the session.
     * Only a host that can enforce read-only source access and separate child destinations may provide these capabilities.
     */
    class IPlayPreviewHost {
    public:
        virtual ~IPlayPreviewHost() = default;

        /** @brief Select a compatible built product, map, loopback endpoints and authorized launch options.
         * @param workspace Immutable plan, scope and private child destinations. Borrowed for this call only.
         * @param index Participant in plan order. Zero is the listening process.
         * @return Complete argv for a compatible target or typed refusal. Do not start a child here. */
        [[nodiscard]] virtual Result<PlayPreviewCommand> Prepare(const PlayPreviewWorkspace &workspace, std::size_t index) = 0;

        /** @brief Poll independent readiness without blocking or trusting stdout.
         * @param run Current owner and session identity.
         * @param index Participant whose launch was requested.
         * @return Ready after listener binding and host admission, or after client admission for a client slot. */
        [[nodiscard]] virtual PlayPreviewAdmission Admission(PlayPreviewRun run, std::size_t index) noexcept = 0;
    };

    /** @brief One all-or-nothing group. Only Running means every admitted participant is ready. */
    enum class PlayPreviewPhase : std::uint8_t {
        StartingHost,
        StartingClients,
        Running,
        Stopped,
        Failed
    };
    /** @brief Terminal reason, without executable paths, command arguments or child output. */
    enum class PlayPreviewEnd : std::uint8_t {
        None,
        Stop,
        Stale,
        Timeout,
        Refused,
        LaunchFailed,
        ChildExited,
        CleanupFailed
    };

    /** @brief Value-only diagnostic evidence for a participant. */
    struct PlayPreviewParticipant final {
        Network::NetworkProjectRole role{};
        bool launched{};
        bool admitted{};
        bool finished{};
        std::uint64_t outputLines{};
        std::uint64_t errorLines{};
    };

    /** @brief Immutable copy for editor presentation, identified by run and participant ordinal. */
    struct PlayPreviewSnapshot final {
        PlayPreviewRun run;
        PlayPreviewPhase phase{PlayPreviewPhase::StartingHost};
        PlayPreviewEnd end{};
        std::array<PlayPreviewParticipant, 9> participants{};
        std::size_t count{};
    };

    /** @brief Session owned by the application host independently of editor panels.
     *
     * All operations including destruction run on its owner thread. Destruction cancels and joins
     * outstanding workers. The process runner must support concurrent requests and complete tree
     * cancellation. A launch failure cancels siblings immediately. Pump on the host loop to finish teardown.
     */
    class PlayPreviewSession final {
    public:
        using Clock = std::chrono::steady_clock;
        /** @brief Preflight the complete command set before dispatching the listening participant.
         * @param workspace Fresh admitted workspace, consumed and released even on preparation refusal.
         * @param catalog Current project publication.
         * @param user Current machine settings.
         * @param capabilities Current preview permissions.
         * @param host Readiness and target authority, borrowed through destruction.
         * @param runner Shell-free, tree-owning runner, borrowed through destruction.
         * @param deadline Absolute monotonic startup bound applying to all participants.
         * @return Pending session or typed refusal. No process survives a failed start. */
        [[nodiscard]] static Result<std::unique_ptr<PlayPreviewSession>> Start(std::unique_ptr<PlayPreviewWorkspace> workspace,
                                                                               const PlayTopologyCatalog &catalog,
                                                                               const PlayTopologyUserSettings &user,
                                                                               const PlayTopologyCapabilities &capabilities,
                                                                               IPlayPreviewHost &host, IExternalProcessRunner &runner,
                                                                               Clock::time_point deadline);

        ~PlayPreviewSession();
        PlayPreviewSession(const PlayPreviewSession &) = delete;
        PlayPreviewSession &operator=(const PlayPreviewSession &) = delete;

        /** @brief Revalidate authority, advance admission or finish rollback after refusal, timeout or process exit.
         * @param catalog Current project publication.
         * @param user Current machine settings.
         * @param capabilities Current owner-issued evidence.
         * @return Bounded projection. Terminal transitions wait for all process trees to drain. */
        [[nodiscard]] PlayPreviewSnapshot Pump(const PlayTopologyCatalog &catalog, const PlayTopologyUserSettings &user,
                                               const PlayTopologyCapabilities &capabilities);

        /** @brief Explicitly stop only the matching run. Repeated stops of the same run are idempotent.
         * @param run Exact run selected by the host.
         * @return Final snapshot after joining every worker or a stale-run rejection. */
        [[nodiscard]] Result<PlayPreviewSnapshot> Stop(PlayPreviewRun run);

    private:
        struct Impl;
        explicit PlayPreviewSession(std::unique_ptr<Impl> impl) noexcept;
        std::unique_ptr<Impl> impl_;
    };
}  // namespace Horo::Application
