#pragma once

/** @file McpAuditLog.h @brief Shared audit fixture for controller and editor integration tests. */

#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Logging/StructuredLogStore.h"
#include "OwnedTestDirectory.h"

#include <chrono>
#include <memory>
#include <semaphore>
#include <thread>
#include <utility>

#if HORO_ENABLE_TELEMETRY
namespace Horo::Tests {
    /** @brief Holds the consumer outside the queue lock while the fixture submits audit events. */
    class AuditDispatchGate final : public Telemetry::ISink {
    public:
        void Export(const Telemetry::Record &record, const Telemetry::InstrumentDescriptor *) override {
            if (record.subsystem == "fixture.mcp_audit") {
                entered.release();
                resume.acquire();
            }
        }

        void Flush() override {}

        std::binary_semaphore entered{0};
        std::binary_semaphore resume{0};
    };

    /** @brief Own the logger until the last audit producer has stopped. */
    struct McpAuditLog final {
        Horo::Tests::OwnedTestDirectory directory{"horo-mcp-audit"};
        std::shared_ptr<AuditDispatchGate> gate{std::make_shared<AuditDispatchGate>()};
        std::shared_ptr<Log::StructuredLogStore> presentation{std::make_shared<Log::StructuredLogStore>(32)};
        bool held{};

        McpAuditLog() {
            REQUIRE(Log::Logger::Init(Log::LoggerConfiguration{.logDirectory = directory.Path(),
                                                               .baseName = "mcp-test",
                                                               .queueCapacity = 64,
                                                               .additionalSinks = {gate},
                                                               .writeSessionMarkers = false,
                                                               .echoToStderr = false}));
            Log::Logger::SetStructuredLogStore(presentation);
        }

        ~McpAuditLog() {
            Release();
            Log::Logger::Shutdown();
            Log::Logger::SetStructuredLogStore(nullptr);
        }

        /** @brief Pause the sink to prevent queue contention during a bounded command sequence. */
        void Hold() {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
            do {
                held = Telemetry::Runtime::EmitEvent("fixture.mcp_audit", "hold", Log::Level::Info, "Hold dispatcher for audit fixture");
                if (!held)
                    std::this_thread::yield();
            } while (!held && std::chrono::steady_clock::now() < deadline);
            REQUIRE(held);
            REQUIRE(gate->entered.try_acquire_until(deadline));
        }

        void Release() {
            if (std::exchange(held, false))
                gate->resume.release();
        }

        /** @brief Resume delivery and wait for every accepted record before inspecting the log. */
        void Drain() {
            Release();
            REQUIRE(Log::Logger::Flush());
        }
    };
}  // namespace Horo::Tests
#endif
