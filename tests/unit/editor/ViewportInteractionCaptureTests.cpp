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

    TEST_CASE("Viewport capture retires its previous router before attaching a new workspace", "[editor][viewport][input]") {
        Input::InputRouter previous;
        Input::InputRouter next;
        auto first = previous.PushContext(Input::InputContextId{"first"}, Input::InputContextKind::EditorWorkspace);
        auto second = next.PushContext(Input::InputContextId{"second"}, Input::InputContextKind::EditorWorkspace);
        CaptureSink sink;
        ViewportInteractionCapture capture(sink);
        capture.Attach(previous, first);
        REQUIRE(capture.Begin(Input::PointerButton::Primary));

        capture.Attach(next, second);
        CHECK_FALSE(previous.HasCapture());
        CHECK_FALSE(previous.HasHigherPriorityContext(Input::InputContextKind::EditorWorkspace));
        CHECK_FALSE(next.HasCapture());
        CHECK(sink.count == 1);
        CHECK(sink.last == Input::CaptureCancellationReason::OwnerDestroyed);
        REQUIRE(capture.Begin(Input::PointerButton::Primary));
        CHECK(next.HasCapture());
        capture.Detach();
        CHECK_FALSE(next.HasCapture());
        CHECK(sink.count == 2);
    }

    TEST_CASE("Viewport capture requires a current workspace context on its router", "[editor][viewport][input]") {
        Input::InputRouter router;
        Input::InputRouter other;
        auto workspace = router.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
        auto foreign = other.PushContext(Input::InputContextId{"foreign"}, Input::InputContextKind::EditorWorkspace);
        CaptureSink sink;
        ViewportInteractionCapture capture(sink);
        SECTION("workspace context was removed before interaction") {
            capture.Attach(router, workspace);
            workspace.Reset();
        }
        SECTION("workspace context belongs to a different router") {
            capture.Attach(router, foreign);
        }
        CHECK_FALSE(capture.Begin(Input::PointerButton::Primary));
        CHECK_FALSE(router.HasCapture());
        CHECK_FALSE(router.HasHigherPriorityContext(Input::InputContextKind::EditorWorkspace));
        CHECK(sink.count == 0);
    }
}  // namespace Horo::Editor
