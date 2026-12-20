#include "Horo/Network/LocalCorrectionPresentation.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <numbers>

namespace Horo::Network {
    namespace {
        struct LocalFixture {
            NetworkPeerId peer = NetworkPeerId::Create(3).Value();
            LocalPresentationScope scope{{ReplicationRoleRevision::Create(1).Value(),
                                          NetworkSessionGeneration::Create(2).Value(),
                                          NetworkObjectId::Create(ReplicationAuthorityEpoch::Create(1).Value(), 1, 1).Value(),
                                          ReplicationSchemaId::Create(7).Value(),
                                          {1, 0},
                                          ReplicationExecutionRole::AutonomousClient,
                                          peer,
                                          peer},
                                         {2},
                                         NetworkOperationGeneration::Create(5).Value()};
            LocalCorrectionPresentation view = LocalCorrectionPresentation::Create(scope, {4, 2.0F, 1.0F}).Value();
            Math::Transform pose{{8, 0, 0}};
            Math::Transform displayed{{9, 0, 0}};
        };
    }  // namespace

    TEST_CASE_METHOD(LocalFixture, "Visual error decays on top of current motion without mutating corrected state",
                     "[network][smoothing]") {
        const auto original = pose;
        REQUIRE(view.Correct(scope, {5, 20, displayed, pose}) == LocalCorrectionResult::Blending);
        CHECK(view.Present(scope, 20, 0, pose) == displayed);
        CHECK(view.Present(scope, 20, 0.5F, pose).translation.x == 8.875F);
        auto moving = pose;
        moving.translation.x = 10;
        CHECK(view.Present(scope, 22, 0, moving).translation.x == 10.5F);
        CHECK(view.Present(scope, 24, 0, moving) == moving);
        CHECK(pose == original);
    }

    TEST_CASE_METHOD(LocalFixture, "A late or duplicate correction cannot extend a newer blend", "[network][smoothing]") {
        REQUIRE(view.Correct(scope, {5, 20, displayed, pose}) == LocalCorrectionResult::Blending);
        CHECK(view.Correct(scope, {4, 21, pose, pose}) == LocalCorrectionResult::Stale);
        CHECK(view.Correct(scope, {5, 20, pose, pose}) == LocalCorrectionResult::Stale);
        CHECK(view.Correct(scope, {8, 19, pose, pose}) == LocalCorrectionResult::Stale);
        auto visible = view.Present(scope, 22, 0, pose);
        CHECK(visible.translation.x == 8.5F);
        REQUIRE(view.Correct(scope, {9, 22, visible, pose}) == LocalCorrectionResult::Blending);
        CHECK(view.Present(scope, 22, 0, pose) == visible);
        CHECK(view.Present(scope, 500, 0, pose) == pose);
        CHECK(view.Present(scope, 23, 0, pose) == pose);
    }

    TEST_CASE_METHOD(LocalFixture, "Local correction history cannot rewind an observed commit", "[network][smoothing]") {
        SECTION("a committed tick regression within the decay window discards the offset") {
            REQUIRE(view.Correct(scope, {5, 20, displayed, pose}) == LocalCorrectionResult::Blending);
            CHECK(view.Present(scope, 22, 0.5F, pose).translation.x == 8.375F);
            CHECK(view.Present(scope, 22, 0, pose).translation.x == 8.5F);
            CHECK(view.Present(scope, 21, 0, pose) == pose);
            CHECK(view.Present(scope, 22, 0, pose) == pose);
        }
        SECTION("a delayed newer sequence cannot replace live history or consume the current repair") {
            REQUIRE(view.Correct(scope, {5, 20, displayed, pose}) == LocalCorrectionResult::Blending);
            CHECK(view.Present(scope, 22, 0, pose).translation.x == 8.5F);
            CHECK(view.Correct(scope, {6, 21, pose, pose}) == LocalCorrectionResult::Stale);
            CHECK(view.Present(scope, 22, 0, pose).translation.x == 8.5F);
            REQUIRE(view.Correct(scope, {6, 22, displayed, pose}) == LocalCorrectionResult::Blending);
            CHECK(view.Present(scope, 22, 0, pose) == displayed);
        }
        SECTION("idle presentation still fences late repairs") {
            CHECK(view.Present(scope, 22, 0, pose) == pose);
            CHECK(view.Correct(scope, {1, 21, displayed, pose}) == LocalCorrectionResult::Stale);
            CHECK(view.Present(scope, 22, 0, pose) == pose);
        }
        SECTION("a completed blend cannot restart from a delayed repair") {
            REQUIRE(view.Correct(scope, {5, 20, displayed, pose}) == LocalCorrectionResult::Blending);
            CHECK(view.Present(scope, 24, 0, pose) == pose);
            CHECK(view.Correct(scope, {6, 23, displayed, pose}) == LocalCorrectionResult::Stale);
            CHECK(view.Present(scope, 24, 0, pose) == pose);
        }
        SECTION("a snapped repair keeps its fence across an older presentation") {
            REQUIRE(view.Correct(scope, {5, 20, displayed, pose}) == LocalCorrectionResult::Blending);
            REQUIRE(view.Correct(scope, {6, 22, displayed, pose, true}) == LocalCorrectionResult::Snapped);
            CHECK(view.Present(scope, 21, 0, pose) == pose);
            CHECK(view.Correct(scope, {7, 21, displayed, pose}) == LocalCorrectionResult::Stale);
            CHECK(view.Present(scope, 22, 0, pose) == pose);
        }
    }

