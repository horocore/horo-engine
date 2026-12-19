#pragma once
#include "EditorPlaySavePhysicsContent.h"
#include "Horo/Runtime/Save/SaveCaptureSnapshot.h"
#include "PhysicsStateSaveContract.h"
#include "ScenePhysicsHost.h"

#include <type_traits>

namespace Horo::Application::Internal {
    struct PlaySaveCharacterRecord final : Runtime::ICanonicalRestorePreparedState {
        std::vector<std::byte> bytes;
        std::uint64_t revision{};
        std::optional<Character::CharacterCheckpointHeaderV1> expected;
        std::weak_ptr<Physics::Detail::PreparedPhysicsSceneRestore> prepared;
        const Runtime::ICanonicalRestorePreparedState *dependency{};
    };

    class PlaySavePhysicsServices;
    class PlaySavePhysicsRestoreFence;

    /** @brief Exact actual captured Physics coverage, not a bool/native-ready claim from schema metadata. */
    class PlaySavePhysicsCaptureCoverage final {
        friend class PlaySavePhysicsServices;

    public:
        /** @brief Checks a Scene borrow synchronously without retaining Scene storage.
         * @param scene Owner-thread view read only during this call. @return True for the exact current captured provenance.
         */
        [[nodiscard]] bool CoversCharacters(const Runtime::RuntimeSceneView &) const noexcept;
        [[nodiscard]] bool Matches(const Runtime::RuntimeSceneView &scene) const noexcept;

    private:
        std::weak_ptr<PlaySavePhysicsServices> owner_;
        Runtime::RuntimeSaveCaptureProvenance provenance_;
    };

    struct PlaySavePhysicsPolicy final {
        Physics::Detail::SceneStateStoragePolicy state;
        PlaySavePhysicsContentLimits content;
        std::size_t maximumWireBytes{};
    };

    /** @brief Explicit app-owned adapter over the EXISTING Scene Physics observer, not a provider registry or world owner.
     * Host retains this object and all borrowed Scene/native services until RuntimeSaveSession workers/delegate actually settle.
     * Workers never invoke these owner-only methods. CloseCapture releases only this adapter's opaque reader/configuration refs.
     */
    class PlaySavePhysicsServices final : public std::enable_shared_from_this<PlaySavePhysicsServices> {
        friend class PlaySavePhysicsCaptureCoverage;

        /** @brief Factory-only owned input; policy validation precedes shared allocation and no caller borrow survives it. */
        class ConstructionInput final {
            friend class PlaySavePhysicsServices;

            explicit ConstructionInput(const PlaySavePhysicsPolicy &requested) noexcept : policy_(requested) {}

            PlaySavePhysicsPolicy policy_;
        };

        static_assert(!std::is_aggregate_v<ConstructionInput>);
        static_assert(std::is_nothrow_copy_constructible_v<PlaySavePhysicsPolicy>);

    public:
        /** @brief Retains the factory's validated policy independently of its synchronous construction input.
         * @param native Existing native Scene authority. @param scenes Existing canonical Scene owner.
         * @param input Private factory input owning the already validated policy snapshot.
         */
        PlaySavePhysicsServices(ScenePhysicsHost &native, Runtime::RuntimeSceneService &scenes, const ConstructionInput &input) noexcept;
        /** @brief Admits one owned policy snapshot before constructing the Scene/native adapter.
         * @param native Existing native Scene authority. @param scenes Existing canonical Scene owner.
         * @param requested Policy copied before validation and retained independently by the service.
         * @return The adapter or the original typed invalid-policy/allocation failure.
         */
        [[nodiscard]] static Result<std::shared_ptr<PlaySavePhysicsServices>> Create(ScenePhysicsHost &native,
                                                                                     Runtime::RuntimeSceneService &scenes,
                                                                                     const PlaySavePhysicsPolicy &requested);
        /** @brief Same-owner published tick readiness; never performs a tick or derives readiness from metadata. */
        [[nodiscard]] Result<bool> CaptureReady() const;
        [[nodiscard]] std::shared_ptr<Runtime::ICanonicalStateAdapter> BindCharacters();

