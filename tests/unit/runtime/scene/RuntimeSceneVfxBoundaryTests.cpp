#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/Vfx/SceneVfxWorld.h"
#include "RuntimeSceneTestSupport.h"

#include <cstdint>
#include <memory>
#include <utility>

namespace Horo::Vfx {
    class VfxWorld;
}

namespace {
    using namespace Horo;
    using namespace Horo::Runtime;
    using namespace Horo::Vfx;

    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<VfxWorld>);

    struct ExtractionEvidence final {
        std::uint64_t frame{};
        Math::WorldCoordinate64 origin;
        std::uint64_t originRevision{};
        VfxFlashPolicy flashes{VfxFlashPolicy::Present};
        bool retired{};
        bool sceneViewRevoked{};
    };

    class ObservedWorld final : public ISceneVfxWorld {
    public:
        ObservedWorld(VfxIdentityScope scene, RuntimeSceneView view, ExtractionEvidence &evidence) noexcept
            : scene_(scene), view_(std::move(view)), evidence_(evidence) {}

        ~ObservedWorld() override {
            evidence_.retired = true;
            evidence_.sceneViewRevoked = !view_.IsCurrent();
        }

        [[nodiscard]] VfxIdentityScope Scene() const noexcept override {
            return scene_;
        }

        [[nodiscard]] VfxExtractionOutcome Extract(std::uint64_t frame, const Math::WorldCoordinate64 &origin, std::uint64_t originRevision,
                                                   VfxFlashPolicy flashes) noexcept override {
            evidence_.frame = frame;
            evidence_.origin = origin;
            evidence_.originRevision = originRevision;
            evidence_.flashes = flashes;
            return {.snapshot = {}, .report = {.status = VfxExtractionStatus::BudgetExceeded}};
        }

    private:
        VfxIdentityScope scene_;
        RuntimeSceneView view_;
        ExtractionEvidence &evidence_;
    };

    TEST_CASE("Scene owns VFX extraction and revokes its view before retirement", "[unit][scene][vfx]") {
        ExtractionEvidence evidence;
        const auto scope = VfxIdentityScope::Create(7);
        REQUIRE(scope.HasValue());
        auto created = RuntimeScene::Create(RuntimeSceneTestSupport::Definition(), SceneRuntimeId{7});
        REQUIRE(created.HasValue());
        auto scene = std::move(created).Value();
        CHECK(scene->CaptureVfx(1).report.status == VfxExtractionStatus::Complete);

        const auto origin = Math::WorldCoordinate64::FromMillimeters(-512, 2048, 4096);
        const auto attached =
            scene->AttachVfxWorld(std::make_unique<ObservedWorld>(scope.Value(), scene->View(), evidence), origin, 9);
        REQUIRE(attached.HasValue());
        const auto output = scene->CaptureVfx(2, VfxFlashPolicy::Suppress);
        CHECK(output.report.status == VfxExtractionStatus::BudgetExceeded);
        CHECK(evidence.frame == 2);
        CHECK(evidence.origin == origin);
        CHECK(evidence.originRevision == 9);
        CHECK(evidence.flashes == VfxFlashPolicy::Suppress);
        CHECK_FALSE(evidence.retired);

        scene.reset();
        CHECK(evidence.retired);
        CHECK(evidence.sceneViewRevoked);
    }

    TEST_CASE("Scene rejects an attachment from another incarnation without retaining it", "[unit][scene][vfx]") {
        ExtractionEvidence evidence;
        const auto scope = VfxIdentityScope::Create(7);
        REQUIRE(scope.HasValue());
        auto created = RuntimeScene::Create(RuntimeSceneTestSupport::Definition(), SceneRuntimeId{8});
        REQUIRE(created.HasValue());
        auto scene = std::move(created).Value();
        const auto view = scene->View();

        const auto attached = scene->AttachVfxWorld(std::make_unique<ObservedWorld>(scope.Value(), view, evidence), {}, 1);
        REQUIRE(attached.HasError());
        CHECK(attached.ErrorValue().code.Value() == VfxErrors::IdentityInvalid.code.Value());
        CHECK(evidence.retired);
        CHECK(view.IsCurrent());
        CHECK(scene->CaptureVfx(1).report.status == VfxExtractionStatus::Complete);
    }
}  // namespace
