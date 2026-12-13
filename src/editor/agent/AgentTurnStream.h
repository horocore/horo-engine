#pragma once

#include "Horo/Agent/ModelProvider.h"
#include "Horo/Foundation/Utf8.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace Horo::Agent::Detail {
    /** @brief Finite limits for one inference response, derived from the enclosing turn budget. */
    struct TurnStreamBudget final {
        std::size_t events{};
        std::size_t bytes{};
        std::size_t calls{};
    };

    /** @brief Why a response cannot be committed to the turn history. */
    enum class TurnStreamFailure {
        Malformed,
        Capacity
    };

    /** @brief Collects bounded model output until an exact terminal event.
     * @details Tool requests stay inert while the provider callback runs. The owner validates and executes them separately.
     */
    class AgentTurnStream final {
    public:
        /** @brief Creates one draft assistant message with the remaining turn budget. */
        AgentTurnStream(const TurnStreamBudget budget, const std::uint32_t maximumOutputTokens) noexcept
            : remaining_(budget), maximumOutputTokens_(maximumOutputTokens) {}

        /** @brief Accepts one ordered typed event. False asks the provider to stop the stream. */
        [[nodiscard]] bool Accept(const ModelEvent &event) {
            if (failure_ || complete_)
                return Reject(TurnStreamFailure::Malformed);
            if (remaining_.events == 0)
                return Reject(TurnStreamFailure::Capacity);
            --remaining_.events;
            switch (event.kind) {
                case ModelEventKind::TextDelta:
                    return AcceptText(event.text);
                case ModelEventKind::ToolIntent:
                    return AcceptIntent(event.tool);
                case ModelEventKind::Usage:
                    if (usage_)
                        return Reject(TurnStreamFailure::Malformed);
                    if (event.usage.outputTokens && *event.usage.outputTokens > maximumOutputTokens_)
                        return Reject(TurnStreamFailure::Capacity);
                    usage_ = event.usage;
                    return true;
                case ModelEventKind::Completed:
                    complete_ = true;
                    return true;
            }
            return Reject(TurnStreamFailure::Malformed);
        }

        /** @brief Returns the first failure, or malformed if the provider omitted its terminal event. */
        [[nodiscard]] std::optional<TurnStreamFailure> Failure() const noexcept {
            if (failure_)
                return failure_;
            return complete_ ? std::nullopt : std::optional{TurnStreamFailure::Malformed};
        }

        /** @brief Reports an explicitly rejected event even if the provider reports cancellation in response. */
        [[nodiscard]] std::optional<TurnStreamFailure> Rejection() const noexcept {
            return failure_;
        }

        /** @brief Reports provider-declared usage, which may be absent. */
        [[nodiscard]] const std::optional<ModelUsage> &Usage() const noexcept {
            return usage_;
        }

        /** @brief Returns the remaining byte, event and intent allowance. */
        [[nodiscard]] TurnStreamBudget Remaining() const noexcept {
            return remaining_;
        }

        /** @brief Transfers the completed draft to the owner for validation and execution. */
        [[nodiscard]] ModelMessage TakeMessage() && {
            return std::move(message_);
        }

    private:
        /** @brief Retains the first reason and stops accepting events. */
        bool Reject(const TurnStreamFailure failure) noexcept {
            if (!failure_)
                failure_ = failure;
            return false;
        }

        /** @brief Counts bytes without overflowing the turn allowance. */
        bool ConsumeBytes(const std::size_t count) noexcept {
            if (count > remaining_.bytes)
                return Reject(TurnStreamFailure::Capacity);
            remaining_.bytes -= count;
            return true;
        }

        /** @brief Checks provider text before it enters previews or a subsequent model request. */
        static bool ValidText(const std::string_view text) noexcept {
            return text.find('\0') == std::string_view::npos && IsValidUtf8ScalarSequence(text);
        }

        /** @brief Checks the byte allowance and validates the delta before retaining it. */
        bool AcceptText(const std::string_view text) {
            if (!ConsumeBytes(text.size()))
                return false;
            if (!ValidText(text))
                return Reject(TurnStreamFailure::Malformed);
            message_.text.append(text);
            return true;
        }

        /** @brief Validates message/call correlation before retaining a bounded intent. */
        bool AcceptIntent(const ModelToolIntent &intent) {
            if (intent.callId.empty() || intent.callId.size() > 256 || intent.name.empty() || intent.name.size() > 256 ||
                intent.argumentsJson.empty())
                return Reject(TurnStreamFailure::Malformed);
            if (std::ranges::any_of(message_.toolIntents, [&](const ModelToolIntent &previous) {
                return previous.callId == intent.callId;
            }))
                return Reject(TurnStreamFailure::Malformed);
            if (remaining_.calls == 0 || intent.argumentsJson.size() > ModelToolIntent::MaximumArgumentBytes)
                return Reject(TurnStreamFailure::Capacity);
            if (!ConsumeBytes(intent.callId.size()) || !ConsumeBytes(intent.name.size()) || !ConsumeBytes(intent.argumentsJson.size()))
                return false;
            if (!ValidText(intent.callId) || !ValidText(intent.name) || !ValidText(intent.argumentsJson))
                return Reject(TurnStreamFailure::Malformed);
            --remaining_.calls;
            message_.toolIntents.push_back(intent);
            return true;
        }

        TurnStreamBudget remaining_;
        std::uint32_t maximumOutputTokens_;
        ModelMessage message_{.role = ModelRole::Assistant};
        std::optional<ModelUsage> usage_;
        std::optional<TurnStreamFailure> failure_;
        bool complete_{};
    };
}  // namespace Horo::Agent::Detail
