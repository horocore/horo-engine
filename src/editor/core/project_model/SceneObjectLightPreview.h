#pragma once

/** @file SceneObjectLightPreview.h @brief Detached editor viewport authored light override. */

#include "EditorSceneObjectId.h"
#include "Horo/Runtime/Scene/LightComponent.h"

#include <algorithm>
#include <memory>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Horo::Editor {
    /** @brief One transient Light-component override keyed by stable scene-object identity. */
    struct SceneObjectLightPreview {
        SceneObjectId object;
        Runtime::LightComponent light;

        [[nodiscard]] constexpr bool operator==(const SceneObjectLightPreview &) const noexcept = default;
    };

    /** @brief Immutable overlay shared by viewport state and extraction. Keep inspector edits inline. */
    class SceneLightPreviewSet final {
    public:
        explicit SceneLightPreviewSet(SceneObjectLightPreview light) : values_(std::move(light)) {}

        explicit SceneLightPreviewSet(std::vector<SceneObjectLightPreview> lights) {
            std::ranges::sort(lights, {}, &SceneObjectLightPreview::object);
            values_ = std::make_shared<const std::vector<SceneObjectLightPreview>>(std::move(lights));
        }

        /** @brief Borrow the identity-ordered values for synchronous validation or extraction. */
        [[nodiscard]] std::span<const SceneObjectLightPreview> Values() const noexcept {
            if (const auto *light = std::get_if<SceneObjectLightPreview>(&values_))
                return {light, 1};
            const auto &batch = std::get<Batch>(values_);
            return batch ? std::span<const SceneObjectLightPreview>{*batch} : std::span<const SceneObjectLightPreview>{};
        }

        [[nodiscard]] bool operator==(const SceneLightPreviewSet &other) const noexcept {
            return std::ranges::equal(Values(), other.Values());
        }

        [[nodiscard]] bool operator==(const SceneObjectLightPreview &other) const noexcept {
            return Values().size() == 1 && Values().front() == other;
        }

    private:
        using Batch = std::shared_ptr<const std::vector<SceneObjectLightPreview>>;
        std::variant<SceneObjectLightPreview, Batch> values_;
    };
}  // namespace Horo::Editor
