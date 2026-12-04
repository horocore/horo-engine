#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "editor/modals/packages/PackageModal.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Application {
    class PackageApplication;
}

namespace Horo::Packages {
    class PackageLifecycleService;
    class PackagePublisherVerificationService;
}

namespace {
    using namespace Horo;
    using namespace Horo::Application;
    using namespace Horo::Editor;

    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<PackageApplication>);
    static_assert(!CompleteType<Packages::PackageLifecycleService>);
    static_assert(!CompleteType<Packages::PackagePublisherVerificationService>);

    /** @brief Composed operation authority for the offscreen presentation. */
    class RecordingPackageOperations final : public IPackageOperationAccess {
    public:
        std::optional<PackageOperationSnapshot> current;
        std::optional<PackageOperationId> cancelled;
        std::vector<PackageOperationKind> requests;

        Result<PackageOperationId> Restore(const CancellationToken &) override {
            return Submit(PackageOperationKind::Restore);
        }
        Result<PackageOperationId> Install(const CancellationToken &) override {
            return Submit(PackageOperationKind::Install);
        }
        Result<PackageOperationId> Activate(std::span<const Packages::EnabledPackageExtension>, const CancellationToken &) override {
            return Submit(PackageOperationKind::Activate);
        }
        Result<PackageOperationId> ActivateModules(std::span<const Packages::EnabledPackageModule>, const CancellationToken &) override {
            return Submit(PackageOperationKind::Activate);
        }
        Result<PackageOperationId> Disable(const CancellationToken &) override {
            return Submit(PackageOperationKind::Disable);
        }
        Result<std::optional<PackageOperationSnapshot>> Current() const override {
            return Result<std::optional<PackageOperationSnapshot>>::Success(current);
        }
        Result<std::shared_ptr<const PackagePlanSnapshot>> Plan() const override {
            return Result<std::shared_ptr<const PackagePlanSnapshot>>::Success(plan_);
        }
        Result<Packages::PackageRemovalGraphPreview> PreviewRemoval(const Packages::HoroPackageId &) const override {
            return Result<Packages::PackageRemovalGraphPreview>::Success({});
        }
        Result<PackageRemovalPreview> InspectRemoval(const Packages::HoroPackageId &) const override {
            return Result<PackageRemovalPreview>::Success({});
        }
        Result<PackageOperationId> Remove(const Packages::HoroPackageId &, const std::shared_ptr<const PackagePlanSnapshot> &,
                                          const CancellationToken &) override {
            return Submit(PackageOperationKind::Remove);
        }
        Result<void> RequestCancel(const PackageOperationId operation) override {
            cancelled = operation;
            return Result<void>::Success();
        }

    private:
        /** @brief Records one command and publishes its exact outstanding identity. */
        Result<PackageOperationId> Submit(const PackageOperationKind kind) {
            requests.push_back(kind);
            current = PackageOperationSnapshot{.id = {requests.size()}, .kind = kind};
            return Result<PackageOperationId>::Success(current->id);
        }

        std::shared_ptr<const PackagePlanSnapshot> plan_ = std::make_shared<const PackagePlanSnapshot>();
    };
}  // namespace

TEST_CASE("Package modal sessions route typed commands through the exact current opening", "[editor][packages][modal]") {
    const auto service = std::make_shared<RecordingPackageOperations>();
    PackageModalSession session{service};
    const auto first = session.Open();
    REQUIRE(first.HasValue());
    const auto install = session.Submit(first.Value(), PackageOperationKind::Install);
    REQUIRE(install.HasValue());
    REQUIRE(session.Refresh(first.Value()).HasValue());
    REQUIRE(session.Operation());
    CHECK(session.Operation()->id == install.Value());
    CHECK(session.Close(first.Value()).HasValue());
    CHECK_FALSE(service->cancelled);

    const auto second = session.Open();
    REQUIRE(second.HasValue());
    CHECK(session.Submit(first.Value(), PackageOperationKind::Restore).HasError());
    CHECK(session.Cancel(first.Value()).HasError());
    CHECK(service->requests == std::vector{PackageOperationKind::Install});
    CHECK(session.Cancel(second.Value()).HasValue());
    CHECK(service->cancelled == install.Value());
}

TEST_CASE("Package evidence keeps the canonical publisher grammar and byte ceiling", "[packages][publisher]") {
    const auto identity = Packages::PackagePublisherId::Parse("com.example-team");
    REQUIRE(identity.HasValue());
    CHECK(identity.Value().Value() == "com.example-team");
    CHECK(Packages::PackagePublisherId::Parse(std::string(255, 'a')).HasValue());
    CHECK(Packages::PackagePublisherId::Parse(std::string(256, 'a')).HasError());
    CHECK(Packages::PackagePublisherId::Parse("com..example").HasError());
    CHECK(Packages::PackagePublisherId::Parse("com.Example").HasError());
}

TEST_CASE("Package modal draws a retained removal and shutdown cancels its exact operation", "[editor][packages][render]") {
    Tests::EditorGuiContextFixture fixture{{320.0F, 640.0F}};
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/tr-TR.json"));
    REQUIRE(fixture.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(fixture.localization.ActivatePrepared());
    const auto service = std::make_shared<RecordingPackageOperations>();
    const PackageOperationId removal{17};
    service->current = PackageOperationSnapshot{.id = removal, .kind = PackageOperationKind::Remove,
                                                .phase = PackageOperationPhase::Removing};
    EditorModalHost host{fixture.editorEvents, fixture.input};
    auto modal = std::make_unique<PackageModal>(fixture.context, [service] {
        return Result<std::shared_ptr<IPackageOperationAccess>>::Success(service);
    }, false);
    auto *state = modal.get();
    REQUIRE(host.OpenRoot(std::move(modal)).HasValue());
    fixture.imgui.BeginFrame();
    host.Draw();
    fixture.imgui.EndFrame();
    REQUIRE(ImGui::GetDrawData());
    CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    CHECK(state->CanClose(ModalCloseReason::Cancelled) == CloseDecision::Deny);
    CHECK(service->requests.empty());
    CHECK_FALSE(service->cancelled);
    REQUIRE(host.RequestCloseAllForShutdown().HasValue());
    CHECK(service->cancelled == removal);
}