    TEST_CASE_METHOD(LocalFixture, "Discontinuities discard visual history including across reuse of the same slot",
                     "[network][smoothing]") {
        REQUIRE(view.Correct(scope, {5, 20, displayed, pose}) == LocalCorrectionResult::Blending);
        auto changed = scope;
        SECTION("teleport") {
            CHECK(view.Correct(scope, {6, 21, displayed, pose, true}) == LocalCorrectionResult::Snapped);
        }
        SECTION("distance") {
            displayed.translation.x = 11;
            CHECK(view.Correct(scope, {6, 21, displayed, pose}) == LocalCorrectionResult::Snapped);
        }
        SECTION("rotation") {
            displayed.rotation = Math::Quaternion::FromAxisAngle({0, 1, 0}, 1.5F);
            CHECK(view.Correct(scope, {6, 21, displayed, pose}) == LocalCorrectionResult::Snapped);
        }
        SECTION("large float difference") {
            displayed.translation.x = std::numeric_limits<float>::max();
            pose.translation.x = -displayed.translation.x;
            CHECK(view.Correct(scope, {6, 21, displayed, pose}) == LocalCorrectionResult::Snapped);
        }
        SECTION("scene replacement") {
            changed.scene = {3};
        }
        SECTION("ownership transfer") {
            changed.role.revision = ReplicationRoleRevision::Create(2).Value();
        }
        SECTION("reconnect") {
            changed.admission = NetworkOperationGeneration::Create(6).Value();
        }
        SECTION("object slot reuse") {
            changed.role.object = scope.role.object.NextGeneration().Value();
        }
        CHECK(view.Present(changed, 21, 0, pose) == pose);
        CHECK(view.Present(scope, 22, 0, pose) == pose);
    }

    TEST_CASE_METHOD(LocalFixture, "Rotation uses the shortest arc and a non-wrapping elapsed tick", "[network][smoothing]") {
        displayed.rotation = Math::Quaternion::FromAxisAngle({0, 1, 0}, 0.5F);
        constexpr auto last = std::numeric_limits<std::uint64_t>::max();
        REQUIRE(view.Correct(scope, {1, last - 2, displayed, pose}) == LocalCorrectionResult::Blending);
        const auto halfway = view.Present(scope, last, 0, pose);
        CHECK(std::abs(halfway.rotation.y - std::sin(0.125F)) < 0.0001F);
        CHECK(halfway.translation.x == 8.5F);
        CHECK(view.Present(scope, 0, 0, pose) == pose);
    }

    TEST_CASE_METHOD(LocalFixture, "Equal non-finite scales clear a previous visual correction", "[network][smoothing]") {
        REQUIRE(view.Correct(scope, {1, 1, displayed, pose}) == LocalCorrectionResult::Blending);
        const auto valid = pose;
        displayed.scale.x = std::numeric_limits<float>::infinity();
        pose.scale.x = displayed.scale.x;
        CHECK(view.Correct(scope, {2, 2, displayed, pose}) == LocalCorrectionResult::Snapped);
        CHECK(view.Present(scope, 3, 0, valid) == valid);
    }

