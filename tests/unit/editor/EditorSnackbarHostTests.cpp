#include "Horo/Editor/EditorSnackbarHost.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <deque>
#include <string>

namespace Horo::Editor {
    struct EditorSnackbarHostTestAccess {
        [[nodiscard]] static const std::deque<ActiveSnackbar> &Queued(const EditorSnackbarHost &host) {
            return host.activeSnackbars_;
        }
    };
}  // namespace Horo::Editor

TEST_CASE("Snackbar host bounds queued notifications while retaining the newest entry", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;

    EditorDataBus events;
    EditorSnackbarHost host{events};
    for (std::uint64_t id = 1; id <= 64; ++id) {
        events.Publish(NotificationEvent{.id = id, .message = std::to_string(id), .durationSeconds = 0.0f});
    }

    events.Publish(NotificationEvent{.id = 65, .message = "transient", .durationSeconds = 5.0f});
    const auto &afterTransient = EditorSnackbarHostTestAccess::Queued(host);
    REQUIRE(afterTransient.size() == 64);
    REQUIRE(afterTransient.front().event.id == 2);
    REQUIRE(afterTransient.back().event.id == 65);

    events.Publish(NotificationEvent{.id = 66, .message = "persistent", .durationSeconds = 0.0f});
    const auto &afterPersistent = EditorSnackbarHostTestAccess::Queued(host);
    REQUIRE(afterPersistent.size() == 64);
    REQUIRE(afterPersistent.front().event.id == 2);
    REQUIRE(afterPersistent.back().event.id == 66);
}
