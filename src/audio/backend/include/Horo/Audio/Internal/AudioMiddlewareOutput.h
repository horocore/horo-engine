#pragma once

/** @file AudioMiddlewareOutput.h
 * @brief Internal single-output middleware lifecycle on the audio control owner.
 */

#include "Horo/Audio/AudioFrontendFrame.h"
#include "Horo/Audio/AudioMiddlewareStats.h"
#include "Horo/Audio/Internal/AudioBackend.h"

namespace Horo::Audio::Backend {
    /** @brief One selected runtime, device, scene and bank generation. The host grants exclusive output ownership. */
    struct MiddlewareOutputConfig final {
        AudioMiddlewareStatsScope scope;
        AudioSceneContextHandle scene;
        AudioMiddlewareVoiceLimits limits;
        bool exclusiveOutput{};
        bool requiresNativeSubmix{};
    };

    /** @brief Preflight facts negotiated by the private host before an adapter is started. */
    struct MiddlewareOutputCapabilities final {
        AudioContributionId adapter;
        std::uint64_t generation{};
        bool normalizedEvents{};
        bool nativeSubmix{};
    };

    /** @brief Rejection is local to one request. A fault requires quiescence. */
    enum class MiddlewareSubmission : std::uint8_t {
        Accepted,
        Rejected,
        Fault
    };

    /** @brief Private control adapter. The caller pins the adapter and stats channel until Shutdown confirms detachment.
     * Implementations copy every submitted frame before returning and never restart an endpoint automatically.
     */
    class IMiddlewareOutput {
    public:
        virtual ~IMiddlewareOutput() = default;
        /** @brief Start only the granted output. @param config Exact admission. @param stats Pinned producer channel.
         * @return True after initialization. Failure still requires shutdown.
         */
        [[nodiscard]] virtual bool Initialize(const MiddlewareOutputConfig &config, AudioMiddlewareStatsBridge &stats) noexcept = 0;
        /** @brief Consume validated Horo values. @param frame One operation. @return Admission or fault. */
        [[nodiscard]] virtual MiddlewareSubmission Submit(const AudioFrontendFrame &frame) noexcept = 0;
        /** @brief Change focus on the control owner. @param focused Explicit host decision. @return True on acknowledgement. */
        [[nodiscard]] virtual bool SetFocus(bool focused) noexcept = 0;
        /** @brief Stop and detach all work. @return True only when no producer or callback can access the session. */
        [[nodiscard]] virtual bool Shutdown() noexcept = 0;
    };

    /** @brief Interruption end releases the external barrier. Only explicit resume can return to Active. */
    enum class MiddlewareOutputPhase : std::uint8_t {
        Idle,
        Initializing,
        Active,
        Interrupted,
        AwaitingResume,
        Lost,
        Failed,
        Closing,
        Closed
    };

    /** @brief HostPolicyRequired forbids automatic native or alternate device activation. */
    enum class MiddlewareOutputStatus : std::uint8_t {
        Ok,
        WrongOwner,
        Busy,
        Unsupported,
        Stale,
        Invalid,
        Rejected,
        HostPolicyRequired,
        AwaitingDetach
    };

    /** @brief Non-reentrant control session. Create a fresh session after device or generation replacement.
     * The host must complete Close before releasing the session, adapter or output grant.
     */
    class AudioMiddlewareOutput final {
    public:
        /** @brief Pin the negotiated peer without starting it.
         * @param config Immutable selected scope. @param adapter Exclusive control adapter.
         */
        AudioMiddlewareOutput(const MiddlewareOutputConfig &config, IMiddlewareOutput &adapter) noexcept;
        /** @brief Admit the selected capabilities. @param capabilities Private adapter evidence. @return Startup disposition. */
        [[nodiscard]] MiddlewareOutputStatus Open(const MiddlewareOutputCapabilities &capabilities) noexcept;
        /** @brief Forward one operation. @param frame Immutable normalized work. @return Typed disposition. */
        [[nodiscard]] MiddlewareOutputStatus Submit(const AudioFrontendFrame &frame) noexcept;
        /** @brief Apply an exact output loss fact. @param loss Loss evidence. @return Host recovery disposition. */
        [[nodiscard]] MiddlewareOutputStatus Observe(const DeviceLost &loss) noexcept;
        /** @brief Consume focus edges. @param edge Exact device interruption. @return Barrier disposition. */
        [[nodiscard]] MiddlewareOutputStatus Observe(const DeviceInterruption &edge) noexcept;
        /** @brief Explicitly regain focus after interruption end. @return Adapter acknowledgement. */
        [[nodiscard]] MiddlewareOutputStatus Resume() noexcept;
        /** @brief Stop once and retry while detachment is pending. @return Ok only after positive detachment. */
        [[nodiscard]] MiddlewareOutputStatus Close() noexcept;

        /** @brief Read lifecycle on the control owner. @return Current session phase. */
        [[nodiscard]] MiddlewareOutputPhase Phase() const noexcept {
            return phase_;
        }

        /** @brief Drain telemetry independently of lifecycle. @param clock Current correlation. @param report Owned projection.
         * @return Consumption status.
         */
        [[nodiscard]] MiddlewareStatsStatus Stats(const AudioClockCorrelationSnapshot &clock, AudioMiddlewareStatsReport &report) noexcept {
            return stats_.Consume(clock, report);
        }

    private:
        [[nodiscard]] MiddlewareOutputStatus Access() const noexcept;
        [[nodiscard]] MiddlewareOutputStatus Fail() noexcept;
        [[nodiscard]] MiddlewareOutputStatus Focus(bool focused) noexcept;
        const MiddlewareOutputConfig config_;
        IMiddlewareOutput &adapter_;
        AudioMiddlewareStatsBridge stats_;
        const std::thread::id owner_{std::this_thread::get_id()};
        MiddlewareOutputPhase phase_{MiddlewareOutputPhase::Idle};
        std::uint64_t lastRequest_{};
        bool calling_{};
    };
}  // namespace Horo::Audio::Backend
