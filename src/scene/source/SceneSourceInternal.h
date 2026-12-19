#pragma once

#include "PhysicsReferenceValidation.h"

/**
 * @file SceneSourceInternal.h
 * @brief Non-installed canonical Scene codec bridge; no editor or runtime activation dependency.
 */

#include "CanonicalJsonWriter.h"
#include "Horo/Scene/SceneSource.h"
#include "SceneSourceFiles.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::SceneSource::Detail {
    using PrimitiveMeshDescriptor = Runtime::PrimitiveMeshDescriptor;
    using Json = nlohmann::json;
    using WireJson = JsonEncoding::Detail::CanonicalJsonValue<true>;

    inline constexpr std::uint32_t kSceneSchemaVersion = 1;
    inline constexpr std::uint32_t kCharacterSceneSchemaVersion = 2;
    inline constexpr std::uint32_t kNavigationSourceSceneSchemaVersion = 3;
    inline constexpr std::uint32_t kAnimationSceneSchemaVersion = 4;
    inline constexpr std::uint32_t kUiCanvasSceneSchemaVersion = 5;
    inline constexpr std::uint32_t kChildSceneSchemaVersion = 6;
    inline constexpr std::uint32_t kHierarchySceneSchemaVersion = 7;

    [[nodiscard]] WireJson HierarchyJson(const std::vector<Prefab::PrefabHierarchyDelta> &edits);
    [[nodiscard]] Result<std::vector<Prefab::PrefabHierarchyDelta>> ParseHierarchy(const Json &input);
    inline constexpr std::string_view kActivatedSceneMode = "activated";
    inline constexpr std::size_t kMaximumSceneObjects = 100'000;

    [[nodiscard]] WireJson Vec2Json(Math::Vec2 value);
    [[nodiscard]] WireJson Vec3Json(Math::Vec3 value);
    [[nodiscard]] WireJson QuaternionJson(Math::Quaternion value);
    [[nodiscard]] WireJson TransformJson(const Math::Transform &value);

    [[nodiscard]] Result<Math::Vec2> ParseVec2(const Json &value);
    [[nodiscard]] Result<Math::Vec3> ParseVec3(const Json &value);
    [[nodiscard]] Result<Math::Quaternion> ParseQuaternion(const Json &value);
    [[nodiscard]] Result<Math::Transform> ParseTransform(const Json &value);

    [[nodiscard]] bool HasFields(const Json &value, std::initializer_list<std::string_view> fields);
    [[nodiscard]] bool HasUnsignedFields(const Json &value, std::initializer_list<std::string_view> fields);
    [[nodiscard]] bool AllSucceeded(std::initializer_list<bool> results);

    [[nodiscard]] Result<PrimitiveMeshDescriptor> ParsePrimitive(const Json &value);
    [[nodiscard]] WireJson PrimitiveJson(const PrimitiveMeshDescriptor &descriptor);

    [[nodiscard]] WireJson BehaviorFieldValueJson(const Gameplay::BehaviorFieldValue &value);
    [[nodiscard]] Result<Gameplay::BehaviorFieldValue> ParseBehaviorFieldValue(const Json &value);
    [[nodiscard]] Result<Audio::AudioSoundReference> ParseAudioSoundReference(const Json &value);

    [[nodiscard]] Result<Runtime::NavigationSurfaceComponent> ParseNavigationSurface(const Json &value);
    /** @brief Decodes bounded explicit collider/source policy without assigning implicit area or filter values. */
    [[nodiscard]] Result<std::vector<Runtime::NavigationSourceComponent>> ParseNavigationSources(const Json &value);
    [[nodiscard]] Result<Runtime::NavigationRegionComponent> ParseNavigationRegion(const Json &value);
    [[nodiscard]] Result<Runtime::NavigationModifierComponent> ParseNavigationModifier(const Json &value);
    [[nodiscard]] Result<Runtime::NavigationLinkComponent> ParseNavigationLink(const Json &value);
    [[nodiscard]] Result<Runtime::NavigationAgentComponent> ParseNavigationAgent(const Json &value);
    [[nodiscard]] Result<AI::AiAgentComponent> ParseAiAgent(const Json &value);
    [[nodiscard]] Result<AI::AiControllerComponent> ParseAiController(const Json &value);

    [[nodiscard]] Result<Runtime::CharacterControllerComponent> ParseCharacterController(const Json &value);
    void AppendCharacterController(WireJson &value, const Runtime::CharacterControllerComponent &component);

    [[nodiscard]] Result<Runtime::RigidBodyComponent> ParseRigidBody(const Json &value);
    [[nodiscard]] Result<std::vector<Runtime::ColliderComponent>> ParseColliders(
        const Json &value,
        Runtime::PhysicsValidationDetail::BodyReferenceDomain domain = Runtime::PhysicsValidationDetail::BodyReferenceDomain::Scene);
    [[nodiscard]] Result<std::vector<Runtime::PhysicsConstraintComponent>> ParsePhysicsConstraints(
        const Json &value,
        Runtime::PhysicsValidationDetail::BodyReferenceDomain domain = Runtime::PhysicsValidationDetail::BodyReferenceDomain::Scene);
    [[nodiscard]] Result<std::vector<Gameplay::BehaviorComponent>> ParseBehaviors(const Json &value);

    /** @brief Strict inert animation binding codec shared by Scene, cooked Scene and prefab projection. */
    [[nodiscard]] Result<Animation::AnimationAuthoringComponent> ParseAnimationComponent(const Json &value);
    void AppendAnimationComponent(WireJson &value, const Animation::AnimationAuthoringComponent &component);

    [[nodiscard]] WireJson ComponentsJson(const SceneObjectComponentSet &components);
    void AppendPhysicsComponents(WireJson &value, const SceneObjectComponentSet &components);
    [[nodiscard]] Result<SceneObjectComponentSet> ParseComponents(
        const Json &value, std::size_t &recognized,
        Runtime::PhysicsValidationDetail::BodyReferenceDomain domain = Runtime::PhysicsValidationDetail::BodyReferenceDomain::Scene);

    using ParsedScene = SceneSourceDocument;
    [[nodiscard]] WireJson SceneJson(const SceneSourceView &snapshot);
    /** @brief Codec opt-in only, never project authority or activation permission. */
    enum class SceneChildReadMode : std::uint8_t {
        Reject,
        Activated,
    };
    [[nodiscard]] Result<ParsedScene> ParseScene(std::string_view contents, SceneChildReadMode mode);

    /** @brief Encode exact inert generation evidence without activating its producer. */
    [[nodiscard]] WireJson SceneGeneratedOwnershipJson(const SceneGeneratedOwnership &value);
    /** @brief Decode optional bounded generation metadata through the Scene codec. */
    [[nodiscard]] Result<std::optional<SceneGeneratedOwnership>> ParseSceneGeneratedOwnership(const Json &object);
}  // namespace Horo::SceneSource::Detail
