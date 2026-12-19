#include "Horo/Network/NetworkInputHistory.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Network {
    namespace {
        using enum ReplicationExecutionRole;
        using Input::GameplayInputFrame;
        using Input::SimulationTick;
        constexpr std::size_t ScopeBytes = 64;
        constexpr std::size_t BatchHeaderBytes = ScopeBytes + 17;
        constexpr std::size_t FrameBytes = 17;
        constexpr std::size_t ReceiptBytes = ScopeBytes + 24;
        static_assert(BatchHeaderBytes + MaximumNetworkInputBatch * FrameBytes == MaximumNetworkInputPacketBytes);
        static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4);

        enum class Kind : std::uint8_t {
            Batch = 1,
            Receipt = 2
        };

        /** @brief Returns a typed rejection without retaining frame data in diagnostics. */
        template <class T = void> Result<T> Reject(const ErrorCodeDescriptor &code) {
            return Result<T>::Failure(MakeError(code));
        }

        /** @brief Appends a fixed-width big-endian scalar after the complete layout has been sized. */
        template <std::unsigned_integral T> void Put(std::span<std::byte> &bytes, T value) noexcept {
            for (std::size_t i = sizeof(T); i > 0; --i) {
                bytes[i - 1] = static_cast<std::byte>(value & 0xffU);
                value = static_cast<T>(value >> 8U);
            }
            bytes = bytes.subspan(sizeof(T));
        }

        /** @brief Reads one scalar from a prevalidated fixed-size prefix or row. */
        template <std::unsigned_integral T> T Take(std::span<const std::byte> &bytes) noexcept {
            std::uint64_t value{};
            for (const auto byte : bytes.first(sizeof(T)))
                value = (value << 8U) | std::to_integer<std::uint8_t>(byte);
            bytes = bytes.subspan(sizeof(T));
            return static_cast<T>(value);
        }

        /** @brief Only authority-issued shared identities cross the wire. Connection handles remain local. */
        std::array<std::byte, ScopeBytes> Scope(const NetworkInputGrant &grant, const Kind kind) noexcept {
            std::array<std::byte, ScopeBytes> bytes{};
            std::span<std::byte> out{bytes};
            const auto &role = grant.binding;
            Put<std::uint8_t>(out, 1);
            Put(out, static_cast<std::uint8_t>(kind));
            Put(out, role.session.Value());
            Put(out, role.object.Epoch().Value());
            Put(out, role.object.Slot());
            Put(out, role.object.Generation());
            Put(out, role.revision.Value());
            Put(out, role.autonomousOwner->Value());
            Put(out, grant.stream.Value());
            Put(out, grant.schema.Value());
            Put(out, grant.firstTick);
            return bytes;
        }

        /** @brief Writes the expected scope and tick/sequence pair into an already-sized destination. */
        void WriteHeader(std::span<std::byte> &out, const NetworkInputGrant &grant, Kind kind, SimulationTick tick,
                         std::uint64_t sequence) noexcept {
            std::ranges::copy(Scope(grant, kind), out.begin());
            out = out.subspan(ScopeBytes);
            Put(out, tick);
            Put(out, sequence);
        }

        /** @brief Compares the exact scope without trusting packet fields to construct a grant. */
        bool ReadHeader(std::span<const std::byte> &in, const NetworkInputGrant &grant, Kind kind, SimulationTick &tick,
                        std::uint64_t &sequence) noexcept {
            if (!std::ranges::equal(in.first(ScopeBytes), Scope(grant, kind)))
                return false;
            in = in.subspan(ScopeBytes);
            tick = Take<std::uint64_t>(in);
            sequence = Take<std::uint64_t>(in);
            return true;
        }

        constexpr std::uint32_t NegativeZero = 0x80000000U;

        /** @brief Classify binary32 without arithmetic affected by the host denormal mode. */
        constexpr bool FiniteAxis(const std::uint32_t bits) noexcept {
            constexpr std::uint32_t exponent = 0x7f800000U;
            return (bits & exponent) != exponent;
        }

        /** @brief Finite binary32 axes use a single zero encoding. */
        bool Canonicalize(GameplayInputFrame &frame) noexcept {
            for (float *axis : {&frame.moveX, &frame.moveY, &frame.lookX, &frame.lookY}) {
                const auto bits = std::bit_cast<std::uint32_t>(*axis);
                if (!FiniteAxis(bits))
                    return false;
                if (bits == NegativeZero)
                    *axis = 0.0F;
            }
            return true;
        }

        /** @brief Encodes the complete semantic frame, independent of native struct padding. */
        void WriteFrame(std::span<std::byte> &out, const GameplayInputFrame &frame) noexcept {
            for (const float axis : {frame.moveX, frame.moveY, frame.lookX, frame.lookY})
                Put(out, std::bit_cast<std::uint32_t>(axis));
            Put<std::uint8_t>(out, frame.jumpPressed | (frame.interactPressed << 1) | (frame.moveDown << 2) | (frame.movePressed << 3) |
                                       (frame.moveReleased << 4));
        }

        /** @brief Compare canonical wire bytes because floating-point equality may treat subnormals as zero. */
        bool MatchesRow(const GameplayInputFrame &slot, const std::span<const std::byte, FrameBytes> row) noexcept {
            std::array<std::byte, FrameBytes> bytes;
            std::span<std::byte> out{bytes};
            WriteFrame(out, slot);
            return std::ranges::equal(bytes, row);
        }

        /** @brief Decodes exactly one row. Reserved flag bits and non-canonical axes are rejected. */
        bool ReadFrame(std::span<const std::byte> &in, GameplayInputFrame &frame) noexcept {
            for (float *axis : {&frame.moveX, &frame.moveY, &frame.lookX, &frame.lookY}) {
                const auto bits = Take<std::uint32_t>(in);
                if (bits == NegativeZero || !FiniteAxis(bits))
                    return false;
                *axis = std::bit_cast<float>(bits);
            }
            const auto flags = Take<std::uint8_t>(in);
            frame.jumpPressed = (flags & 1U) != 0;
            frame.interactPressed = (flags & 2U) != 0;
            frame.moveDown = (flags & 4U) != 0;
            frame.movePressed = (flags & 8U) != 0;
            frame.moveReleased = (flags & 16U) != 0;
            return (flags & 0xe0U) == 0;
        }

        /** @brief An expired attachment must never fall back to caller-only evidence. */
        bool RoleCurrent(const std::optional<std::weak_ptr<const ReplicationRoleState>> &role,
                         const ReplicationRoleBinding &binding) noexcept {
            if (!role)
                return true;
            const auto state = role->lock();
            return state && state->IsCurrent(binding);
        }

        /** @brief Role validity alone does not grant the caller permission to send another player's input. */
        bool Authorized(const NetworkInputGrant &grant) noexcept {
            const auto &role = grant.binding;
            return role.IsValid() && grant.connection.IsValid() && grant.admission.IsValid() && grant.remote.IsValid() &&
                   grant.stream.IsValid() && grant.schema.IsValid() && grant.firstTick != 0 &&
                   (role.role == AutonomousClient || (role.role == AuthorityServer && role.autonomousOwner == grant.remote));
        }
    }  // namespace

    /** @brief Allocate frames separately from the control block so stale weak receipts cannot retain ring storage. */
    NetworkInputHistory::NetworkInputHistory(const NetworkInputGrant &grant, NetworkInputLimits limits)
        : owner_(std::this_thread::get_id()), grant_(grant), limits_(limits),
          frames_(std::make_unique<GameplayInputFrame[]>(limits.window)), retired_(grant.firstTick - 1), produced_(retired_) {}

    /** @copydoc NetworkInputHistory::Create */
    Result<NetworkInputHistory> NetworkInputHistory::Create(const NetworkInputGrant &grant, const NetworkInputLimits limits) {
        if (!Authorized(grant))
            return Reject<NetworkInputHistory>(NetworkErrors::ReplicationAuthorityDenied);
        if (!limits.window || limits.window > MaximumNetworkInputWindow || !limits.batch || limits.batch > limits.window ||
            limits.batch > MaximumNetworkInputBatch)
            return Reject<NetworkInputHistory>(NetworkErrors::TransportBudgetInvalid);
        try {
            return Result<NetworkInputHistory>::Success(NetworkInputHistory{grant, limits});
        } catch (const std::bad_alloc &) {
            return Reject<NetworkInputHistory>(NetworkErrors::ReplicationCapacityExceeded);
        }
    }

    /** @copydoc NetworkInputHistory::CreateBound */
    Result<NetworkInputHistory> NetworkInputHistory::CreateBound(const NetworkInputGrant &grant, const NetworkInputLimits limits,
                                                                 const std::shared_ptr<const ReplicationRoleState> &role) {
        if (!role)
            return Reject<NetworkInputHistory>(NetworkErrors::ReplicationRoleContextInvalid);
        const auto published = role->Snapshot();
        if (published.HasError())
            return Result<NetworkInputHistory>::Failure(published.ErrorValue());
        if (published.Value() != grant.binding)
            return Reject<NetworkInputHistory>(NetworkErrors::ReplicationWorldStale);
        auto created = Create(grant, limits);
        if (created.HasError())
            return created;
        auto history = std::move(created).Value();
        history.role_.emplace(role);
        return Result<NetworkInputHistory>::Success(std::move(history));
    }

    /** @brief Rejects stale grants before accessing any queued frames. */
    Result<void> NetworkInputHistory::Check(const NetworkInputGrant &current, const ReplicationExecutionRole expected) const {
        if (std::this_thread::get_id() != owner_)
            return Reject(NetworkErrors::ReplicationRoleWrongThread);
        if (!frames_)
            return Reject(NetworkErrors::MessageDeliveryTerminal);
        if (!RoleCurrent(role_, grant_.binding)) {
            frames_.reset();
            return Reject(NetworkErrors::ReplicationWorldStale);
        }
        if (current != grant_)
            return Reject(NetworkErrors::ReplicationWorldStale);
        if (grant_.binding.role != expected)
            return Reject(NetworkErrors::ReplicationAuthorityDenied);
        return Result<void>::Success();
    }

    /** @brief Exact contiguous relation makes sequence zero invalid and avoids independent counters. */
    std::uint64_t NetworkInputHistory::Sequence(const SimulationTick tick) const noexcept {
        return tick - grant_.firstTick + 1;
    }

    /** @brief A live window never has two distinct ticks at the same ring index. */
    std::size_t NetworkInputHistory::Index(const SimulationTick tick) const noexcept {
        return static_cast<std::size_t>(tick % limits_.window);
    }

    /** @copydoc NetworkInputHistory::Record */
    Result<NetworkInputRecordStatus> NetworkInputHistory::Record(const NetworkInputGrant &current, GameplayInputFrame frame) {
        using Outcome = Result<NetworkInputRecordStatus>;
        if (const auto check = Check(current, AutonomousClient); check.HasError())
            return Outcome::Failure(check.ErrorValue());
        if (frame.tick <= produced_ || frame.tick - produced_ != 1)
            return Reject<NetworkInputRecordStatus>(NetworkErrors::MessageDeliveryOutOfOrder);
        if (!Canonicalize(frame))
            return Reject<NetworkInputRecordStatus>(NetworkErrors::MessageEnvelopeInvalid);
        if (produced_ - retired_ == limits_.window) {
            frames_.reset();
            return Outcome::Success(NetworkInputRecordStatus::ResyncRequired);
        }
        frames_[Index(frame.tick)] = frame;
        produced_ = frame.tick;
        return Outcome::Success(NetworkInputRecordStatus::Queued);
    }

    /** @copydoc NetworkInputHistory::EncodeBatch */
    Result<std::size_t> NetworkInputHistory::EncodeBatch(const NetworkInputGrant &current, const SimulationTick firstTick,
                                                         std::span<std::byte> output) const {
        if (const auto check = Check(current, AutonomousClient); check.HasError())
            return Result<std::size_t>::Failure(check.ErrorValue());
        if (firstTick <= retired_)
            return Reject<std::size_t>(NetworkErrors::MessageDeliveryExpired);
        if (firstTick > produced_)
            return Reject<std::size_t>(NetworkErrors::MessageDeliveryOutOfOrder);
        if (output.size() < BatchHeaderBytes + FrameBytes)
            return Reject<std::size_t>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        const auto capacity = (output.size() - BatchHeaderBytes) / FrameBytes;
        const auto count = std::min({limits_.batch, capacity, static_cast<std::size_t>(produced_ - firstTick + 1)});
        const auto size = BatchHeaderBytes + count * FrameBytes;
        WriteHeader(output, grant_, Kind::Batch, firstTick, Sequence(firstTick));
        Put(output, static_cast<std::uint8_t>(count));
        for (std::size_t i = 0; i < count; ++i)
            WriteFrame(output, frames_[Index(firstTick + i)]);
        return Result<std::size_t>::Success(size);
    }

    /** @copydoc NetworkInputHistory::ReceiveBatch */
    Result<std::size_t> NetworkInputHistory::ReceiveBatch(const NetworkInputGrant &current, std::span<const std::byte> payload) {
        if (const auto check = Check(current, AuthorityServer); check.HasError())
            return Result<std::size_t>::Failure(check.ErrorValue());
        if (payload.size() < BatchHeaderBytes)
            return Reject<std::size_t>(NetworkErrors::MessageEnvelopeInvalid);
        SimulationTick first{};
        std::uint64_t sequence{};
        if (!ReadHeader(payload, grant_, Kind::Batch, first, sequence))
            return Reject<std::size_t>(NetworkErrors::ReplicationWorldStale);
        const auto count = Take<std::uint8_t>(payload);
        if (!count || count > limits_.batch || payload.size() != count * FrameBytes || first < grant_.firstTick ||
            sequence != Sequence(first) || std::numeric_limits<SimulationTick>::max() - first < count - 1U)
            return Reject<std::size_t>(NetworkErrors::MessageEnvelopeInvalid);
        const auto last = first + (count - 1U);
        if (last > retired_ && last - retired_ > limits_.window)
            return Reject<std::size_t>(NetworkErrors::MessageDeliveryOutOfOrder);

        return AdmitFrames(first, count, payload);
    }

    /** @brief Stages the entire suffix before exposing any new frame. */
    Result<std::size_t> NetworkInputHistory::AdmitFrames(const SimulationTick first, const std::size_t count,
                                                         std::span<const std::byte> payload) {
        std::array<GameplayInputFrame, MaximumNetworkInputBatch> staged{};
        std::size_t admitted{};
        for (std::size_t i = 0; i < count; ++i) {
            const auto row = payload.first<FrameBytes>();
            GameplayInputFrame frame{first + i};
            if (!ReadFrame(payload, frame))
                return Reject<std::size_t>(NetworkErrors::MessageEnvelopeInvalid);
            if (frame.tick <= retired_)
                continue;
            const auto &slot = frames_[Index(frame.tick)];
            if (!slot.tick)
                staged[admitted++] = frame;
            else if (slot.tick != frame.tick || !MatchesRow(slot, row))
                return Reject<std::size_t>(NetworkErrors::MessageDeliveryDuplicate);
        }
        for (std::size_t i = 0; i < admitted; ++i)
            frames_[Index(staged[i].tick)] = staged[i];
        return Result<std::size_t>::Success(admitted);
    }

    /** @copydoc NetworkInputHistory::Consume */
    Result<NetworkInputDecision> NetworkInputHistory::Consume(const NetworkInputGrant &current, const SimulationTick tick) {
        if (const auto check = Check(current, AuthorityServer); check.HasError())
            return Result<NetworkInputDecision>::Failure(check.ErrorValue());
        if (tick <= retired_ || tick - retired_ != 1)
            return Reject<NetworkInputDecision>(NetworkErrors::MessageDeliveryOutOfOrder);
        auto &slot = frames_[Index(tick)];
        const bool missing = slot.tick != tick;
        const NetworkInputDecision decision{missing ? GameplayInputFrame{tick} : slot, Sequence(tick), missing};
        if (missing)
            lastMissing_ = tick;
        slot = {};
        retired_ = tick;
        return Result<NetworkInputDecision>::Success(decision);
    }

    /** @copydoc NetworkInputHistory::EncodeAcknowledgement */
    Result<std::size_t> NetworkInputHistory::EncodeAcknowledgement(const NetworkInputGrant &current, std::span<std::byte> output) const {
        if (const auto check = Check(current, AuthorityServer); check.HasError())
            return Result<std::size_t>::Failure(check.ErrorValue());
        if (retired_ < grant_.firstTick)
            return Reject<std::size_t>(NetworkErrors::MessageDeliveryOutOfOrder);
        if (output.size() < ReceiptBytes)
            return Reject<std::size_t>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        WriteHeader(output, grant_, Kind::Receipt, retired_, Sequence(retired_));
        Put(output, lastMissing_);
        return Result<std::size_t>::Success(ReceiptBytes);
    }

    /** @copydoc NetworkInputAcknowledgement::AcceptedFor */
    bool NetworkInputAcknowledgement::AcceptedFor(const NetworkInputGrant &grant, const std::uint64_t previousSequence) const noexcept {
        if (origin.ring_.expired() || origin.grant_ != grant || !RoleCurrent(origin.role_, grant.binding))
            return false;
        const auto baseline = grant.firstTick - 1;
        return previousSequence == origin.previousTick_ - baseline && throughTick == origin.throughTick_ &&
               sequence == origin.throughTick_ - baseline && latestMissingTick == origin.latestMissingTick_ &&
               correctionRequired == (origin.latestMissingTick_ > origin.previousTick_);
    }

    /** @copydoc NetworkInputHistory::Acknowledge */
    Result<NetworkInputAcknowledgement> NetworkInputHistory::Acknowledge(const NetworkInputGrant &current,
                                                                         std::span<const std::byte> payload) {
        using Outcome = Result<NetworkInputAcknowledgement>;
        if (const auto check = Check(current, AutonomousClient); check.HasError())
            return Outcome::Failure(check.ErrorValue());
        if (payload.size() != ReceiptBytes)
            return Reject<NetworkInputAcknowledgement>(NetworkErrors::MessageEnvelopeInvalid);

        NetworkInputAcknowledgement ack;
        if (!ReadHeader(payload, grant_, Kind::Receipt, ack.throughTick, ack.sequence))
            return Reject<NetworkInputAcknowledgement>(NetworkErrors::ReplicationWorldStale);
        ack.latestMissingTick = Take<std::uint64_t>(payload);
        if (ack.throughTick < grant_.firstTick || ack.sequence != Sequence(ack.throughTick) || ack.latestMissingTick > ack.throughTick)
            return Reject<NetworkInputAcknowledgement>(NetworkErrors::MessageEnvelopeInvalid);
        if (ack.throughTick > produced_ || ack.throughTick < retired_)
            return Reject<NetworkInputAcknowledgement>(NetworkErrors::MessageDeliveryOutOfOrder);
        if (ack.latestMissingTick != lastMissing_ && ack.latestMissingTick <= retired_)
            return Reject<NetworkInputAcknowledgement>(NetworkErrors::MessageEnvelopeInvalid);
        if (ack.throughTick == retired_)
            return Reject<NetworkInputAcknowledgement>(NetworkErrors::MessageDeliveryDuplicate);

        ack.correctionRequired = ack.latestMissingTick > retired_;
        ack.origin.grant_ = grant_;
        ack.origin.ring_ = frames_;
        ack.origin.role_ = role_;
        ack.origin.previousTick_ = retired_;
        ack.origin.throughTick_ = ack.throughTick;
        ack.origin.latestMissingTick_ = ack.latestMissingTick;
        while (retired_ < ack.throughTick)
            frames_[Index(++retired_)] = {};
        lastMissing_ = ack.latestMissingTick;
        return Outcome::Success(ack);
    }

    /** @copydoc NetworkInputHistory::PredictionPosition */
    Result<NetworkPredictionPosition> NetworkInputHistory::PredictionPosition(const NetworkInputGrant &current,
                                                                              const NetworkInputAcknowledgement *receipt) const {
        using Position = Result<NetworkPredictionPosition>;
        if (const auto check = Check(current, AutonomousClient); check.HasError())
            return Position::Failure(check.ErrorValue());
        if (!role_)
            return Reject<NetworkPredictionPosition>(NetworkErrors::ReplicationAuthorityDenied);
        if (receipt && (receipt->origin.ring_.lock() != frames_ || receipt->throughTick != retired_ ||
                        !receipt->AcceptedFor(current, receipt->origin.previousTick_ - (current.firstTick - 1))))
            return Reject<NetworkPredictionPosition>(NetworkErrors::ReplicationWorldStale);
        NetworkPredictionPosition position;
        position.retired = retired_;
        position.produced = produced_;
        position.ring_ = frames_;
        position.role_ = *role_;
        position.binding_ = grant_.binding;
        return Position::Success(std::move(position));
    }

    /** @copydoc NetworkInputHistory::Shutdown */
    Result<void> NetworkInputHistory::Shutdown() {
        if (std::this_thread::get_id() != owner_)
            return Reject(NetworkErrors::ReplicationRoleWrongThread);
        frames_.reset();
        return Result<void>::Success();
    }
}  // namespace Horo::Network
