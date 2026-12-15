#pragma once
/** @file TerrainAssetCreationModal.h @brief Transient typed resource creation using actual captured project asset choices. */
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Foundation/Paths.h"
#include "Horo/Terrain/FoliageDefinition.h"
#include "TerrainAssetCreation.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief The resource form selected by the workspace when opening the modal. */
    enum class TerrainAssetCreationMode : std::uint8_t {
        LayerSet,
        FoliageType
    };

    /** @brief Validated draft fields collected using captured asset identities. */
    struct TerrainAssetCreationDraft final {
        ProjectPath destination;
        std::vector<Assets::AssetId> materials;
        Terrain::FoliageTypeDefinitionData foliage;
    };

    /** @brief Publication evidence needed to close the form or retain its typed failure. */
    struct TerrainAssetCreationResult final {
        bool publicationObserved{};   /**< Files were published or require reconciliation before another attempt. */
        std::optional<Error> failure; /**< Empty after successful registry publication. */
    };

    /** @brief Owns only form state and submits typed drafts through the scoped callback. */
    class TerrainAssetCreationModal final : public EditorModal {
    public:
        static constexpr GuiLocalizationScope kTextScope{"workspace.terrain_asset"};
        using Submit = std::function<Result<TerrainAssetCreationResult>(TerrainAssetCreationDraft)>;

        /** @brief Captures the form defaults, real resource choices and owner callback.
         * @param context Borrowed GUI services. @param mode Selected resource form. @param root Project path used for draft defaults.
         * @param choices Current project asset identities and display labels. @param submit Publishes the draft through the workspace
         * owner. */
        TerrainAssetCreationModal(const EditorGuiContext &context, TerrainAssetCreationMode mode, const std::filesystem::path &root,
                                  std::vector<TerrainCreationAssetChoice> choices, Submit submit);
        /** @brief Identifies the selected workflow in the modal stack. @return Stable resource form identity. */
        [[nodiscard]] ModalId Id() const override;

        [[nodiscard]] ModalPresentation Presentation() const override {
            return {.size = ModalSizePolicy::Medium};
        }

        [[nodiscard]] ModalClosePolicy ClosePolicy() const override {
            return {};
        }

        [[nodiscard]] Result<void> OnOpen(EditorModalContext &) override {
            return Result<void>::Success();
        }

        [[nodiscard]] CloseDecision CanClose(ModalCloseReason) override {
            return CloseDecision::Allow;
        }

        /** @brief Draws the resource form and delegates explicit confirmation. @return Modal lifecycle result for this frame. */
        [[nodiscard]] ModalFrameResult Draw() override;

    private:
        /** @brief Draws the destination, resource fields and retained failures. */
        void DrawBody();
        /** @brief Checks whether the captured choices and publication state allow submission. @return True when Create is enabled. */
        [[nodiscard]] bool CanSubmit() const;
        /** @brief Draws the material selection and ordered layer list. */
        void DrawMaterials();
        /** @brief Draws mesh selection and bounded foliage defaults. */
        void DrawFoliage();
        /** @brief Assembles the current draft. @return Destination and typed resource values or the original validation failure. */
        [[nodiscard]] Result<TerrainAssetCreationDraft> BuildDraft() const;
        /** @brief Converts the visible foliage values to portable units. @return Typed definition or its validation error. */
        [[nodiscard]] Result<Terrain::FoliageTypeDefinitionData> Definition() const;
        /** @brief Submits the draft and retains any publication evidence. @return The frame result for this submission. */
        [[nodiscard]] ModalFrameResult Confirm();
        const EditorGuiContext &context_;
        TerrainAssetCreationMode mode_;
        Submit submit_;
        std::vector<TerrainCreationAssetChoice> materials_;
        std::vector<TerrainCreationAssetChoice> meshes_;
        std::vector<const char *> materialLabels_;
        std::vector<const char *> meshLabels_;
        std::vector<Assets::AssetId> layers_;
        std::string destination_;
        std::optional<Error> error_;
        int material_{};
        int mesh_{};
        float minimumScale_{1};
        float maximumScale_{1};
        float separationMeters_{.1F};
        float cullMeters_{200};
        std::uint64_t maximumInstances_{1'000};
        bool publicationObserved_{};
    };
}  // namespace Horo::Editor
