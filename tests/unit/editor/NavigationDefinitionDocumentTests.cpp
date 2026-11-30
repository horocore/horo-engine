#include "Horo/Editor/NavigationDefinitionDocument.h"
#include "NavigationDefinitionTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <utility>

using namespace Horo;
using namespace Horo::Tests::NavigationSettingsSupport;
namespace E = Horo::Editor;

TEST_CASE("Navigation source revision exhaustion rejects before a save ticket exists", "[navigation][settings][save]") {
    auto document =
        E::NavigationDefinitionDocument::Open(Asset(1), 1, UINT64_MAX, N::NavigationDefinition::Create(Definition()).Value()).Value();
    REQUIRE(document.CaptureSave(Id<N::NavigationAuthoredRecordId>(1)).HasError());
}

TEST_CASE("Navigation definition acknowledges only the exact successor publication of its own save ticket",
          "[navigation][settings][save]") {
    const auto open = [] {
        auto definition = N::NavigationDefinition::Create(Definition());
        REQUIRE(definition.HasValue());
        return E::NavigationDefinitionDocument::Open(Asset(1), 7, 10, std::move(definition).Value());
    };
    auto original = open();
    auto replacement = open();
    REQUIRE(original.HasValue());
    REQUIRE(replacement.HasValue());
    auto document = std::move(original).Value();
    auto otherDocument = std::move(replacement).Value();
    const auto record = Id<N::NavigationAuthoredRecordId>(3);
    const auto ticket = document.CaptureSave(record);
    REQUIRE(ticket.HasValue());
    CHECK(ticket.Value().ExpectedSourceRevision() == 10);
    CHECK_FALSE(ticket.Value().Record().payload.empty());

    CHECK(otherDocument.AcknowledgeSave(ticket.Value(), 11).HasError());
    CHECK(document.AcknowledgeSave(ticket.Value(), 12).HasError());
    REQUIRE(document.AcknowledgeSave(ticket.Value(), 11).HasValue());
    CHECK(document.AcknowledgeSave(ticket.Value(), 12).HasError());
    const auto next = document.CaptureSave(record);
    REQUIRE(next.HasValue());
    CHECK(next.Value().ExpectedSourceRevision() == 11);
    CHECK_FALSE(document.IsDirty());
    document.Close();
    CHECK(document.CaptureSave(record).HasError());
}
