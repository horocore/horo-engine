#pragma once

#include "Horo/Cinematic/CameraCutRuntime.h"
#include "Horo/Cinematic/SequencePackage.h"
#include "Horo/Cinematic/SequenceScene.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace SequenceReplay {
    using namespace Horo;
    using namespace Horo::Cinematic;

    template <typename T> T Require(Result<T> result) {
        if (result.HasError())
            throw std::runtime_error(result.ErrorValue().message);
        return std::move(result).Value();
    }

    inline Assets::AssetId Identity() {
        return Require(Assets::AssetId::Parse("00000000-0000-0000-0000-000000000075"));
    }

    inline Assets::AssetId ParentIdentity() {
        return Require(Assets::AssetId::Parse("00000000-0000-0000-0000-000000000076"));
    }

    inline AssetCookTargetId Target() {
        return Require(AssetCookTargetId::Parse("headless-null"));
    }

    inline Runtime::RuntimeSceneDefinition CameraScene() {
        Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{1}, Runtime::SceneDefinitionRevision{1}};
        for (const auto id : {1U, 2U}) {
            Runtime::RuntimeEntityDefinition entity;
            entity.object = Runtime::SceneObjectId{id};
            entity.localTransform.translation.x = static_cast<float>(id * 10);
            entity.components.camera = Runtime::CameraComponent{};
            builder.Add(entity);
        }
        return Require(std::move(builder).Build());
    }

    /** @brief Publish the actual camera proposal at each seek, keeping borrowed owners at stable addresses. */
    class CameraReplay final {
    public:
        CameraReplay(const SequenceAsset &asset, Runtime::CameraViewDomain domain)
            : camera_(Require(Runtime::CameraService::Create({{1, 1}, scene_->View().RuntimeId(), domain}))) {
            auto plan = Require(BuildSequenceCameraPlan(asset, {{1, 1}, {1, 1}}, 0));
            const CameraCutActivation cuts{plan.bindings, 11, CameraCutEndPolicy::HoldLastUntilPlayerEnd, 1, {1, 1}};
            playback_.emplace(
                Require(CinematicCameraPlayback::Activate(runtime_, camera_, std::move(plan.activation), cuts, scene_->View())));
            Require(runtime_.Play(playback_->Player()));
        }

        CameraReplay(const CameraReplay &) = delete;
        CameraReplay &operator=(const CameraReplay &) = delete;

        float Seek(std::uint32_t local) {
            Require(runtime_.Seek(playback_->Player(), local));
            const auto published = playback_->Publish(scene_->View());
            if (published.HasError())
                throw std::runtime_error(published.ErrorValue().message);
            const auto selection = Require(camera_.Commit(++frame_, scene_->View(), std::nullopt));
            const auto x = selection.selected.values.position.x;
            if (x != (local >= 5 && local < 10 ? 20.0F : 10.0F))
                throw std::runtime_error("Incorrect camera at a nested frame boundary");
            return x;
        }

    private:
        std::unique_ptr<Runtime::RuntimeScene> scene_{Require(Runtime::RuntimeScene::Create(CameraScene(), Runtime::SceneRuntimeId{1}))};
        CinematicRuntimeService runtime_{Require(CinematicRuntimeService::Create({{1, 1}}))};
        Runtime::CameraService camera_;
        std::optional<CinematicCameraPlayback> playback_;
        std::uint64_t frame_{};
    };

    /** @brief The 48 fps parent lasts 21 frames. Each odd frame holds the preceding 24 fps pose. */
    inline void VerifyFrame(const SequenceAsset &asset, const CompositeClipPlan *plan, CameraReplay &camera, std::uint32_t parentFrame) {
        const auto expected = parentFrame / 2;
        auto local = expected;
        if (plan) {
            std::array<CompositeClipSlot, 1> slots{};
            if (plan->Sample(parentFrame, slots).HasError() || !slots.front().sample)
                throw std::runtime_error("Missing nested take");
            const auto &sample = *slots.front().sample;
            if (sample.reference.asset != asset.Data().asset || sample.frame != expected)
                throw std::runtime_error("Mounted take selected the wrong asset or frame");
            local = sample.frame;
        }
        const auto pose = Require(SampleSequenceObject(asset, 7, {}, local));
        if (!pose.local || !pose.lightIntensity || pose.local->translation.x != static_cast<float>(expected) || *pose.lightIntensity != 3)
            throw std::runtime_error("Sequence pose did not match the recorded take");
        std::cout << parentFrame << ' ' << local << ' ' << pose.local->translation.x << ' ' << *pose.lightIntensity << ' '
                  << camera.Seek(local) << '\n';
    }

    /** @brief Traverse every parent sample in both directions, then seek across the endpoints and interior. */
    inline void Replay(const SequenceAsset &asset, Runtime::CameraViewDomain domain, const CompositeClipPlan *plan = nullptr) {
        CameraReplay camera(asset, domain);
        constexpr std::uint32_t frameCount = 21;
        for (std::uint32_t frame = 0; frame < frameCount; ++frame)
            VerifyFrame(asset, plan, camera, frame);
        for (auto remaining = frameCount; remaining > 0; --remaining)
            VerifyFrame(asset, plan, camera, remaining - 1);
        for (const auto frame : {0U, 10U, 20U, 6U, 0U})
            VerifyFrame(asset, plan, camera, frame);
    }
}  // namespace SequenceReplay
