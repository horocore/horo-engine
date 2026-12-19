#pragma once

/**
 * @file NetworkDiagnosticCapture.h
 * @brief Consent-bound export and bounded offline review of sanitized diagnostic metadata.
 */

#include "Horo/Network/NetworkDebugger.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::Network {
    /** @brief Maximum number of approved metadata entries in one version-one segment. */
    inline constexpr std::size_t MaximumNetworkDiagnosticCaptureRecords = 256;

    /** @brief Largest version-one capture, a 20-byte header and 256 metadata records of 17 bytes. */
    inline constexpr std::size_t MaximumNetworkDiagnosticCaptureBytes = 20 + MaximumNetworkDiagnosticCaptureRecords * 17;

    /** @brief Offline observation with no connection handle, source identity or payload. */
    struct NetworkDiagnosticCaptureEntry final {
        std::uint64_t sequence{};
        NetworkCaptureKind kind{NetworkCaptureKind::Count};
        std::uint64_t amount{}; /**< Counter or tick in the original collector's units. */
    };

    /** @brief Detached, oldest-first metadata from one complete segment. */
    struct NetworkDiagnosticCaptureReview final {
        NetworkDiagnosticProvider provider{NetworkDiagnosticProvider::Unavailable};
        bool capturePaused{};
        NetworkDiagnosticHistory<NetworkDiagnosticCaptureEntry, MaximumNetworkDiagnosticCaptureRecords> capture{};
    };

    /** @brief Host-owned approval for one displayed publication. Instrumentation alone never authorizes export. */
    struct NetworkDiagnosticCaptureConsent final {
        NetworkDiagnosticSource source{};
        NetworkDiagnosticProvider provider{NetworkDiagnosticProvider::Unavailable};
        std::uint64_t revision{};
        std::uint64_t lastClearRevision{};
        std::uint64_t publishedNanoseconds{};
        std::uint64_t maximumAgeNanoseconds{}; /**< Positive lifetime from publication, measured on the same monotonic clock. */
        std::size_t maximumRecords{};          /**< Oldest retained prefix allowed for export, from one to 256 records. */
        bool capturePaused{};
        bool approved{}; /**< Set only after explicit user approval of this snapshot. */
    };

    /** @brief Closed export outcomes. All failures leave the destination untouched. */
    enum class NetworkDiagnosticCaptureStatus : std::uint8_t {
        Denied,
        Stale,
        Invalid,
        InsufficientSpace,
        Complete
    };

    /** @brief Only the returned prefix contains exportable bytes. */
    struct NetworkDiagnosticCaptureResult final {
        NetworkDiagnosticCaptureStatus status{};
        std::size_t bytes{};
        std::uint64_t dropped{}; /**< Saturating total of capture overflow and records omitted by consent. */
    };

    /**
     * @brief Encode a version-one traffic summary without callbacks, allocation, I/O or raw identifiers.
     * @param snapshot Latest immutable host publication at the export safe point.
     * @param consent Exact approval retained by the host while the user action remains authorized.
     * @param nowNanoseconds Current monotonic time on the publication clock.
     * @param output Caller-owned storage disjoint from both input objects.
     * @return Status, complete byte count and omitted record count on success.
     */
    [[nodiscard]] NetworkDiagnosticCaptureResult EncodeNetworkDiagnosticCapture(const NetworkDebuggerSnapshot &snapshot,
                                                                                const NetworkDiagnosticCaptureConsent &consent,
                                                                                std::uint64_t nowNanoseconds,
                                                                                std::span<std::byte> output) noexcept;

    /**
     * @brief Validate one exact version-one segment without allocation, I/O or debugger access.
     * @param input Exact encoded bytes. Trailing data and concatenated segments are rejected.
     * @param review Caller-owned offline metadata, replaced only on complete success.
     * @return Complete for structurally valid metadata or Invalid. This does not authenticate the producer.
     */
    [[nodiscard]] NetworkDiagnosticCaptureStatus DecodeNetworkDiagnosticCapture(std::span<const std::byte> input,
                                                                                NetworkDiagnosticCaptureReview &review) noexcept;
}  // namespace Horo::Network
