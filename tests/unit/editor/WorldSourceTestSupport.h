#pragma once

#include "Horo/Editor/WorldSourceEdit.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>

namespace Horo::Editor::WorldSourceTestSupport {
    inline PartitionedWorldSource Source(const std::uint64_t id = 1) {
        return {.id = WorldStreaming::StreamingSourceId::Create(id).Value(),
                .revision = WorldStreaming::StreamingSourceRevision::Create(1).Value(),
                .shape = WorldStreaming::StreamingSourceSphere{{}, 1000},
                .priority = WorldStreaming::StreamingSourcePriority::Create(1).Value()};
    }

    template <typename T> void ErrorIs(const Result<T> &value, const char *code) {
        REQUIRE(value.HasError());
        CHECK(value.ErrorValue().code.Value() == code);
    }
}  // namespace Horo::Editor::WorldSourceTestSupport
