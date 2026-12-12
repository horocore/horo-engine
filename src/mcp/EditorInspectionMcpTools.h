#pragma once

#include "EditorInspectionCommandEndpoint.h"
#include "Horo/Mcp/McpToolRegistry.h"

#include <optional>

namespace Horo::Editor {
    inline constexpr std::string_view EditorSceneInspectionGrant = "editor.scene.inspect";
    inline constexpr std::string_view EditorSceneProposalGrant = "editor.scene.propose";
    inline constexpr std::string_view EditorSceneEditsTool = "scene.propose_edits";

    /** @brief Bounded read-only summary of typed, catalog-validated Scene operations. */
    struct EditorScenePlanImpact final {
        /** @brief Each operation displayed before the owner validates and prepares the viewport review. */
        enum class Kind {
            Transform,
            Rename,
            EnableLight,
            DisableLight,
            Remove,
            Create
        };

        /** @brief Existing object identity or proposed name, with the requested local placement when supplied. */
        struct Entry final {
            Kind kind;
            std::uint64_t object{};
            std::string name;
            std::optional<Math::Transform> proposedLocalPose{};
            std::optional<std::string> primitive{}; /**< Catalog identity of an explicitly proposed creation mesh. */
        };

        std::vector<Entry> entries;
        bool changesPlacementOrRemovesObjects{};
        bool changesCamera{};
    };

    /** @brief Registers owner-bound inspection and, when supplied, the separate preview-only proposal tool. */
    [[nodiscard]] Result<std::vector<Mcp::McpToolRegistration>> MakeEditorInspectionMcpTools(
        std::weak_ptr<const EditorInspectionCommandEndpoint> workspace);

    /** @brief Projects a catalog-validated Scene intent with optional authored camera evidence.
     * @param endpoint Exact workspace owner on its editor lane. @param tool Catalog-validated name.
     * @param arguments Schema-validated immutable tool arguments.
     * @return Proposed operations without staging, or a failure if the tool or owner is unavailable.
     */
    [[nodiscard]] Result<EditorScenePlanImpact> InspectEditorScenePlanImpact(const EditorInspectionCommandEndpoint &endpoint,
                                                                             std::string_view tool, const nlohmann::json &arguments);

    /** @brief Stages an already catalog-validated Scene intent on the bound editor owner lane.
     * @param endpoint Exact endpoint issued to the admitted editor session. @param tool Registered intent name.
     * @param arguments Arguments from the validated, immutable intent. @param authorized Retained review freshness.
     * @return A viewport review ID only while the endpoint and approval still admit it.
     * Applying it requires separate editor confirmation.
     */
    [[nodiscard]] Result<std::uint64_t> StageEditorScenePlan(const EditorInspectionCommandEndpoint &endpoint, std::string_view tool,
                                                             const nlohmann::json &arguments, std::function<bool()> authorized);

    /** @brief Append reference viewport tools whose required workspace operations are composed. */
    void AppendEditorViewportTools(const std::shared_ptr<const EditorInspectionCommandEndpoint> &endpoint,
                                   std::vector<Mcp::McpToolRegistration> &tools);
}  // namespace Horo::Editor
