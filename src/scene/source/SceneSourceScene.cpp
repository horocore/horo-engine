#include "Horo/Prefab/PrefabValueOverrides.h"
#include "JsonUtils.h"
#include "SceneSourceInternal.h"

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>

namespace Horo::SceneSource::Detail {
    namespace {
        /** @brief Empties the depth-admitted DOM before flattening destruction; checked-iterator proxy allocations remain STL-specific. */
        void ClearSceneJson(Json &value) noexcept {
            if (value.is_structured())
                for (auto &child : value)
                    ClearSceneJson(child);
            value.clear();
        }

        /** @brief Owns only the completed, at-most-64-level parse tree; partial parser state remains upstream-owned. */
        struct BoundedSceneJson final {
            Json value;
            BoundedSceneJson() = default;
            BoundedSceneJson(const BoundedSceneJson &) = delete;
            BoundedSceneJson &operator=(const BoundedSceneJson &) = delete;
            BoundedSceneJson(BoundedSceneJson &&) = delete;
            BoundedSceneJson &operator=(BoundedSceneJson &&) = delete;

            ~BoundedSceneJson() {
                ClearSceneJson(value);
            }
        };

        /** @brief Selects the minimum envelope required by typed authored features for both writer and reader. */
        std::uint32_t RequiredSceneSchema(const std::span<const SceneObjectSnapshot> objects) {
            if (std::ranges::any_of(objects, [](const auto &object) {
                return object.components.uiCanvas.has_value();
            }))
                return kUiCanvasSceneSchemaVersion;
            if (std::ranges::any_of(objects, [](const auto &object) {
                return object.components.animation.has_value();
            }))
                return kAnimationSceneSchemaVersion;
            bool character{};
            for (const auto &object : objects) {
                if (!object.components.navigationSources.empty())
                    return kNavigationSourceSceneSchemaVersion;
                character = character || object.components.characterController.has_value();
            }
            return character ? kCharacterSceneSchemaVersion : kSceneSchemaVersion;
        }

        /** @brief Checks the full bounded occurrence set before encoding or returning detached source. */
        bool ValidChildReferences(const std::span<const SceneChildReference> children) {
            if (children.size() > Runtime::MaximumActivatedSceneInstances)
                return false;
            std::array<Runtime::SceneInstanceId, Runtime::MaximumActivatedSceneInstances> occurrences{};
            for (std::size_t index = 0; index < children.size(); ++index) {
                const auto &child = children[index];
                if (!child.occurrence.IsValid() || !child.asset.IsValid() || child.mode != Runtime::SceneInstanceMode::Activated)
                    return false;
                occurrences[index] = child.occurrence;
            }
            const auto used = std::span{occurrences}.first(children.size());
            std::ranges::sort(used);
            return std::ranges::adjacent_find(used) == used.end();
        }

        /** @brief Projects complete typed references without changing authored order. */
        WireJson ChildReferencesJson(const std::span<const SceneChildReference> children) {
            if (const auto admitted = ValidateSceneChildReferences(children); admitted.HasError())
                throw std::invalid_argument(admitted.ErrorValue().message);
            WireJson value = WireJson::array();
            for (const auto &child : children)
                value.push_back(WireJson{{"instanceId", child.occurrence.value},
                                         {"sourceAsset", child.asset.ToString()},
                                         {"mode", kActivatedSceneMode}});
            return value;
        }
    }  // namespace

