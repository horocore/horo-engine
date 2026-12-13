#include "OpenXRQualificationInput.h"
#include "support/OpenXRQualificationInputTestSupport.h"

#include <array>
#include <bit>
#include <catch2/generators/catch_generators.hpp>
#include <ranges>

namespace {
    using namespace Horo;
    using namespace Horo::AndroidQualification;
    using namespace Horo::Tests::OpenXR;
    using namespace Horo::Tests::OpenXRAction;
    using namespace Horo::XR;
    using namespace Horo::XR::OpenXRInternal;

    TEST_CASE("Android authored XR actions use the real canonical neutral Input cutoff before native retirement",
              "[xr][android][qualification-input]") {
        const bool advertisePlus = GENERATE(false, true);
        Fixture session;
        QualificationScript script;
        OpenXRQualificationInput input{session.owner};
        static constexpr std::array optionalExtensions{std::string_view{XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME}};
        if (advertisePlus) {
            session.script.extraExtensions = optionalExtensions;
            ++session.script.extensionCount;
        }
        const auto &preflight = session.preflight;
        const std::array requested{NativeExtensionRequest{optionalExtensions.front()}};
        REQUIRE(session.owner
                    .PrepareDiscovery({.selection = {.contractVersion = preflight.ContractVersion(),
                                                     .attempt = preflight.Attempt(),
                                                     .backend = preflight.Backend(),
                                                     .installRecord = preflight.InstallRecord(),
                                                     .productProfile = preflight.ProductProfile(),
                                                     .admittedLoaderVersions = {{1, 0, 0}, {1, 1, 63}}},
                                       .requestedApi = preflight.LoaderApiVersion(),
                                       .extensions = requested})
                    .HasValue());
        const NativeSessionPreparation preparation{preflight, preflight.Attempt()};
        REQUIRE(session.owner.PrepareSession(preparation).HasValue());
        Input::RawInputCollector collector;
        collector.BeginFrame(1);
        const auto &raw = collector.Commit();
        SECTION("A real unpublished session holds all authored action kinds without active input sampling") {
            const auto prepared = input.Prepare(preparation, &QualificationScript::Resolve);
            INFO((prepared.HasError() ? prepared.ErrorValue().message : "authored action and neutral cutoff prepared"));
            REQUIRE(prepared.HasValue());
            REQUIRE(input.CommitNeutral(raw).HasValue());
            CHECK(prepared.Value().scalarActions == 3);
            CHECK(prepared.Value().poseActions == 1);
            const std::array expected{XR_ACTION_TYPE_BOOLEAN_INPUT, XR_ACTION_TYPE_FLOAT_INPUT, XR_ACTION_TYPE_VECTOR2F_INPUT,
                                      XR_ACTION_TYPE_POSE_INPUT};
            CHECK(std::ranges::is_permutation(script.types, expected));
            CHECK(script.native.attaches == 1);
            CHECK(script.profiles.size() == (advertisePlus ? 2 : 1));
            CHECK(script.native.tracking.spaces == 3);
            CHECK(script.native.syncs == 0);
            session.script.fail = "destroy-action";
            CHECK(input.Close().HasError());
            CHECK(script.native.tracking.spaces == 0);
            CHECK(session.script.liveSessions == 1);
            session.script.fail = {};
        }
        SECTION("A refused native action never reaches the neutral Input receipt") {
            session.script.fail = "suggest";
            const auto refused = input.Prepare(preparation, &QualificationScript::Resolve);
            CHECK(refused.HasError());
            CHECK(script.native.attaches == 0);
            CHECK(script.native.liveActions == 0);
            session.script.fail = {};
        }
        REQUIRE(input.Close().HasValue());
        CHECK(script.native.liveSets == 0);
        CHECK(script.native.liveActions == 0);
        REQUIRE(session.owner.RetireSession().HasValue());
    }
}  // namespace
