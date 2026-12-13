#include "Horo/Physics/PhysicsDensityLimits.h"
#include "PhysicsMaterialEditSession.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>
#include <type_traits>

namespace Horo::Editor {
    namespace {
        using Material = Physics::PhysicsMaterialAsset;
        using Mode = Physics::PhysicsMaterialCombineMode;
        namespace Errors = Physics::PhysicsErrors;

        Material Source() {
            return Material::Create({.id = Physics::PhysicsMaterialAssetId::Parse("12345678-1234-4234-8234-123456789abc").Value(),
                                     .sourceRevision = 7,
                                     .friction = 0.5F,
                                     .restitution = 0.25F})
                .Value();
        }

        void RequireError(const auto &result, const ErrorCodeDescriptor &error) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == error.code.Value());
        }
    }  // namespace

    TEST_CASE("Material previews combine independent contact modes and produce detached canonical edits", "[editor][physics][material]") {
        PhysicsMaterialEditSession session;
        const auto source = Source();
        REQUIRE(session.Open(source).HasValue());
        auto other = source.Descriptor();
        other.id = Physics::PhysicsMaterialAssetId::Parse("22345678-1234-4234-8234-123456789abc").Value();
        other.friction = 0.25F;
        other.restitution = 0.5F;
        other.restitutionCombine = Mode::Minimum;
        const auto counterpart = Material::Create(other).Value();
        auto draft = source.Descriptor();
        draft.friction = 2;
        draft.frictionCombine = Mode::Multiply;
        draft.restitution = 0.75F;
        draft.restitutionCombine = Mode::Maximum;
        draft.densityKilogramsPerCubicMeter = Physics::MaximumPhysicsDensity;
        REQUIRE(session.Edit(draft).HasValue());
        const auto preview = session.Preview(counterpart);
        REQUIRE(preview.HasValue());
        CHECK(preview.Value().before == Physics::PhysicsMaterialContactProperties{0.375F, 0.25F});
        CHECK(preview.Value().after == Physics::PhysicsMaterialContactProperties{0.5F, 0.75F});
        CHECK(preview.Value().counterpart == counterpart);
        CHECK(preview.Value().draft == draft);
        CHECK(session.Preview(source).Value().after == Physics::PhysicsMaterialContactProperties{4, 0.75F});

        const auto bytes = session.PrepareSave(source, 11);
        REQUIRE(bytes.HasValue());
        REQUIRE(session.Reset().HasValue());
        CHECK(session.Preview(counterpart).Value().after == preview.Value().before);
        RequireError(session.PrepareSave(source, 12), Errors::InvalidState);
        REQUIRE(session.Close().HasValue());
        const auto decoded = Physics::DecodePhysicsMaterialAsset(bytes.Value());
        REQUIRE(decoded.HasValue());
        draft.sourceRevision = 11;
        CHECK(decoded.Value().Descriptor() == draft);
        CHECK(preview.Value().source == Source());
        CHECK(preview.Value().draft.sourceRevision == 7);
        CHECK(source == Source());
    }

    TEST_CASE("Malformed and stale material edits preserve the complete valid working copy", "[editor][physics][material]") {
        PhysicsMaterialEditSession session;
        const auto source = Source();
        RequireError(session.Open({}), Errors::MaterialDescriptorInvalid);
        REQUIRE(session.Open(source).HasValue());
        RequireError(session.Open(source), Errors::InvalidState);
        auto draft = source.Descriptor();
        draft.densityKilogramsPerCubicMeter = Physics::MinimumPhysicsDensity;
        REQUIRE(session.Edit(draft).HasValue());
        auto invalid = draft;
        invalid.friction = std::numeric_limits<float>::quiet_NaN();
        RequireError(session.Edit(invalid), Errors::MaterialDescriptorInvalid);
        invalid = draft;
        invalid.restitution = 1.01F;
        RequireError(session.Edit(invalid), Errors::MaterialDescriptorInvalid);
        invalid = draft;
        invalid.friction = 1;
        invalid.restitutionCombine = static_cast<Mode>(255);
        RequireError(session.Edit(invalid), Errors::MaterialCombineUnsupported);
        invalid = draft;
        invalid.id = {};
        RequireError(session.Edit(invalid), Errors::MaterialDescriptorInvalid);
        invalid = draft;
        ++invalid.sourceRevision;
        RequireError(session.Edit(invalid), Errors::MaterialDescriptorInvalid);
        RequireError(session.Preview({}), Errors::MaterialDescriptorInvalid);

        // Equal IDs and revisions cannot authorize changed source coefficients.
        auto editedExternally = source.Descriptor();
        editedExternally.restitution = 1;
        const auto conflict = Material::Create(editedExternally).Value();
        RequireError(session.Preview(conflict), Errors::InvalidState);
        RequireError(session.PrepareSave(conflict, 8), Errors::InvalidState);
        RequireError(session.PrepareSave(source, 0), Errors::MaterialDescriptorInvalid);
        RequireError(session.PrepareSave(source, 7), Errors::MaterialDescriptorInvalid);
        const auto preview = session.Preview(source);
        REQUIRE(preview.HasValue());
        CHECK(preview.Value().draft == draft);
        CHECK(preview.Value().before == preview.Value().after);
        CHECK(session.PrepareSave(source, 8).HasValue());
    }

    TEST_CASE("Physics material sessions reject foreign and retired operations without revoking copied previews",
              "[editor][physics][material]") {
        static_assert(!std::is_copy_constructible_v<PhysicsMaterialEditSession>);
        static_assert(!std::is_move_constructible_v<PhysicsMaterialEditSession>);
        PhysicsMaterialEditSession session;
        const auto source = Source();
        auto draft = source.Descriptor();
        draft.restitution = 1;
        RequireError(session.Edit(draft), Errors::InvalidState);
        REQUIRE(session.Open(source).HasValue());
        REQUIRE(session.Edit(draft).HasValue());
        const auto receipt = session.Preview(source).Value();
        std::array<bool, 6> denied{};
        bool readable{};
        std::thread worker([&] {
            const auto refused = [](const auto &result) {
                return result.HasError() && result.ErrorValue().code.Value() == Errors::ThreadAffinityViolation.code.Value();
            };
            denied = {refused(session.Open(source)),    refused(session.Edit(source.Descriptor())),
                      refused(session.Preview(source)), refused(session.PrepareSave(source, 8)),
                      refused(session.Reset()),         refused(session.Close())};
            readable = receipt.after.restitution == 1;
        });
        worker.join();
        for (const bool rejected : denied)
            REQUIRE(rejected);
        CHECK(readable);
        CHECK(session.Preview(source).Value().draft == draft);
        REQUIRE(session.Close().HasValue());
        CHECK(session.Close().HasValue());
        RequireError(session.Open(source), Errors::InvalidState);
        RequireError(session.Edit(draft), Errors::InvalidState);
        RequireError(session.Preview(source), Errors::InvalidState);
        RequireError(session.PrepareSave(source, 8), Errors::InvalidState);
        RequireError(session.Reset(), Errors::InvalidState);
        CHECK(receipt.after.restitution == 1);
    }
}  // namespace Horo::Editor
