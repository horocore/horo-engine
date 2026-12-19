#include "Horo/Network/NetworkDiagnosticCapture.h"

#include <algorithm>
#include <array>
#include <limits>

namespace Horo::Network {
    namespace {
        using Status = NetworkDiagnosticCaptureStatus;
        constexpr std::size_t HeaderBytes = 20;
        constexpr std::size_t RecordBytes = 17;
        constexpr std::size_t Capacity = std::tuple_size_v<decltype(NetworkDebuggerSnapshot::capture.records)>;
        static_assert(HeaderBytes + Capacity * RecordBytes == MaximumNetworkDiagnosticCaptureBytes);

        /** @brief Version-one codes are independent of the runtime enum ordering. */
        constexpr std::array Providers{NetworkDiagnosticProvider::Deterministic, NetworkDiagnosticProvider::Native,
                                       NetworkDiagnosticProvider::Other};
        constexpr std::array Kinds{NetworkCaptureKind::Connection, NetworkCaptureKind::Replication, NetworkCaptureKind::Rpc,
                                   NetworkCaptureKind::Prediction, NetworkCaptureKind::Interest};

        /** @brief Return a one-based wire code or zero for unsupported metadata. */
        constexpr std::uint8_t Code(const auto &table, auto value) noexcept {
            const auto found = std::ranges::find(table, value);
            return found == table.end() ? 0 : static_cast<std::uint8_t>(found - table.begin() + 1);
        }

        /** @brief Check the entire history before writing even a consent-limited prefix. Clear preserves the source sequence. */
        bool ValidHistory(const NetworkDebuggerSnapshot &snapshot) noexcept {
            const auto &capture = snapshot.capture;
            if (!Code(Providers, snapshot.provider) || capture.size > Capacity || (capture.dropped && capture.size != Capacity) ||
                snapshot.lastClearRevision > snapshot.revision || (snapshot.lastClearRevision == snapshot.revision && capture.size))
                return false;
            std::uint64_t previous{};
            for (const auto &row : std::span{capture.records}.first(capture.size)) {
                if (!row.sequence || !Code(Kinds, row.kind) || (row.kind == NetworkCaptureKind::Connection) != row.connection.IsValid())
                    return false;
                if ((previous || !snapshot.lastClearRevision) && row.sequence != previous + 1)
                    return false;
                previous = row.sequence;
            }
            return true;
        }

        /** @brief Bind approval to the published source and exact capture epoch. */
        bool Matches(const NetworkDebuggerSnapshot &snapshot, const NetworkDiagnosticCaptureConsent &consent) noexcept {
            return snapshot.source == consent.source && snapshot.provider == consent.provider && snapshot.revision == consent.revision &&
                   snapshot.lastClearRevision == consent.lastClearRevision && snapshot.capturePaused == consent.capturePaused &&
                   snapshot.publishedNanoseconds == consent.publishedNanoseconds;
        }

        /** @brief Check the approval against the precise published view before reading any rows. */
        Status CheckConsent(const NetworkDebuggerSnapshot &snapshot, const NetworkDiagnosticCaptureConsent &consent,
                            std::uint64_t nowNanoseconds) noexcept {
            if (!consent.approved || !snapshot.enabled || !snapshot.attached)
                return Status::Denied;
            if (!snapshot.source.Valid() || !snapshot.revision || !snapshot.publishedNanoseconds || !consent.maximumAgeNanoseconds ||
                !consent.maximumRecords || consent.maximumRecords > Capacity)
                return Status::Invalid;
            if (!Matches(snapshot, consent) || nowNanoseconds < snapshot.publishedNanoseconds ||
                nowNanoseconds - snapshot.publishedNanoseconds > consent.maximumAgeNanoseconds)
                return Status::Stale;
            return Status::Complete;
        }

        /** @brief Write one fixed-width big-endian scalar into the preflighted buffer. */
        void Append(std::span<std::byte> &destination, std::uint64_t value, std::size_t width) noexcept {
            for (std::size_t i = width; i > 0; --i) {
                destination[i - 1] = static_cast<std::byte>(value & 0xffU);
                value >>= 8U;
            }
            destination = destination.subspan(width);
        }
    }  // namespace

    /** @copydoc EncodeNetworkDiagnosticCapture */
    NetworkDiagnosticCaptureResult EncodeNetworkDiagnosticCapture(const NetworkDebuggerSnapshot &snapshot,
                                                                  const NetworkDiagnosticCaptureConsent &consent,
                                                                  std::uint64_t nowNanoseconds, std::span<std::byte> output) noexcept {
        if (const auto status = CheckConsent(snapshot, consent, nowNanoseconds); status != Status::Complete)
            return {status};
        if (!ValidHistory(snapshot))
            return {Status::Invalid};
        const auto &capture = snapshot.capture;
        const auto count = std::min(consent.maximumRecords, capture.size);
        const auto bytes = HeaderBytes + count * RecordBytes;
        if (output.size() < bytes)
            return {Status::InsufficientSpace};
        const auto omitted = capture.size - count;
        constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
        const auto dropped = capture.dropped > maximum - omitted ? maximum : capture.dropped + omitted;
        Append(output, 0x484e4443U, 4);  // HNDC
        Append(output, 1, 1);
        Append(output, Code(Providers, snapshot.provider), 1);
        Append(output, snapshot.capturePaused, 1);
        Append(output, 0, 1);
        Append(output, count, 4);
        Append(output, dropped, 8);
        for (const auto &row : std::span{capture.records}.first(count)) {
            Append(output, row.sequence, 8);
            Append(output, Code(Kinds, row.kind), 1);
            Append(output, row.amount, 8);
        }
        return {Status::Complete, bytes, dropped};
    }
}  // namespace Horo::Network