        [[nodiscard]] Result<void> PrepareCapture(const Runtime::PersistentEntityIdentityMap &);
        [[nodiscard]] Result<PlaySavePhysicsCaptureCoverage> CaptureCoverage(const Runtime::CanonicalCaptureContext &);
        [[nodiscard]] Result<Runtime::CanonicalCaptureDisposition> Capture(const Runtime::CanonicalCaptureContext &,
                                                                           Runtime::ICanonicalCaptureSink &);
        /** @brief Copies the context and Scene view before accessing native or content providers.
         * @param source Exact decoded chunk owner. @param contextInput Caller restore descriptor copied synchronously.
         * @param sceneInput Scene-view descriptor copied synchronously; the receipt retains its own copy.
         * @return Receipt retaining its existing restore-bundle identity borrow, or typed admission/native failure.
         */
        [[nodiscard]] Result<std::unique_ptr<Runtime::IStagedRestoreParticipant>> StageRestore(
            std::shared_ptr<const std::vector<std::byte>> source, const Runtime::StagedRestoreContext &contextInput,
            const Runtime::RuntimeSceneView &sceneInput, const Runtime::PersistentEntityIdentityMap &, const CancellationToken &,
            std::shared_ptr<PlaySavePhysicsRestoreFence>, std::shared_ptr<PlaySaveCharacterRecord> = {});
        void CloseCapture() noexcept;
        [[nodiscard]] std::size_t RetainedPayloadBytes() const noexcept;

    private:
        [[nodiscard]] Result<void> ValidateCaptureScene(const Runtime::CanonicalCaptureContext &) const;
        [[nodiscard]] Result<void> EnsureCapture(const Runtime::CanonicalCaptureContext &);
        [[nodiscard]] bool MatchesCapture(const Runtime::RuntimeSceneView &, const Runtime::RuntimeSaveCaptureProvenance &) const noexcept;
        ScenePhysicsHost &native_;
        Runtime::RuntimeSceneService &scenes_;
        PlaySavePhysicsPolicy policy_;
        const std::thread::id owner_{std::this_thread::get_id()};
        std::shared_ptr<const PlaySavePhysicsContent> content_;
        std::shared_ptr<Physics::Detail::PreparedPhysicsSceneCapture> capture_;
        std::optional<Runtime::RuntimeSaveCaptureProvenance> provenance_;
        Physics::PhysicsStateSnapshotLease snapshot_;
        bool characters_{};
        std::optional<Physics::Detail::CharacterSaveProfile> profile_;
        std::shared_ptr<const Physics::Detail::CharacterSaveCut> cut_;
    };

    /** @brief Installed before QueuePreparation. Actual receipt fills it once; final native check is delegated only at the real late gate.
     */
    class PlaySavePhysicsRestoreFence final : public Runtime::IStagedRestoreFinalPublicationCheck {
    public:
        [[nodiscard]] Result<void> Install(std::shared_ptr<Physics::Detail::PreparedPhysicsSceneRestore>);
        void Clear(const std::shared_ptr<Physics::Detail::PreparedPhysicsSceneRestore> &) noexcept;
        [[nodiscard]] Result<void> ValidateAndArm() override;

    private:
        const std::thread::id owner_{std::this_thread::get_id()};
        std::shared_ptr<Physics::Detail::PreparedPhysicsSceneRestore> prepared_;
    };

    /** @brief The actual registered Physics capture adapter; source-only metadata cannot construct one. */
    class PlaySavePhysicsCapture final : public Runtime::ICanonicalStateAdapter {
    public:
        explicit PlaySavePhysicsCapture(std::shared_ptr<PlaySavePhysicsServices> services) : services_(std::move(services)) {}

        [[nodiscard]] Result<Runtime::CanonicalCaptureDisposition> Capture(const Runtime::CanonicalCaptureContext &context,
                                                                           Runtime::ICanonicalCaptureSink &sink) const override {
            return services_->Capture(context, sink);
        }

    private:
        std::shared_ptr<PlaySavePhysicsServices> services_;
    };
}  // namespace Horo::Application::Internal
