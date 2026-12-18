#include "../../support/AdmissionTelemetryFixture.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Logging/LogContext.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <string_view>

using namespace Horo;

TEST_CASE("Overload counters and structured diagnostic events preserve submitter correlation", "[foundation][jobs][admission]") {
    Tests::AdmissionTelemetryFixture telemetry;
    REQUIRE(telemetry.Start());
    JobSystemConfig config{.workerCount = 0, .maxQueuedJobs = 0};
    config.priorityQueues[2].overloadPolicy = JobOverloadPolicy::Shed;
    JobSystem jobs{config};
    {
        const Log::LogContext context{"correlation.id", "admission-test"};
        const auto noOpJob = [](const CancellationToken &) {
            // Deliberately inert: both submissions must be rejected before callback execution.
        };
        REQUIRE(jobs.Submit({.priority = JobPriority::Background}, noOpJob).HasError());
        REQUIRE(jobs.Submit({.priority = JobPriority::Background, .requirement = JobRequirement::Optional}, noOpJob).HasError());
    }
    REQUIRE(telemetry.Drain());
    const auto records = telemetry.Records();
    REQUIRE(records.size() == 2);
    const std::array<std::string_view, 2> outcomes{"job.queue_full", "job.queue_shed"};
    for (std::size_t index = 0; index < records.size(); ++index) {
        const auto *event = std::get_if<Telemetry::DiagnosticEvent>(&records[index].payload);
        REQUIRE(event != nullptr);
        CHECK(event->name == "job.queue_overload");
        REQUIRE(event->fields.size() == 4);
        CHECK(std::get<std::uint64_t>(event->fields[0].value) == 2);
        CHECK(std::get<std::string>(event->fields[3].value) == outcomes[index]);
        REQUIRE(records[index].context.Fields().size() == 1);
        CHECK(records[index].context.Fields()[0] == Log::MdcField{"correlation.id", "admission-test"});
    }
    CHECK(jobs.AdmissionSnapshot().rejected[2] == 2);
    CHECK(jobs.AdmissionSnapshot().shed[2] == 1);
}
