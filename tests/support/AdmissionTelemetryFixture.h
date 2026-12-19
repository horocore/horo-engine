#pragma once

#include "Horo/Foundation/Telemetry/Telemetry.h"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace Horo::Tests {
    /** @brief Parks the dispatcher outside its ingestion lock for deterministic admission and queue capacity checks. */
    class AdmissionSink final : public Telemetry::ISink {
    public:
        explicit AdmissionSink(std::shared_ptr<Telemetry::ISink> downstream) : downstream_(std::move(downstream)) {}

        void Export(const Telemetry::Record &record, const Telemetry::InstrumentDescriptor *descriptor) override {
            if (downstream_)
                return downstream_->Export(record, descriptor);
            std::lock_guard lock(mutex_);
            records_.push_back(record);
        }

        void Flush() override {
            std::unique_lock lock(mutex_);
            paused_ = true;
            changed_.notify_all();
            if (!changed_.wait_for(lock, std::chrono::seconds{10}, [this] {
                return released_;
            }))
                pauseExpired_ = true;
            lock.unlock();
            if (downstream_)
                downstream_->Flush();
        }

        /** @brief Waits for actual dispatcher entry, not an assumed scheduling delay. */
        [[nodiscard]] bool WaitUntilPaused() {
            std::unique_lock lock(mutex_);
            return changed_.wait_for(lock, std::chrono::seconds{5}, [this] {
                return paused_;
            }) && !pauseExpired_;
        }

        /** @brief Releases all current/future sink flush calls before bounded telemetry shutdown. */
        [[nodiscard]] bool Release() {
            std::lock_guard lock(mutex_);
            released_ = true;
            changed_.notify_all();
            return !pauseExpired_;
        }

        [[nodiscard]] std::vector<Telemetry::Record> Records() const {
            std::lock_guard lock(mutex_);
            return records_;
        }

    private:
        const std::shared_ptr<Telemetry::ISink> downstream_;
        mutable std::mutex mutex_;
        std::condition_variable changed_;
        bool paused_{};
        bool released_{};
        bool pauseExpired_{};
        std::vector<Telemetry::Record> records_;
    };

    /** @brief Owns the dispatcher pause and releases it even when a REQUIRE unwinds the test. */
    class AdmissionTelemetryFixture final {
    public:
        explicit AdmissionTelemetryFixture(std::shared_ptr<Telemetry::ISink> downstream = {})
            : sink_(std::make_shared<AdmissionSink>(std::move(downstream))) {
            static_cast<void>(Telemetry::Runtime::Shutdown());
        }

        AdmissionTelemetryFixture(const AdmissionTelemetryFixture &) = delete;
        AdmissionTelemetryFixture &operator=(const AdmissionTelemetryFixture &) = delete;
        AdmissionTelemetryFixture(AdmissionTelemetryFixture &&) = delete;
        AdmissionTelemetryFixture &operator=(AdmissionTelemetryFixture &&) = delete;

        ~AdmissionTelemetryFixture() {
            static_cast<void>(sink_->Release());
            static_cast<void>(Telemetry::Runtime::Shutdown());
        }

        /** @brief Starts the explicitly owned runtime and waits for its queue-lock-free dispatch boundary. */
        [[nodiscard]] bool Start(Telemetry::Configuration configuration = {}) const {
            configuration.sinkFlushInterval = std::chrono::milliseconds{1};
            return Telemetry::Runtime::Initialize(configuration, sink_) && sink_->WaitUntilPaused();
        }

        /** @brief Resumes delivery and waits for all accepted records before inspection. */
        [[nodiscard]] bool Drain() const {
            const bool pauseHeld = sink_->Release();
            return Telemetry::Runtime::Flush() && pauseHeld;
        }

        [[nodiscard]] std::vector<Telemetry::Record> Records() const {
            return sink_->Records();
        }

    private:
        const std::shared_ptr<AdmissionSink> sink_;
    };
}  // namespace Horo::Tests