    [[nodiscard]] WireJson SceneJson(const SceneSourceView &snapshot) {
        const auto colorBytes = [](const ScenePreviewColor &rgb) {
            return WireJson::array({rgb[0], rgb[1], rgb[2]});
        };
        WireJson objects = WireJson::array();
        for (const SceneObjectSnapshot &object : snapshot.objects) {
            WireJson value{
                {"id", object.id.value},
                {"parent", object.parent.has_value() ? WireJson(object.parent->value) : WireJson(nullptr)},
                {"name", object.name},
                {"transform", TransformJson(object.localTransform)},
                {"components", ComponentsJson(object.components)},
                {"editor", {{"visible", object.editorState.visible}, {"locked", object.editorState.locked}}},
            };
            if (object.editorState.tint)
                value["editor"]["tint"] = colorBytes(*object.editorState.tint);
            if (object.editorState.background)
                value["editor"]["background"] = colorBytes(*object.editorState.background);
            if (object.editorState.tiledFloor)
                value["editor"]["tiledFloor"] = true;
            value["primitiveMesh"] = object.primitiveMesh.has_value() ? PrimitiveJson(*object.primitiveMesh) : WireJson(nullptr);
            value["meshAsset"] = object.meshAsset.has_value() ? WireJson(object.meshAsset->ToString()) : WireJson(nullptr);
            if (object.generated)
                value["generated"] = SceneGeneratedOwnershipJson(*object.generated);
            objects.push_back(std::move(value));
        }
        bool hasHierarchy{};
        WireJson prefabInstances = WireJson::array();
        for (const ScenePrefabInstance &instance : snapshot.prefabInstances) {
            WireJson value{
                {"instanceId", instance.instanceId.Value()},
                {"sourceAsset", instance.sourcePrefab.Asset().ToString()},
                {"parent", instance.parent.has_value() ? WireJson(instance.parent->value) : WireJson(nullptr)},
                {"rootTransform", TransformJson(instance.rootTransform)},
            };
            if (instance.valueOverrides) {
                const auto limits = Prefab::PrefabLimitProfile::Create({}).Value();
                auto encoded = Prefab::SerializePrefabValueOverrides(*instance.valueOverrides, limits);
                if (encoded.HasError())
                    throw std::invalid_argument("Scene contains invalid prefab value override storage.");
                value["valueOverrides"] = std::move(encoded).Value();
            }
            if (!instance.hierarchyOverrides.empty()) {
                value["hierarchyOverrides"] = HierarchyJson(instance.hierarchyOverrides);
                hasHierarchy = true;
            }
            prefabInstances.push_back(std::move(value));
        }
        const bool hasChildren = !snapshot.childScenes.empty();
        const auto schema = hasChildren ? kChildSceneSchemaVersion : RequiredSceneSchema(snapshot.objects);
        WireJson root{{"schemaVersion", hasHierarchy ? kHierarchySceneSchemaVersion : schema},
                      {"objects", std::move(objects)},
                      {"prefabInstances", std::move(prefabInstances)}};
        if (hasChildren)
            root["childScenes"] = ChildReferencesJson(snapshot.childScenes);
        return root;
    }

    /** @brief Parses an optional authored parent identity. */
    [[nodiscard]] Result<std::optional<SceneObjectId>> ParseSceneObjectParent(const Json &value) {
        if (value["parent"].is_null())
            return Result<std::optional<SceneObjectId>>::Success(std::nullopt);
        if (!value["parent"].is_number_unsigned())
            return Result<std::optional<SceneObjectId>>::Failure(PersistenceError(SceneInvalid, "Scene object parent is invalid."));
        return Result<std::optional<SceneObjectId>>::Success(
            std::optional<SceneObjectId>{SceneObjectId{value["parent"].get<std::uint64_t>()}});
    }

    /** @brief Parses an optional primitive-mesh descriptor. */
    [[nodiscard]] Result<std::optional<PrimitiveMeshDescriptor>> ParseSceneObjectPrimitive(const Json &value) {
        if (value["primitiveMesh"].is_null())
            return Result<std::optional<PrimitiveMeshDescriptor>>::Success(std::nullopt);
        auto parsed = ParsePrimitive(value["primitiveMesh"]);
        if (parsed.HasError())
            return Result<std::optional<PrimitiveMeshDescriptor>>::Failure(parsed.ErrorValue());
        return Result<std::optional<PrimitiveMeshDescriptor>>::Success(std::optional<PrimitiveMeshDescriptor>{std::move(parsed).Value()});
    }

