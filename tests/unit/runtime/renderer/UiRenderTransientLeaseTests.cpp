#include "RenderTransientGraphTestSupport.h"
#include "RenderTransientTestBackend.h"
#include "UiSubmissionSourceFixture.h"

namespace Horo::Render::TransientTest {
    TEST_CASE("Transient and UI generations share the exact native completion lease", "[renderer][transient][runtime_ui]") {
        auto audit = std::make_shared<Audit>();
        audit->faults.delayCompletion = true;
        auto frontend = MakeFrontend(audit);
        Test::UiSubmissionSources ui;
        const std::array<std::byte, 64> imageBytes{};
        const std::array<std::byte, 128> atlasBytes{};
        auto image = std::optional{Test::UiRequire(frontend->CreateUiImageTexture(ui.images, ui.image, 0, imageBytes))};
        auto atlas = std::optional{Test::UiRequire(frontend->CreateUiGlyphAtlasTexture(ui.atlas, ui.atlas.Pages().front(), atlasBytes))};
        REQUIRE(frontend->ProcessResourceRequests().HasValue());
        auto sources = ColorGraph({image->Creation().handle, atlas->Creation().handle});
        const auto prepared = frontend->PrepareTransientGraphResources(sources.lifetime, {7, 1});
        REQUIRE(prepared.HasValue());
        const std::array images{UiRenderImageBinding{&ui.images, ui.image, 0, sources.execution.Resources()[0].id, &*image}};
        const std::array fonts{UiRenderFontBinding{&*ui.font, sources.execution.Resources()[1].id, &*atlas}};
        UiRenderSubmission request{&*ui.geometry, images, fonts, Test::UiRequire(ui.atlas.SealFrame(ui.frame))};
        auto frame = BeginFrame(*frontend);
        REQUIRE(frame.ExecuteGraph(sources.execution, sources.workloads, prepared.Value(), std::move(request)).HasValue());
        REQUIRE(frame.Present().HasValue());
        REQUIRE(frontend->ReleaseTransientGraphResources(prepared.Value()).HasValue());
        REQUIRE(frontend->ReleaseTexture(image->Creation().handle).HasValue());
        REQUIRE(frontend->ReleaseTexture(atlas->Creation().handle).HasValue());
        image.reset();
        atlas.reset();
        ui.CloseSources();
        REQUIRE_FALSE(ui.images.IsDrained());
        REQUIRE_FALSE(ui.arena.IsDrained());
        REQUIRE_FALSE(ui.atlas.IsDrained());
        CHECK(audit->resources.destroyed == 0);
        audit->Complete();
        REQUIRE(ui.images.IsDrained());
        REQUIRE(ui.arena.IsDrained());
        REQUIRE(ui.atlas.IsDrained());
        REQUIRE(frontend->ProcessResourceRequests().HasValue());
        CHECK(audit->resources.destroyed == 3);
        CHECK(frontend->MemorySnapshot().committedBackingBytes == 0);
    }
}  // namespace Horo::Render::TransientTest
