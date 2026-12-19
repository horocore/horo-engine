#include "Horo/Network/ServerHistoricalQuery.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <new>
#include <type_traits>

namespace Horo::Network {
    namespace {
        using QueryOwner = std::unique_ptr<ServerHistoricalQuery>;

        /** @brief Keeps field contents out of permission and expiry diagnostics. */
        template <class T = void> Result<T> Reject(const ErrorCodeDescriptor &code) {
            return Result<T>::Failure(MakeError(code));
        }

        /** @brief Admit only the canonical server occurrence and schema authorized by the current role binding. */
        bool Matches(const ReplicationCapturedState &state, const ReplicationRoleBinding &binding, Input::SimulationTick tick) {
            const auto &world = state.World().Descriptor();
            const auto &entry = state.Object();
            return state.SimulationTick() == tick && world.role == ReplicationExecutionRole::AuthorityServer &&
                   world.session == binding.session && entry.object == binding.object && entry.provenance.schema == binding.schema &&
                   entry.provenance.schemaVersion == binding.schemaVersion;
        }

        /** @brief Copy a fixed-size field without retaining a capture slot or invoking an owner adapter. */
        Result<HistoricalScalar> CopyField(const ReplicationCapturedState &state, const FieldId field) {
            const auto fields = state.Fields();
            const auto it = std::ranges::lower_bound(fields, field, {}, &ReplicationCapturedField::field);
            if (it == fields.end() || it->field != field)
                return Reject<HistoricalScalar>(NetworkErrors::ReplicationDescriptorInvalid);
            return std::visit([]<class T>(const T &value) {
                if constexpr (std::is_constructible_v<HistoricalScalar, T>)
                    return Result<HistoricalScalar>::Success(value);
                else
                    return Reject<HistoricalScalar>(NetworkErrors::ReplicationSerializerValueInvalid);
            }, it->value);
        }
    }  // namespace

    /** @brief Reserve all history storage at opt-in. */
    ServerHistoricalQuery::ServerHistoricalQuery(const NetworkInputHistory &input, const FieldId field, const std::size_t window)
        : ring_(input.frames_), field_(field), samples_(window) {}

    /** @copydoc ServerHistoricalQuery::Create */
    Result<QueryOwner> ServerHistoricalQuery::Create(const NetworkInputHistory &input, const NetworkInputGrant &current,
                                                     const FieldId field, const std::size_t window) {
        if (const auto check = input.Check(current, ReplicationExecutionRole::AuthorityServer); check.HasError())
            return Result<QueryOwner>::Failure(check.ErrorValue());
        if (!input.role_)
            return Reject<QueryOwner>(NetworkErrors::ReplicationAuthorityDenied);
        if (!field.IsValid())
            return Reject<QueryOwner>(NetworkErrors::ReplicationDescriptorInvalid);
        if (window < 2 || window > input.limits_.window)
            return Reject<QueryOwner>(NetworkErrors::TransportBudgetInvalid);
        try {
            return Result<QueryOwner>::Success(QueryOwner{new ServerHistoricalQuery(input, field, window)});
        } catch (const std::bad_alloc &) {
            return Reject<QueryOwner>(NetworkErrors::ReplicationCapacityExceeded);
        }
    }

    /** @brief Reject ledger replacement even when all externally supplied grant fields compare equal. */
    Result<void> ServerHistoricalQuery::Check(const NetworkInputHistory &input, const NetworkInputGrant &current) const {
        if (const auto check = input.Check(current, ReplicationExecutionRole::AuthorityServer); check.HasError())
            return check;
        if (ring_.lock() != input.frames_)
            return Reject(NetworkErrors::ReplicationWorldStale);
        if (input.retired_ < current.firstTick)
            return Reject(NetworkErrors::MessageDeliveryOutOfOrder);
        if (source_) {
            const auto latest = latest_.lock();
            if (!latest || !latest->IsCurrent())
                return Reject(NetworkErrors::ReplicationWorldStale);
        }
        return Result<void>::Success();
    }

    /** @copydoc ServerHistoricalQuery::Retain */
    Result<void> ServerHistoricalQuery::Retain(const NetworkInputHistory &input, const NetworkInputGrant &current,
                                               const ReplicationStateCapture &capture) {
        if (const auto check = Check(input, current); check.HasError())
            return check;
        const auto now = input.retired_;
        if (now <= retained_)
            return Reject(NetworkErrors::MessageDeliveryOutOfOrder);
        if (source_ && source_ != &capture)
            return Reject(NetworkErrors::ReplicationWorldStale);
        const auto state = capture.Latest(current.binding.object);
        if (state.HasError())
            return Result<void>::Failure(state.ErrorValue());
        if (!Matches(*state.Value(), current.binding, now))
            return Reject(NetworkErrors::ReplicationWorldStale);
        const auto value = CopyField(*state.Value(), field_);
        if (value.HasError())
            return Result<void>::Failure(value.ErrorValue());
        samples_[now % samples_.size()] = {now, value.Value()};
        latest_ = state.Value();
        source_ = &capture;
        retained_ = now;
        return Result<void>::Success();
    }

    /** @copydoc ServerHistoricalQuery::Read */
    Result<HistoricalScalar> ServerHistoricalQuery::Read(const NetworkInputHistory &input, const NetworkInputGrant &current,
                                                         const Input::SimulationTick tick) const {
        if (const auto check = Check(input, current); check.HasError())
            return Result<HistoricalScalar>::Failure(check.ErrorValue());
        if (input.lastMissing_ == input.retired_)
            return Reject<HistoricalScalar>(NetworkErrors::ReplicationAuthorityDenied);
        if (input.retired_ != retained_ || tick >= retained_)
            return Reject<HistoricalScalar>(NetworkErrors::MessageDeliveryOutOfOrder);
        const auto &sample = samples_[tick % samples_.size()];
        if (tick < current.firstTick || retained_ - tick >= samples_.size() || sample.tick != tick)
            return Reject<HistoricalScalar>(NetworkErrors::MessageDeliveryExpired);
        return Result<HistoricalScalar>::Success(sample.value);
    }
}  // namespace Horo::Network