    /** @brief Parses an optional external mesh asset identity. */
    [[nodiscard]] Result<std::optional<Assets::AssetId>> ParseSceneObjectMeshAsset(const Json &value) {
        if (!value.contains("meshAsset") || value["meshAsset"].is_null())
            return Result<std::optional<Assets::AssetId>>::Success(std::nullopt);
        if (!value["meshAsset"].is_string())
            return Result<std::optional<Assets::AssetId>>::Failure(
                PersistenceError(SceneInvalid, "Scene object mesh asset identity is invalid."));
        auto parsed = Assets::AssetId::Parse(value["meshAsset"].get<std::string>());
        if (parsed.HasError())
            return Result<std::optional<Assets::AssetId>>::Failure(
                PersistenceError(SceneInvalid, "Scene object mesh asset identity is invalid."));
        return Result<std::optional<Assets::AssetId>>::Success(std::optional<Assets::AssetId>{std::move(parsed).Value()});
    }

    /** @brief Rejects malformed channels before narrowing JSON integers to bytes. */
    bool ReadPreviewColor(const Json &editor, const char *key, std::optional<ScenePreviewColor> &color) {
        if (!editor.contains(key))
            return true;
        const auto &channels = editor[key];
        if (!channels.is_array() || channels.size() != 3)
            return false;
        for (const auto &channel : channels)
            if (!channel.is_number_unsigned() || channel.get<std::uint64_t>() > 255)
                return false;
        color = channels.get<ScenePreviewColor>();
        return true;
    }

    /** @brief Parses the optional editor visibility, lock and preview state. */
    [[nodiscard]] Result<SceneObjectEditorState> ParseSceneObjectEditorState(const Json &value) {
        if (!value.contains("editor"))
            return Result<SceneObjectEditorState>::Success(SceneObjectEditorState{});
        const Json &editor = value["editor"];
        if (!editor.is_object() || !editor.contains("visible") || !editor["visible"].is_boolean() || !editor.contains("locked") ||
            !editor["locked"].is_boolean())
            return Result<SceneObjectEditorState>::Failure(PersistenceError(SceneInvalid, "Scene object editor state is invalid."));
        SceneObjectEditorState state{.visible = editor["visible"].get<bool>(), .locked = editor["locked"].get<bool>()};
        if (editor.contains("tiledFloor")) {
            if (!editor["tiledFloor"].is_boolean())
                return Result<SceneObjectEditorState>::Failure(PersistenceError(SceneInvalid, "Invalid editor floor pattern."));
            state.tiledFloor = editor["tiledFloor"].get<bool>();
        }
        if (!ReadPreviewColor(editor, "tint", state.tint) || !ReadPreviewColor(editor, "background", state.background))
            return Result<SceneObjectEditorState>::Failure(PersistenceError(SceneInvalid, "Invalid editor preview color."));
        return Result<SceneObjectEditorState>::Success(state);
    }

