#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    namespace {
        /** @brief Records synchronous capture cancellation without allocating in the callback. */
        class CaptureSink final : public IViewportCaptureCancellationSink {
        public:
            void OnViewportCaptureCancelled(Input::CaptureCancellationReason reason) noexcept override {
                last = reason;
                ++count;
            }

            Input::CaptureCancellationReason last{Input::CaptureCancellationReason::FocusLost};
            int count{};
        };
    }  // namespace

    TEST_CASE("Viewport capture releases and reacquires without reporting a cancellation", "[editor][viewport][input]") {
        Input::InputRouter router;
        auto workspace = router.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
        CaptureSink sink;
        ViewportInteractionCapture capture(sink);
        CHECK_FALSE(capture.Begin(Input::PointerButton::Primary));

        capture.Attach(router, workspace);
        REQUIRE(capture.Begin(Input::PointerButton::Primary));
        CHECK(router.HasCapture());
        CHECK_FALSE(capture.Begin(Input::PointerButton::Primary));

        capture.Finish();
        CHECK_FALSE(router.HasCapture());
        CHECK_FALSE(router.HasHigherPriorityContext(Input::InputContextKind::EditorWorkspace));
        CHECK(sink.count == 0);
        REQUIRE(capture.Begin(Input::PointerButton::Primary));
        capture.Finish();
    }

    TEST_CASE("Viewport capture relinquishes context on loss and notifies once on detach", "[editor][viewport][input]") {
        Input::InputRouter router;
        auto workspace = router.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
        CaptureSink sink;
        ViewportInteractionCapture capture(sink);
        capture.Attach(router, workspace);
        REQUIRE(capture.Begin(Input::PointerButton::Primary));

        router.CancelCapture(Input::CaptureCancellationReason::FocusLost);
        CHECK_FALSE(router.HasCapture());
        CHECK_FALSE(router.HasHigherPriorityContext(Input::InputContextKind::EditorWorkspace));
        CHECK(sink.count == 1);
        CHECK(sink.last == Input::CaptureCancellationReason::FocusLost);

        REQUIRE(capture.Begin(Input::PointerButton::Primary));
        capture.Detach();
        CHECK_FALSE(router.HasCapture());
        CHECK_FALSE(router.HasHigherPriorityContext(Input::InputContextKind::EditorWorkspace));
        CHECK(sink.count == 2);
        CHECK(sink.last == Input::CaptureCancellationReason::OwnerDestroyed);
        CHECK(capture.Router() == nullptr);
        CHECK(capture.WorkspaceContext() == nullptr);
        CHECK_FALSE(capture.Begin(Input::PointerButton::Primary));
    }
}  // namespace Horo::Editor
