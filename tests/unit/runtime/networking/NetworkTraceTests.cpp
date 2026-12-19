#include "AllocationProbe.h"
#include "Horo/Network/NetworkTrace.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <thread>

namespace Horo::Network {
    using Telemetry::SpanStatus;

    TEST_CASE("Network trace measurements allocate nothing after opt-in setup", "[network][trace]") {
        NetworkTrace trace;
        const auto connection = ConnectionHandle::Create(7, 3).Value();
        std::array<NetworkTraceRecord, 2> rows{};
        bool complete = true;
        std::size_t allocations{};
        {
            Tests::AllocationProbe::ScopedMeasurement measured;
            for (std::uint64_t tick = 1; tick <= 512; ++tick) {
                NetworkTraceScope disabled{{}, NetworkTraceStage::Decode};
                complete &= !disabled.Finish(SpanStatus::Succeeded);
                NetworkTraceScope capture{trace.Begin(connection, tick), NetworkTraceStage::Capture};
                NetworkTraceScope encode{capture.Context(), NetworkTraceStage::Encode};
                complete &= encode.Finish(SpanStatus::Succeeded);
                complete &= capture.Finish(SpanStatus::Succeeded);
                complete &= trace.Drain(rows).copied == 2;
            }
            allocations = measured.Snapshot().requests;
        }
        CHECK(complete);
        CHECK(allocations == 0);
    }

    TEST_CASE("Network trace ignores disabled, malformed and retired contexts", "[network][trace]") {
        NetworkTraceContext saved;
        const auto connection = ConnectionHandle::Create(7, 3).Value();
        CHECK_FALSE(saved.Active());
        NetworkTraceScope disabled{saved, NetworkTraceStage::Decode};
        CHECK_FALSE(disabled.Finish(SpanStatus::Succeeded));
        {
            NetworkTrace trace;
            CHECK_FALSE(trace.Begin({}, 9).Active());
            CHECK_FALSE(trace.Begin(connection, 0).Active());
            saved = trace.Begin(connection, 9);
            REQUIRE(saved.Active());
            NetworkTraceScope invalid{saved, static_cast<NetworkTraceStage>(255)};
            CHECK_FALSE(invalid.Context().Active());
            CHECK_FALSE(invalid.Finish(SpanStatus::Succeeded));
            NetworkTraceScope span{saved, NetworkTraceStage::Capture};
            CHECK_FALSE(span.Finish(SpanStatus::Unset));
            CHECK_FALSE(span.Finish(static_cast<SpanStatus>(255)));
            REQUIRE(span.Finish(SpanStatus::Failed));
            CHECK_FALSE(span.Finish(SpanStatus::Succeeded));
            std::array<NetworkTraceRecord, 2> rows{};
            REQUIRE(trace.Drain(rows).copied == 1);
            CHECK(rows.front().status == SpanStatus::Failed);
        }
        CHECK_FALSE(saved.Active());
        NetworkTraceScope late{saved, NetworkTraceStage::Decode};
        CHECK_FALSE(late.Finish(SpanStatus::Succeeded));
    }

    TEST_CASE("Network trace retains bounded FIFO evidence across saturation and partial drain", "[network][trace]") {
        NetworkTrace trace;
        const auto connection = ConnectionHandle::Create(7, 3).Value();
        for (std::size_t tick = 1; tick <= NetworkTraceCapacity + 2; ++tick) {
            NetworkTraceScope span{trace.Begin(connection, tick), NetworkTraceStage::Schedule};
            REQUIRE(span.Finish(SpanStatus::Succeeded) == (tick <= NetworkTraceCapacity));
        }
        std::array<NetworkTraceRecord, NetworkTraceCapacity> rows{};
        const auto first = trace.Drain(std::span{rows}.first(1));
        REQUIRE(first.copied == 1);
        CHECK(first.dropped == 2);
        CHECK(rows.front().tick == 1);
        {
            NetworkTraceScope abandoned{trace.Begin(connection, 999), NetworkTraceStage::Encode};
        }
        trace.Close();
        trace.Close();
        CHECK_FALSE(trace.Begin(connection, 42).Active());
        const auto rest = trace.Drain(rows);
        REQUIRE(rest.copied == rows.size());
        CHECK(rest.dropped == 0);
        CHECK(rows.front().tick == 2);
        CHECK(rows.back().tick == 999);
        CHECK(rows.back().status == SpanStatus::Cancelled);
        CHECK(trace.Drain(rows).copied == 0);
    }

    TEST_CASE("Network trace workers inherit cancellation and cannot publish after close", "[network][trace]") {
        NetworkTrace trace;
        CancellationSource stop;
        const auto connection = ConnectionHandle::Create(4, 2).Value();
        const auto root = trace.Begin(connection, 81, stop.Token());
        NetworkTraceScope parent{root, NetworkTraceStage::Session};
        const auto job = parent.Context();
        bool published{};
        std::jthread worker([&] {
            NetworkTraceScope work{job, NetworkTraceStage::Replay};
            stop.RequestCancellation();
            published = work.Finish(SpanStatus::Succeeded);
        });
        worker.join();
        REQUIRE(published);
        REQUIRE(parent.Finish(SpanStatus::Failed));
        CHECK_FALSE(job.Active());
        CHECK_FALSE(trace.Begin(connection, 82, stop.Token()).Active());
        std::array<NetworkTraceRecord, 3> rows{};
        REQUIRE(trace.Drain(rows).copied == 2);
        CHECK(rows[0].parent == rows[1].operation);
        CHECK(rows[1].parent == 0);
        CHECK(rows[0].correlation == rows[1].correlation);
        CHECK(rows[0].status == SpanStatus::Cancelled);
        CHECK(rows[1].status == SpanStatus::Cancelled);

        NetworkTraceScope closing{trace.Begin(connection, 82), NetworkTraceStage::Apply};
        std::jthread closer([&] {
            trace.Close();
        });
        closer.join();
        CHECK_FALSE(closing.Finish(SpanStatus::Succeeded));
        CHECK(trace.Drain(rows).copied == 0);
    }
}  // namespace Horo::Network
