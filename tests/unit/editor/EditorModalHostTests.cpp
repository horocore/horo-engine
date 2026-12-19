#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Foundation/ErrorCode.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    struct ReloadableModal : EditorModal {
        ReloadableModal() : EditorModal("test.GuiLiveReloadModal") {}

        bool fail{};
        int calls{};

        ModalId Id() const override {
            return ModalId{1};
        }

        ModalPresentation Presentation() const override {
            return {};
        }

        ModalClosePolicy ClosePolicy() const override {
            return {};
        }

        Horo::Result<void> OnOpen(EditorModalContext &) override {
            return Horo::Result<void>::Success();
        }

        CloseDecision CanClose(ModalCloseReason) override {
            return CloseDecision::Allow;
        }

        ModalFrameResult Draw() override {
            ++calls;
            if (fail)
                throw std::runtime_error("deliberate draw failure");
            return ModalFrameResult::None();
        }
    };

    struct ModalRegistry : GuiLive::IRegistry {
        GuiLive::Binding Find(GuiLive::Id route, GuiLive::Id signature) const noexcept override {
            if (route != GuiLive::TypeId(typeid(ReloadableModal)))
                return {};
            return GuiLive::Adapter<GuiLive::MethodSignature<&EditorModal::Draw>, [](EditorModal &base) {
                auto &modal = static_cast<ReloadableModal &>(base);
                modal.calls += 10;
                if (modal.fail)
                    throw std::runtime_error("deliberate replacement failure");
                return ModalFrameResult::None();
            }>::Bind(signature);
        }
    };

    struct ModalStats {
        EditorModalContext *context = nullptr;
        ModalStats *childOnOpen = nullptr;
        bool failOpen = false;
        int openCalls = 0;
        int updateCalls = 0;
        int drawCalls = 0;
        int closeCalls = 0;
        bool requestCloseOnUpdate = false;
        bool requestCloseOnDraw = false;
        bool remainedOpenAfterUpdateCloseRequest = false;
        bool allowShutdown = true;
        ModalCloseReason closeReason = ModalCloseReason::Cancelled;
    };

    class RecordingModal final : public EditorModal {
    public:
        RecordingModal(std::uint64_t id, ModalStats &stats) : EditorModal("test.RecordingModal"), m_id(ModalId{id}), m_stats(stats) {}

        [[nodiscard]] ModalId Id() const override {
            return m_id;
        }

        [[nodiscard]] ModalPresentation Presentation() const override {
            return {};
        }

        [[nodiscard]] ModalClosePolicy ClosePolicy() const override {
            return {};
        }

        Result<void> OnOpen(EditorModalContext &context) override {
            m_stats.context = &context;
            ++m_stats.openCalls;
            if (m_stats.childOnOpen)
                REQUIRE(
                    context.modals.PushChild(m_id, std::make_unique<RecordingModal>(m_id.Value() + 1, *m_stats.childOnOpen)).HasValue());
            if (m_stats.failOpen) {
                const ErrorCodeDescriptor failure{ErrorDomainId{"test.modal"}, ErrorCode{"test.modal.open_failed"}, ErrorSeverity::Error,
                                                  "Injected open failure.", "Retry the fixture."};
                return Result<void>::Failure(MakeError(failure));
            }
            return Result<void>::Success();
        }

        void OnUpdate(float) override {
            ++m_stats.updateCalls;
            if (m_stats.requestCloseOnUpdate) {
                const Result<void> result = m_stats.context->modals.RequestClose(m_id, ModalCloseReason::Completed);
                REQUIRE((result.HasValue()));
                m_stats.remainedOpenAfterUpdateCloseRequest = m_stats.context->modals.HasOpenModal();
            }
        }

        ModalFrameResult Draw() override {
            ++m_stats.drawCalls;
            return m_stats.requestCloseOnDraw ? ModalFrameResult::RequestClose(ModalCloseReason::Cancelled) : ModalFrameResult::None();
        }

        [[nodiscard]] CloseDecision CanClose(ModalCloseReason reason) override {
            return reason == ModalCloseReason::ApplicationShutdown && !m_stats.allowShutdown ? CloseDecision::Deny : CloseDecision::Allow;
        }

        void OnClose(ModalCloseReason reason) override {
            ++m_stats.closeCalls;
            m_stats.closeReason = reason;
        }

    private:
        ModalId m_id;
        ModalStats &m_stats;
    };

    struct WorkspaceCaptureOwner final : Input::IInputCaptureOwner {
        explicit WorkspaceCaptureOwner(const ModalStats &stats) : stats(stats) {}

        void OnInputCaptureCancelled(const Input::CaptureCancellationReason value) noexcept override {
            reason = value;
            cancelledBeforeModalOpen = stats.openCalls == 0;
        }

        const ModalStats &stats;
        std::optional<Input::CaptureCancellationReason> reason;
        bool cancelledBeforeModalOpen{false};
    };

    TEST_CASE("Modal activation cancels workspace capture before open and blocks close-frame input", "[unit][editor][input]") {
        Input::InputService input;
        input.BeginFrame(1);
        input.Collector().SetKey(Input::Key::A, true);
        static_cast<void>(input.CommitFrame());
        auto workspace = input.Router().PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
        EditorDataBus events;
        ModalStats stats;
        EditorModalHost host(events, input.Router());
        WorkspaceCaptureOwner owner(stats);
        auto capture = input.Router().CapturePointer(workspace, Input::PointerButton::Primary, owner);
        REQUIRE(capture.HasValue());

        REQUIRE(host.OpenRoot(std::make_unique<RecordingModal>(1, stats)).HasValue());
        REQUIRE(owner.reason == Input::CaptureCancellationReason::ModalOpened);
        REQUIRE(owner.cancelledBeforeModalOpen);
        REQUIRE_FALSE(input.Router().ConsumeKey(workspace, Input::Key::A));
        host.OnUpdate(0.0F);
        REQUIRE(stats.openCalls == 1);
        REQUIRE(host.RequestClose(ModalId{1}, ModalCloseReason::Cancelled).HasValue());
        host.OnUpdate(0.0F);
        REQUIRE_FALSE(input.Router().ConsumeKey(workspace, Input::Key::A));

        input.BeginFrame(2);
        input.Collector().SetKey(Input::Key::A, false);
        static_cast<void>(input.CommitFrame());
        REQUIRE(input.Router().IsContextActive(workspace));
    }

    TEST_CASE("Failed root opening discards its scheduled child and restores workspace input next frame", "[unit][editor][input]") {
        Input::InputService input;
        input.BeginFrame(1);
        static_cast<void>(input.CommitFrame());
        auto workspace = input.Router().PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
        EditorDataBus events;
        ModalStats root{.failOpen = true}, child;
        EditorModalHost host(events, input.Router());
        REQUIRE(host.OpenRoot(std::make_unique<RecordingModal>(1, root)).HasValue());
        REQUIRE(host.PushChild(ModalId{1}, std::make_unique<RecordingModal>(2, child)).HasValue());
        host.OnUpdate(0.0F);
        host.Draw();
        CHECK(root.closeCalls == 1);
        CHECK(root.closeReason == ModalCloseReason::Cancelled);
        CHECK(child.openCalls == 0);
        CHECK(child.closeCalls == 0);
        CHECK_FALSE(host.HasOpenModal());
        CHECK(host.InteractionScope().kind == EditorInteractionScopeKind::Workspace);
        CHECK_FALSE(input.Router().IsContextActive(workspace));
        input.BeginFrame(2);
        input.Collector().SetKey(Input::Key::W, true);
        static_cast<void>(input.CommitFrame());
        CHECK(input.Router().ConsumeKey(workspace, Input::Key::W));
    }

    TEST_CASE("A failed child cannot transfer its pending modal to an active ancestor", "[unit][editor][input]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats root, descendant;
        ModalStats child{.childOnOpen = &descendant, .failOpen = true};
        EditorModalHost host(events, input);
        REQUIRE(host.OpenRoot(std::make_unique<RecordingModal>(1, root)).HasValue());
        host.OnUpdate(0.0F);
        REQUIRE(host.PushChild(ModalId{1}, std::make_unique<RecordingModal>(2, child)).HasValue());
        host.OnUpdate(0.0F);
        host.Draw();
        CHECK(child.closeCalls == 1);
        CHECK(child.closeReason == ModalCloseReason::Cancelled);
        CHECK(descendant.openCalls == 0);
        CHECK(descendant.closeCalls == 0);
        CHECK(host.TopModalId() == ModalId{1});
        CHECK(root.openCalls == 1);
        CHECK(root.closeCalls == 0);
        CHECK(root.drawCalls == 1);
        REQUIRE(host.RequestClose(ModalId{1}, ModalCloseReason::Completed).HasValue());
        host.Draw();
        CHECK_FALSE(host.HasOpenModal());
    }

    TEST_CASE("Accepted Root Gates Interaction Before Its First Open Boundary", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats stats;
        EditorModalHost host(events, input);

        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, stats)).HasValue()));
        REQUIRE((host.InteractionScope().kind == EditorInteractionScopeKind::Modal));
        REQUIRE((host.InteractionScope().modalId == ModalId{1}));
        REQUIRE((stats.openCalls == 0));

        host.OnUpdate(0.0F);
        REQUIRE((stats.openCalls == 1));
        REQUIRE((stats.context != nullptr));
        REQUIRE((&stats.context->events == &events));
        REQUIRE((&stats.context->modals == &host));
    }

    TEST_CASE("Second Root Is Rejected As Busy", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats firstStats;
        ModalStats secondStats;
        EditorModalHost host(events, input);
        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, firstStats)).HasValue()));

        const Result<void> result = host.OpenRoot(std::make_unique<RecordingModal>(2, secondStats));
        REQUIRE((result.HasError()));
        REQUIRE((result.ErrorValue().code.Value() == "editor.modal_host.busy"));
    }

    TEST_CASE("Close Requested During Update Is Deferred Until The Frame Boundary", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats stats{.requestCloseOnUpdate = true};
        EditorModalHost host(events, input);

        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, stats)).HasValue()));
        host.OnUpdate(0.0F);

        REQUIRE((stats.openCalls == 1));
        REQUIRE((stats.remainedOpenAfterUpdateCloseRequest));
        REQUIRE((stats.closeCalls == 1));
        REQUIRE((!host.HasOpenModal()));
    }

    TEST_CASE("Close Requested During Draw Is Deferred Until The Draw Boundary", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats stats{.requestCloseOnDraw = true};
        EditorModalHost host(events, input);

        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, stats)).HasValue()));
        host.OnUpdate(0.0F);
        host.Draw();

        REQUIRE((stats.openCalls == 1));
        REQUIRE((stats.drawCalls == 1));
        REQUIRE((stats.closeCalls == 1));
    }

    TEST_CASE("Top And Scope Restore Only After Deferred Close Boundary", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats stats;
        EditorModalHost host(events, input);
        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, stats)).HasValue()));
        host.OnUpdate(0.0F);

        REQUIRE((host.RequestClose(ModalId{1}, ModalCloseReason::Cancelled).HasValue()));
        REQUIRE((host.TopModalId() == ModalId{1}));
        REQUIRE((host.InteractionScope().kind == EditorInteractionScopeKind::Modal));

        host.OnUpdate(0.0F);
        REQUIRE((!host.TopModalId().has_value()));
        REQUIRE((host.InteractionScope().kind == EditorInteractionScopeKind::Workspace));
    }

    TEST_CASE("A repeated child close cannot release its parent's workspace input gate", "[unit][editor][input]") {
        Input::InputService input;
        input.BeginFrame(1);
        static_cast<void>(input.CommitFrame());
        auto workspace = input.Router().PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
        EditorDataBus events;
        ModalStats parent, child;
        EditorModalHost host(events, input.Router());
        REQUIRE(host.OpenRoot(std::make_unique<RecordingModal>(1, parent)).HasValue());
        host.OnUpdate(0.0F);
        REQUIRE(host.PushChild(ModalId{1}, std::make_unique<RecordingModal>(2, child)).HasValue());
        host.OnUpdate(0.0F);
        child.requestCloseOnDraw = true;
        REQUIRE(host.RequestClose(ModalId{2}, ModalCloseReason::Completed).HasValue());
        host.Draw();
        CHECK(child.closeCalls == 1);
        CHECK(child.closeReason == ModalCloseReason::Completed);
        CHECK(parent.closeCalls == 0);
        CHECK(host.InteractionScope().modalId == ModalId{1});
        input.BeginFrame(2);
        static_cast<void>(input.CommitFrame());
        CHECK_FALSE(input.Router().IsContextActive(workspace));
    }

    TEST_CASE("A pending child and parent close cannot claim the same input boundary", "[unit][editor][input]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats parent, child;
        EditorModalHost host(events, input);
        REQUIRE(host.OpenRoot(std::make_unique<RecordingModal>(1, parent)).HasValue());
        host.OnUpdate(0.0F);
        const auto openChild = [&] {
            return host.PushChild(ModalId{1}, std::make_unique<RecordingModal>(2, child));
        };
        const auto closeParent = [&] {
            return host.RequestClose(ModalId{1}, ModalCloseReason::Cancelled);
        };
        SECTION("a queued child cannot inherit a close for its parent") {
            REQUIRE(openChild().HasValue());
            const auto close = closeParent();
            REQUIRE(close.HasError());
            CHECK(close.ErrorValue().code.Value() == "editor.modal_host.busy");
            host.Draw();
            CHECK(host.TopModalId() == ModalId{2});
            CHECK(child.closeCalls == 0);
        }
        SECTION("a closing parent cannot adopt a new child") {
            REQUIRE(closeParent().HasValue());
            const auto open = openChild();
            REQUIRE(open.HasError());
            CHECK(open.ErrorValue().code.Value() == "editor.modal_host.busy");
            host.Draw();
            CHECK_FALSE(host.HasOpenModal());
            CHECK(child.openCalls == 0);
        }
    }

    TEST_CASE("Only Current Top Modal May Push A Child", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats rootStats;
        ModalStats rejectedStats;
        ModalStats childStats;
        EditorModalHost host(events, input);
        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, rootStats)).HasValue()));
        host.OnUpdate(0.0F);

        const Result<void> invalid = host.PushChild(ModalId{2}, std::make_unique<RecordingModal>(3, rejectedStats));
        REQUIRE((invalid.HasError()));
        REQUIRE((invalid.ErrorValue().code.Value() == "editor.modal_host.parent_not_top"));

        REQUIRE((host.PushChild(ModalId{1}, std::make_unique<RecordingModal>(2, childStats)).HasValue()));
        host.OnUpdate(0.0F);
        REQUIRE((host.TopModalId() == ModalId{2}));
    }

    TEST_CASE("Child Push Commits At The Next Host Frame Boundary", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats rootStats;
        ModalStats childStats;
        EditorModalHost host(events, input);

        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, rootStats)).HasValue()));
        host.OnUpdate(0.0F);
        REQUIRE((host.PushChild(ModalId{1}, std::make_unique<RecordingModal>(2, childStats)).HasValue()));

        REQUIRE((host.TopModalId() == ModalId{1}));
        REQUIRE((host.InteractionScope().modalId == ModalId{1}));
        REQUIRE((childStats.openCalls == 0));

        host.OnUpdate(0.0F);
        REQUIRE((host.TopModalId() == ModalId{2}));
        REQUIRE((host.InteractionScope().modalId == ModalId{2}));
        REQUIRE((childStats.openCalls == 1));
    }

    TEST_CASE("Force Detach Closes Each Modal Once And Does Not Repeat Callbacks", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats rootStats;
        ModalStats childStats;
        EditorModalHost host(events, input);

        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, rootStats)).HasValue()));
        host.OnUpdate(0.0F);
        REQUIRE((host.PushChild(ModalId{1}, std::make_unique<RecordingModal>(2, childStats)).HasValue()));
        host.OnUpdate(0.0F);

        host.ForceDetachAllForShutdown();
        REQUIRE((rootStats.closeCalls == 1));
        REQUIRE((childStats.closeCalls == 1));
        REQUIRE((!host.HasOpenModal()));
        REQUIRE((host.InteractionScope().kind == EditorInteractionScopeKind::Workspace));

        host.ForceDetachAllForShutdown();
        REQUIRE((rootStats.closeCalls == 1));
        REQUIRE((childStats.closeCalls == 1));
    }

    TEST_CASE("Orderly Shutdown Is Synchronous Idempotent And Stops New Requests", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats stats;
        ModalStats rejected;
        EditorModalHost host(events, input);
        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, stats)).HasValue()));
        host.OnUpdate(0.0F);

        REQUIRE((host.RequestCloseAllForShutdown().HasValue()));
        REQUIRE((stats.closeCalls == 1));
        REQUIRE((stats.closeReason == ModalCloseReason::ApplicationShutdown));
        REQUIRE((!host.HasOpenModal()));
        REQUIRE((host.RequestCloseAllForShutdown().HasValue()));
        REQUIRE((stats.closeCalls == 1));

        const Result<void> openAfterShutdown = host.OpenRoot(std::make_unique<RecordingModal>(2, rejected));
        REQUIRE((openAfterShutdown.HasError()));
        REQUIRE((openAfterShutdown.ErrorValue().code.Value() == "editor.modal_host.busy"));
    }

    TEST_CASE("Modal host dispatches replacements without storing a registry on a modal", "[editor][live-ui][unit]") {
        EditorDataBus events;
        Horo::Input::InputRouter input;
        EditorModalHost host{events, input};
        ModalRegistry registry;
        auto owned = std::make_unique<ReloadableModal>();
        auto *modal = owned.get();
        REQUIRE(host.OpenRoot(std::move(owned)).HasValue());
        host.Draw(&registry);
        REQUIRE(modal->calls == 10);
        host.Draw();
        REQUIRE(modal->calls == 11);
        modal->fail = true;
        REQUIRE_THROWS_AS(host.Draw(&registry), std::runtime_error);
        REQUIRE(modal->calls == 21);
        modal->fail = false;
        host.Draw();
        REQUIRE(modal->calls == 22);
    }

    TEST_CASE("Denied Shutdown Keeps The Modal And Host Usable", "[unit][editor]") {
        EditorDataBus events;
        Input::InputRouter input;
        ModalStats stats{.allowShutdown = false};
        EditorModalHost host(events, input);
        REQUIRE((host.OpenRoot(std::make_unique<RecordingModal>(1, stats)).HasValue()));
        host.OnUpdate(0.0F);

        const Result<void> shutdown = host.RequestCloseAllForShutdown();
        REQUIRE((shutdown.HasError()));
        REQUIRE((shutdown.ErrorValue().code.Value() == "editor.modal_host.close_denied"));
        REQUIRE((host.HasOpenModal()));
        REQUIRE((stats.closeCalls == 0));
        REQUIRE((host.RequestClose(ModalId{1}, ModalCloseReason::Cancelled).HasValue()));
        host.OnUpdate(0.0F);
        REQUIRE((stats.closeCalls == 1));
    }
}  // namespace