    [[nodiscard]] Result<SceneObjectSnapshot> ParseSceneObjectSnapshot(const Json &value, bool &unsupportedComponents) {
        unsupportedComponents = false;
        if (!value.is_object() || !value.contains("id") || !value["id"].is_number_unsigned() || !value.contains("name") ||
            !value["name"].is_string() || !value.contains("parent") || !value.contains("transform") || !value.contains("primitiveMesh") ||
            !value.contains("components"))
            return Result<SceneObjectSnapshot>::Failure(PersistenceError(SceneInvalid, "Scene object schema is incomplete."));
        auto transform = ParseTransform(value["transform"]);
        std::size_t recognized{};
        auto components = ParseComponents(value["components"], recognized);
        if (transform.HasError() || components.HasError())
            return Result<SceneObjectSnapshot>::Failure(PersistenceError(SceneInvalid, "Scene object values are invalid."));
        auto parent = ParseSceneObjectParent(value);
        auto primitive = ParseSceneObjectPrimitive(value);
        auto meshAsset = ParseSceneObjectMeshAsset(value);
        auto editorState = ParseSceneObjectEditorState(value);
        auto generated = ParseSceneGeneratedOwnership(value);
        if (parent.HasError())
            return Result<SceneObjectSnapshot>::Failure(parent.ErrorValue());
        if (primitive.HasError())
            return Result<SceneObjectSnapshot>::Failure(primitive.ErrorValue());
        if (meshAsset.HasError())
            return Result<SceneObjectSnapshot>::Failure(meshAsset.ErrorValue());
        if (editorState.HasError())
            return Result<SceneObjectSnapshot>::Failure(editorState.ErrorValue());
        if (generated.HasError())
            return Result<SceneObjectSnapshot>::Failure(generated.ErrorValue());
        unsupportedComponents = recognized != value["components"].size();
        return Result<SceneObjectSnapshot>::Success(SceneObjectSnapshot{
            .id = SceneObjectId{value["id"].get<std::uint64_t>()},
            .parent = parent.Value(),
            .name = value["name"].get<std::string>(),
            .localTransform = transform.Value(),
            .primitiveMesh = primitive.Value(),
            .components = components.Value(),
            .meshAsset = meshAsset.Value(),
            .editorState = editorState.Value(),
            .generated = std::move(generated).Value(),
        });
    }

    [[nodiscard]] Result<ScenePrefabInstance> ParseScenePrefabInstance(const Json &value) {
        if (!value.is_object() || !value.contains("instanceId") || !value["instanceId"].is_number_unsigned() ||
            !value.contains("sourceAsset") || !value["sourceAsset"].is_string() || !value.contains("parent") ||
            !value.contains("rootTransform")) {
            return Result<ScenePrefabInstance>::Failure(PersistenceError(SceneInvalid, "Scene prefab instance schema is incomplete."));
        }
        auto instanceId = Prefab::PrefabInstanceId::Create(value["instanceId"].get<std::uint64_t>());
        auto assetId = Assets::AssetId::Parse(value["sourceAsset"].get<std::string>());
        auto rootTransform = ParseTransform(value["rootTransform"]);
        if (instanceId.HasError() || assetId.HasError() || rootTransform.HasError()) {
            return Result<ScenePrefabInstance>::Failure(
                PersistenceError(SceneInvalid, "Scene prefab instance identity, source, or root transform is invalid."));
        }
        auto sourcePrefab = Prefab::PrefabAssetReference::Create(assetId.Value());
        if (sourcePrefab.HasError()) {
            return Result<ScenePrefabInstance>::Failure(PersistenceError(SceneInvalid, "Scene prefab source asset identity is invalid."));
        }
        std::optional<SceneObjectId> parent;
        if (!value["parent"].is_null()) {
            if (!value["parent"].is_number_unsigned()) {
                return Result<ScenePrefabInstance>::Failure(PersistenceError(SceneInvalid, "Scene prefab instance parent is invalid."));
            }
            parent = SceneObjectId{value["parent"].get<std::uint64_t>()};
        }
        std::optional<Prefab::PrefabValueOverrideSet> overrides;
        if (value.contains("valueOverrides")) {
            if (!value["valueOverrides"].is_string())
                return Result<ScenePrefabInstance>::Failure(
                    PersistenceError(SceneInvalid, "Prefab override envelope must contain canonical bytes."));
            auto parsed = Prefab::ParsePrefabValueOverrides(value["valueOverrides"].get_ref<const std::string &>(),
                                                            Prefab::PrefabLimitProfile::Create({}).Value());
            if (parsed.HasError())
                return Result<ScenePrefabInstance>::Failure(parsed.ErrorValue());
            if (parsed.Value().sourcePrefab != assetId.Value())
                return Result<ScenePrefabInstance>::Failure(
                    PersistenceError(SceneInvalid, "Prefab override source identity disagrees with placement."));
            overrides = std::move(parsed).Value();
        }
        return Result<ScenePrefabInstance>::Success(
            ScenePrefabInstance{instanceId.Value(), sourcePrefab.Value(), parent, rootTransform.Value(), std::move(overrides)});
    }

