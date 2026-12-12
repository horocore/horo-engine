#include "Horo/AI/AIErrors.h"
#include "Horo/AI/BlackboardInstance.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::AI {
    /** @copydoc BlackboardInstance::CreateFromCanonical */
    Result<std::unique_ptr<BlackboardInstance>> BlackboardInstance::CreateFromCanonical(const BlackboardInstanceBinding &binding,
                                                                                        std::shared_ptr<const BlackboardSchema> schema,
                                                                                        const BlackboardCanonicalState &state) {
        if (!schema || !binding.IsValid() || binding.schema != schema->Identity() || binding.schemaVersion != schema->Version())
            return Result<std::unique_ptr<BlackboardInstance>>::Failure(MakeError(AIErrors::BlackboardInstanceInvalid));
        if (const auto valid = ValidateCanonicalBlackboard(state, *schema); valid.HasError())
            return Result<std::unique_ptr<BlackboardInstance>>::Failure(valid.ErrorValue());
        try {
            std::vector<std::optional<BlackboardValue>> values;
            values.reserve(state.entries.size());
            for (const auto &entry : state.entries)
                values.push_back(entry.value);
            auto scratch = values;
            auto generation = std::make_shared<std::atomic_bool>(true);
            const ConstructionKey key;
            return Result<std::unique_ptr<BlackboardInstance>>::Success(
                std::make_unique<BlackboardInstance>(key, binding, std::move(schema), std::move(values), std::move(scratch),
                                                     std::move(generation)));
        } catch (const std::bad_alloc &) {
            return Result<std::unique_ptr<BlackboardInstance>>::Failure(MakeError(AIErrors::BlackboardStorageUnavailable));
        }
    }

    /** @copydoc BlackboardInstance::CaptureCanonical */
    Result<BlackboardCanonicalState> BlackboardInstance::CaptureCanonical() const {
        return CaptureCanonicalWithoutProjection({}, nullptr);
    }

    /** @copydoc BlackboardInstance::CaptureCanonicalWithoutProjection */
    Result<BlackboardCanonicalState> BlackboardInstance::CaptureCanonicalWithoutProjection(
        const std::span<const BlackboardKeyId> projectionKeys, const BlackboardValueAuthorization *const projectionAuthorization) const {
        if (!active_)
            return Result<BlackboardCanonicalState>::Failure(MakeError(AIErrors::BlackboardInstanceStale));
        const auto keys = schema_->Keys();
        for (std::size_t index = 0; index < authorizations_.size(); ++index) {
            const auto &authorization = authorizations_[index];
            if (authorization && (authorization.get() != projectionAuthorization ||
                                  std::ranges::find(projectionKeys, keys[index].key) == projectionKeys.end()))
                return Result<BlackboardCanonicalState>::Failure(MakeError(AIErrors::BlackboardInstanceStale,
                                                                           "Canonical capture cannot persist read-authorized derived "
                                                                           "values. Reset only the derived keys to schema defaults "
                                                                           "with lease-free writes at BlackboardSync, preserving unrelated "
                                                                           "values; recompute derived perception after restore."));
        }
        try {
            BlackboardCanonicalState state{.schema = schema_->Identity(), .schemaVersion = schema_->Version()};
            state.entries.reserve(values_.size());
            for (std::size_t index = 0; index < values_.size(); ++index)
                state.entries.emplace_back(keys[index].key, authorizations_[index] ? keys[index].defaultValue : values_[index]);
            return Result<BlackboardCanonicalState>::Success(std::move(state));
        } catch (const std::bad_alloc &) {
            return Result<BlackboardCanonicalState>::Failure(MakeError(AIErrors::BlackboardStorageUnavailable));
        }
    }
}  // namespace Horo::AI
