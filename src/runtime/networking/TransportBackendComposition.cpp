#include "Horo/Network/TransportBackendComposition.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Network {
    using enum TransportBackendCompositionState;

    namespace {
        template <typename T> [[nodiscard]] Result<T> Failure(const ErrorCodeDescriptor &descriptor) {
            return Result<T>::Failure(MakeError(descriptor));
        }
    }  // namespace

    /** @copydoc TransportBackendId::IsValid */
    bool TransportBackendId::IsValid() const noexcept {
        if (value.empty() || value.size() > 64)
            return false;
        return std::ranges::all_of(value, [](const unsigned char character) {
            return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '.' ||
                   character == '-' || character == '_';
        });
    }

    /** @copydoc TransportBackendComposition::~TransportBackendComposition */
    TransportBackendComposition::~TransportBackendComposition() noexcept {
        Shutdown();
    }

    /** @copydoc TransportBackendComposition::Register */
    Result<void> TransportBackendComposition::Register(TransportBackendDescriptor descriptor) {
        if (state_ == Closed)
            return Failure<void>(NetworkErrors::TransportBackendShuttingDown);
        if (state_ == Cancelling)
            return Failure<void>(NetworkErrors::TransportBackendCancelled);
        if (state_ != Configuring)
            return Failure<void>(NetworkErrors::TransportBackendConflict);
        if (!descriptor.id.IsValid() || !ValidateTransportCapabilities(descriptor.capabilities) || !descriptor.factory)
            return Failure<void>(NetworkErrors::TransportBackendInvalid);
        if (std::ranges::any_of(descriptors_, [&descriptor](const auto &entry) {
            return entry.id == descriptor.id;
        }))
            return Failure<void>(NetworkErrors::TransportBackendConflict);
        if (descriptors_.size() >= MaximumBackends)
            return Failure<void>(NetworkErrors::TransportBackendCapacityExceeded);
        descriptors_.push_back(std::move(descriptor));
        return Result<void>::Success();
    }

    /** @copydoc TransportBackendComposition::Seal */
    Result<void> TransportBackendComposition::Seal() noexcept {
        if (state_ == Closed)
            return Failure<void>(NetworkErrors::TransportBackendShuttingDown);
        if (state_ == Cancelling)
            return Failure<void>(NetworkErrors::TransportBackendCancelled);
        if (state_ == Configuring)
            state_ = Sealed;
        return Result<void>::Success();
    }

    /** @copydoc TransportBackendComposition::Select */
    Result<void> TransportBackendComposition::Select(const TransportBackendId &id) {
        if (state_ == Closed)
            return Failure<void>(NetworkErrors::TransportBackendShuttingDown);
        if (state_ == Cancelling)
            return Failure<void>(NetworkErrors::TransportBackendCancelled);
        if (!id.IsValid() || state_ == Configuring)
            return Failure<void>(NetworkErrors::TransportBackendInvalid);
        if (state_ == Active || state_ == Selected)
            return selected_ == id ? Result<void>::Success() : Failure<void>(NetworkErrors::TransportBackendConflict);
        const auto found = std::ranges::find_if(descriptors_, [&id](const auto &entry) {
            return entry.id == id;
        });
        if (found == descriptors_.end())
            return Failure<void>(NetworkErrors::TransportBackendUnavailable);
        if (!found->hostSupported)
            return Failure<void>(NetworkErrors::TransportBackendUnsupported);
        if (!found->configured)
            return Failure<void>(NetworkErrors::TransportBackendNotConfigured);
        selected_ = id;
        state_ = Selected;
        return Result<void>::Success();
    }

    /** @copydoc TransportBackendComposition::Activate */
    Result<void> TransportBackendComposition::Activate() {
        if (state_ == Closed)
            return Failure<void>(NetworkErrors::TransportBackendShuttingDown);
        if (state_ == Cancelling)
            return Failure<void>(NetworkErrors::TransportBackendCancelled);
        if (state_ == Active)
            return Result<void>::Success();
        if (activating_)
            return Failure<void>(NetworkErrors::TransportBackendConflict);
        if (state_ != Selected || !selected_.has_value())
            return Failure<void>(NetworkErrors::TransportBackendInvalid);
        const auto found = std::ranges::find_if(descriptors_, [this](const auto &entry) {
            return entry.id == *selected_;
        });
        if (found == descriptors_.end())
            return Failure<void>(NetworkErrors::TransportBackendUnavailable);
        Result<TransportBackendInstance> created = [this, &found]() {
            activating_ = true;
            try {
                auto result = found->factory();
                activating_ = false;
                return result;
            } catch (...) {  // NOSONAR: host/extension factories may throw non-standard types; keep this boundary fail-closed.
                activating_ = false;
                return Failure<TransportBackendInstance>(NetworkErrors::TransportBackendFactoryFailed);
            }
        }();
        if (state_ == Cancelling || state_ == Closed) {
            if (created.HasValue() && created.Value()) {
                auto late = std::move(created).Value();
                late->RequestCancellation();
                late->Shutdown();
            }
            return Failure<void>(state_ == Closed ? NetworkErrors::TransportBackendShuttingDown : NetworkErrors::TransportBackendCancelled);
        }
        if (created.HasError())
            return Result<void>::Failure(created.ErrorValue());
        if (!created.Value())
            return Failure<void>(NetworkErrors::TransportBackendFactoryFailed);
        active_ = std::move(created).Value();
        state_ = Active;
        return Result<void>::Success();
    }

    /** @copydoc TransportBackendComposition::Status */
    Result<TransportBackendStatus> TransportBackendComposition::Status(const TransportBackendId &id) const {
        if (!id.IsValid())
            return Failure<TransportBackendStatus>(NetworkErrors::TransportBackendInvalid);
        const auto found = std::ranges::find_if(descriptors_, [&id](const auto &entry) {
            return entry.id == id;
        });
        if (found == descriptors_.end())
            return Result<TransportBackendStatus>::Success({});
        const bool selected = selected_ == id;
        return Result<TransportBackendStatus>::Success(
            {true, found->hostSupported, found->configured, selected, selected && state_ == Active});
    }

    /** @copydoc TransportBackendComposition::Evidence */
    Result<TransportBackendEvidence> TransportBackendComposition::Evidence(const TransportBackendId &id) const {
        const auto status = Status(id);
        if (status.HasError())
            return Result<TransportBackendEvidence>::Failure(status.ErrorValue());
        TransportBackendEvidence evidence{};
        evidence.status = status.Value();
        if (evidence.status.installed) {
            const auto found = std::ranges::find_if(descriptors_, [&id](const auto &entry) {
                return entry.id == id;
            });
            evidence.capabilities = found->capabilities;
        }
        return Result<TransportBackendEvidence>::Success(evidence);
    }

    /** @copydoc TransportBackendComposition::InstalledIds */
    std::vector<TransportBackendId> TransportBackendComposition::InstalledIds() const {
        std::vector<TransportBackendId> ids;
        ids.reserve(descriptors_.size());
        for (const auto &entry : descriptors_)
            ids.push_back(entry.id);
        return ids;
    }

    /** @copydoc TransportBackendComposition::BeginCancellation */
    void TransportBackendComposition::BeginCancellation() noexcept {
        if (state_ == Cancelling || state_ == Closed)
            return;
        state_ = Cancelling;
        // A nested Shutdown can close admission immediately, but the callback must retain its instance until it returns.
        if (auto instance = std::move(active_)) {
            instance->RequestCancellation();
            if (state_ == Closed)
                instance->Shutdown();
            else
                active_ = std::move(instance);
        }
    }

    /** @copydoc TransportBackendComposition::Shutdown */
    void TransportBackendComposition::Shutdown() noexcept {
        if (state_ == Closed)
            return;
        BeginCancellation();
        if (auto instance = std::move(active_))
            instance->Shutdown();
        selected_.reset();
        state_ = Closed;
    }
}  // namespace Horo::Network