    namespace {
        /** @brief Admits only explicit source schema generations; unknown newer documents are never downgraded. */
        bool KnownSceneSchema(const Json &document) {
            if (!document.is_object() || !document.contains("schemaVersion"))
                return false;
            const auto &schema = document["schemaVersion"];
            return schema == kSceneSchemaVersion || schema == kCharacterSceneSchemaVersion ||
                   schema == kNavigationSourceSceneSchemaVersion ||
                   (schema.is_number_unsigned() && (schema == kAnimationSceneSchemaVersion || schema == kUiCanvasSceneSchemaVersion ||
                                                    schema == kChildSceneSchemaVersion || schema == kHierarchySceneSchemaVersion));
        }

        /** @brief Checks bounded object/prefab inventory independently from feature-version admission. */
        bool InvalidSceneInventory(const Json &document) {
            if (!document.contains("objects") || !document["objects"].is_array() || document["objects"].size() > kMaximumSceneObjects)
                return true;
            return document.contains("prefabInstances") &&
                   (!document["prefabInstances"].is_array() || document["prefabInstances"].size() > kMaximumSceneObjects);
        }

        /** @brief Keeps source schema admission and bounded inventory checks in the original short-circuit order. */
        bool InvalidSceneRoot(const Json &document) {
            return !KnownSceneSchema(document) || InvalidSceneInventory(document);
        }

        Result<void> ParsePlacements(const Json &document, ParsedScene &scene) {
            const bool hierarchySchema = document["schemaVersion"] == kHierarchySceneSchemaVersion;
            bool foundHierarchy{};
            if (document.contains("prefabInstances")) {
                scene.prefabInstances.reserve(document["prefabInstances"].size());
                for (const auto &value : document["prefabInstances"]) {
                    auto instance = ParseScenePrefabInstance(value);
                    if (instance.HasError())
                        return Result<void>::Failure(instance.ErrorValue());
                    auto placement = std::move(instance).Value();
                    if (value.contains("hierarchyOverrides")) {
                        if (!hierarchySchema)
                            return Result<void>::Failure(PersistenceError(SceneInvalid, "Prefab child edits require scene schema 7."));
                        auto changes = ParseHierarchy(value["hierarchyOverrides"]);
                        if (changes.HasError())
                            return Result<void>::Failure(changes.ErrorValue());
                        placement.hierarchyOverrides = std::move(changes).Value();
                        foundHierarchy = true;
                    }
                    scene.prefabInstances.push_back(std::move(placement));
                }
            }
            if (hierarchySchema && !foundHierarchy)
                return Result<void>::Failure(PersistenceError(SceneInvalid, "Scene schema 7 requires prefab child edits."));
            return Result<void>::Success();
        }

        /** @brief Decodes only the schema's supported direct child mode and rejects downgraded or ignored references. */
        Result<void> ParseChildReferences(const Json &document, const SceneChildReadMode mode, ParsedScene &scene) {
            const bool childSchema = document["schemaVersion"] >= kChildSceneSchemaVersion;
            const auto children = document.find("childScenes");
            if (document["schemaVersion"] != kChildSceneSchemaVersion && children == document.end())
                return Result<void>::Success();
            if (!childSchema || children == document.end() || !children->is_array() || children->empty() ||
                children->size() > Runtime::MaximumActivatedSceneInstances)
                return Result<void>::Failure(
                    PersistenceError(SceneInvalid, "Scene child references require a bounded nonempty list in schema 6 or later."));
            if (mode != SceneChildReadMode::Activated)
                return Result<void>::Failure(PersistenceError(SceneChildReferencesUnsupported, "This consumer has no child Scene owner."));

            scene.childScenes.reserve(children->size());
            for (const auto &child : *children) {
                if (!child.is_object() || child.size() != 3 || !HasFields(child, {"instanceId", "sourceAsset", "mode"}) ||
                    !child["instanceId"].is_number_unsigned() || !child["sourceAsset"].is_string() || !child["mode"].is_string())
                    return Result<void>::Failure(PersistenceError(SceneInvalid, "Scene child reference fields are invalid."));
                if (child["mode"].get_ref<const std::string &>() != kActivatedSceneMode)
                    return Result<void>::Failure(
                        PersistenceError(SceneChildReferencesUnsupported, "Only direct Activated children are supported in Scene source."));
                const auto asset = Assets::AssetId::Parse(child["sourceAsset"].get_ref<const std::string &>());
                if (asset.HasError())
                    return Result<void>::Failure(PersistenceError(SceneInvalid, "Scene child asset identity is invalid."));
                scene.childScenes.push_back(
                    {{child["instanceId"].get<std::uint64_t>()}, asset.Value(), Runtime::SceneInstanceMode::Activated});
            }
            return ValidateSceneChildReferences(scene.childScenes);
        }
    }  // namespace