    TEST_CASE_METHOD(LocalFixture, "Invalid committed scale cancels the blend until a fresh repair", "[network][smoothing]") {
        REQUIRE(view.Correct(scope, {1, 20, displayed, pose}) == LocalCorrectionResult::Blending);
        auto invalid = pose;
        invalid.scale.x = std::numeric_limits<float>::infinity();
        CHECK(view.Present(scope, 21, 0, invalid) == invalid);
        CHECK(view.Present(scope, 22, 0, pose) == pose);
        CHECK(view.Correct(scope, {1, 20, displayed, pose}) == LocalCorrectionResult::Stale);
        REQUIRE(view.Correct(scope, {2, 22, displayed, pose}) == LocalCorrectionResult::Blending);
        CHECK(view.Present(scope, 22, 0, pose) == displayed);
    }

    TEST_CASE_METHOD(LocalFixture, "Equivalent exact half turns follow the same visual arc", "[network][smoothing]") {
        auto halfTurn = LocalCorrectionPresentation::Create(scope, {4, 2.0F, std::numbers::pi_v<float>}).Value();
        displayed.rotation = {0, 1, 0, 0};
        REQUIRE(halfTurn.Correct(scope, {1, 20, displayed, pose}) == LocalCorrectionResult::Blending);
        const auto first = halfTurn.Present(scope, 22, 0, pose).rotation.Rotate({1, 0, 0});
        displayed.rotation = {0, -1, 0, 0};
        REQUIRE(halfTurn.Correct(scope, {2, 24, displayed, pose}) == LocalCorrectionResult::Blending);
        const auto second = halfTurn.Present(scope, 26, 0, pose).rotation.Rotate({1, 0, 0});
        CHECK(Math::NearlyEqual(first, second));
    }

    TEST_CASE_METHOD(LocalFixture, "A zero angular threshold still admits translation across equivalent rotations",
                     "[network][smoothing]") {
        auto translationOnly = LocalCorrectionPresentation::Create(scope, {4, 2.0F, 0.0F}).Value();
        pose.rotation = {1, 2, 3, 4};
        SECTION("same quaternion") {
            displayed.rotation = pose.rotation;
        }
        SECTION("antipodal quaternion") {
            displayed.rotation = {-1, -2, -3, -4};
        }
        REQUIRE(translationOnly.Correct(scope, {1, 1, displayed, pose}) == LocalCorrectionResult::Blending);
        CHECK(translationOnly.Present(scope, 3, 0, pose).translation.x == 8.5F);
        displayed.rotation.x += 0.0001F;
        CHECK(translationOnly.Correct(scope, {2, 3, displayed, pose}) == LocalCorrectionResult::Snapped);
        CHECK(translationOnly.Present(scope, 4, 0, pose) == pose);
    }

    TEST_CASE_METHOD(LocalFixture, "Invalid correction evidence never enters the visual offset", "[network][smoothing]") {
        CHECK(LocalCorrectionPresentation::Create(scope, {0, 1, 1}).HasError());
        CHECK(LocalCorrectionPresentation::Create(scope, {4, std::numeric_limits<float>::infinity(), 1}).HasError());
        CHECK(LocalCorrectionPresentation::Create(scope, {4, 1, -1}).HasError());
        auto other = scope;
        other.role.role = ReplicationExecutionRole::AuthorityServer;
        CHECK(LocalCorrectionPresentation::Create(other, {4, 1, 1}).HasError());
        REQUIRE(view.Correct(scope, {1, 2, displayed, pose}) == LocalCorrectionResult::Blending);
        displayed.rotation = {0, 0, 0, 0};
        CHECK(view.Correct(scope, {2, 3, displayed, pose}) == LocalCorrectionResult::Snapped);
        CHECK(view.Present(scope, 3, 0, pose) == pose);
        CHECK(view.Correct(other, {3, 4, pose, pose}) == LocalCorrectionResult::Retired);
        CHECK(view.Correct(scope, {4, 5, pose, pose}) == LocalCorrectionResult::Retired);
    }
}  // namespace Horo::Network
