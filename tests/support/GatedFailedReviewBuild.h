#pragma once

/** @file GatedFailedReviewBuild.h @brief Bounded native-process fixture for saved source validation. */

#include "Horo/Platform/ExternalProcess.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace Horo::TestSupport {
    /** @brief Holds one approved native invocation until the test owner stages its source edit. */
    class GatedFailedReviewBuild final : public IExternalProcessRunner {
    public:
        Result<ExternalProcessResult> Run(const ExternalProcessRequest &, const CancellationToken &cancellation) override {
            std::unique_lock lock{mutex_};
            cancellation_ = cancellation;
            ++calls_;
            changed_.notify_all();
            if (!changed_.wait_for(lock, std::chrono::seconds{10}, [this] {
                return released_;
            }))
                return Result<ExternalProcessResult>::Success({ProcessTerminationReason::TimedOut, 1});
            if (cancellation.IsCancellationRequested())
                return Result<ExternalProcessResult>::Success({ProcessTerminationReason::Cancelled, 1, ProcessStopCause::Cancellation});
            return Result<ExternalProcessResult>::Success({ProcessTerminationReason::Exited, 1});
        }

        [[nodiscard]] bool WaitForInvocation() {
            std::unique_lock lock{mutex_};
            return changed_.wait_for(lock, std::chrono::seconds{10}, [this] {
                return calls_ != 0;
            });
        }

        void Release() {
            {
                std::scoped_lock lock{mutex_};
                released_ = true;
            }
            changed_.notify_all();
        }

        [[nodiscard]] unsigned Calls() const {
            std::scoped_lock lock{mutex_};
            return calls_;
        }

        [[nodiscard]] bool CancellationRequested() const {
            std::scoped_lock lock{mutex_};
            return cancellation_.IsCancellationRequested();
        }

    private:
        mutable std::mutex mutex_;
        std::condition_variable changed_;
        CancellationToken cancellation_;
        unsigned calls_{};
        bool released_{};
    };
}  // namespace Horo::TestSupport