    [[nodiscard]] Result<ParsedScene> ParseScene(const std::string_view contents, const SceneChildReadMode mode) {
        try {
            Foundation::JsonParseGuard guard{64};
            BoundedSceneJson parsed;
            parsed.value = guard.Parse(contents.begin(), contents.end());
            if (guard.IsTooDeep() || guard.HasDuplicate())
                return Result<ParsedScene>::Failure(PersistenceError(SceneInvalid, "Scene JSON nesting or duplicate keys are invalid."));
            const Json &document = parsed.value;
            if (InvalidSceneRoot(document))
                return Result<ParsedScene>::Failure(PersistenceError(SceneInvalid, "Scene schema is unsupported or incomplete."));

            ParsedScene scene;
            if (const auto children = ParseChildReferences(document, mode, scene); children.HasError())
                return Result<ParsedScene>::Failure(children.ErrorValue());
            scene.objects.reserve(document["objects"].size());
            for (const Json &value : document["objects"]) {
                bool unsupported{};
                auto object = ParseSceneObjectSnapshot(value, unsupported);
                if (object.HasError()) {
                    return Result<ParsedScene>::Failure(object.ErrorValue());
                }
                if (unsupported)
                    scene.unsupportedComponentOwners.push_back(object.Value().id);
                scene.objects.push_back(std::move(object).Value());
            }
            if (const auto required = RequiredSceneSchema(scene.objects); document["schemaVersion"].get<std::uint32_t>() < required)
                return Result<ParsedScene>::Failure(
                    PersistenceError(SceneInvalid, std::format("Scene component features require source schema {} or newer.", required)));
            if (auto placements = ParsePlacements(document, scene); placements.HasError())
                return Result<ParsedScene>::Failure(placements.ErrorValue());
            std::ranges::sort(scene.unsupportedComponentOwners, {}, &SceneObjectId::value);
            const auto duplicates = std::ranges::unique(scene.unsupportedComponentOwners);
            scene.unsupportedComponentOwners.erase(duplicates.begin(), duplicates.end());
            return Result<ParsedScene>::Success(std::move(scene));
        } catch (const Json::exception &exception) {
            return Result<ParsedScene>::Failure(PersistenceError(SceneInvalid, "Invalid scene JSON: " + std::string{exception.what()}));
        }
    }

}  // namespace Horo::SceneSource::Detail

namespace Horo::SceneSource {
    /** @copydoc ValidateSceneChildReferences */
    Result<void> ValidateSceneChildReferences(const std::span<const SceneChildReference> references) {
        if (std::ranges::any_of(references, [](const auto &child) {
            return child.mode != Runtime::SceneInstanceMode::Activated;
        }))
            return Result<void>::Failure(MakeError(Detail::SceneChildReferencesUnsupported));
        if (!Detail::ValidChildReferences(references))
            return Result<void>::Failure(
                MakeError(Detail::SceneInvalid, "Scene child occurrences must be bounded, unique and nonzero with valid asset IDs."));
        return Result<void>::Success();
    }
}  // namespace Horo::SceneSource
