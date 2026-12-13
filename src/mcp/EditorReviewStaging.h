#pragma once

#include "EditorInspectionCommandEndpoint.h"
#include "Horo/Mcp/McpAuthorization.h"
#include "Horo/Mcp/McpErrors.h"
#include "Horo/Mcp/McpSession.h"

#include <memory>
#include <utility>

namespace Horo::Editor {
    /** @brief Withdraws a retained review if its synchronous staging call fails, expires or throws. */
    class EditorReviewStaging final {
    public:
        explicit EditorReviewStaging(const Mcp::McpRequestContext &request) : request_(request), staging_(request.cancellation) {}

        EditorReviewStaging(const EditorReviewStaging &) = delete;
        EditorReviewStaging &operator=(const EditorReviewStaging &) = delete;

        ~EditorReviewStaging() {
            if (!published_)
                staging_.RequestCancellation();
        }

        /** @brief Only the live workspace and principal may retain the review beyond request completion. */
        [[nodiscard]] auto Approval(std::weak_ptr<const EditorInspectionCommandEndpoint> owner) const {
            return [owner = std::move(owner), principal = std::weak_ptr<const Mcp::McpAuthority>{request_.authority},
                    cancellation = staging_.Token()] {
                const auto current = principal.lock();
                const auto workspace = owner.lock();
                return !cancellation.IsCancellationRequested() && workspace && !workspace->lifetime.IsCancellationRequested() && current &&
                       !current->IsStopRequested();
            };
        }

        /** @brief Check the request deadline one last time before handing the ID to the caller. */
        [[nodiscard]] Result<nlohmann::json> Publish(const EditorInspectionCommandEndpoint &endpoint, const Result<std::uint64_t> &review) {
            using Output = Result<nlohmann::json>;
            if (review.HasError())
                return Output::Failure(review.ErrorValue());
            if (endpoint.lifetime.IsCancellationRequested())
                return Output::Failure(MakeError(Mcp::McpErrors::OwnerUnavailable));
            if (request_.IsStopRequested())
                return Output::Failure(MakeError(Mcp::McpErrors::RequestCancelled));
            auto result = Output::Success({{"reviewId", std::to_string(review.Value())}});
            published_ = true;
            return result;
        }

    private:
        const Mcp::McpRequestContext &request_;
        CancellationSource staging_;
        bool published_{};
    };
}  // namespace Horo::Editor
