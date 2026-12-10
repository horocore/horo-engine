#pragma once

/** @file WorkspaceAiPresentation.h @brief Published AI authoring documents and catalog choices. */

#include <memory>
#include <vector>

namespace Horo::AI {
    class DecisionBlackboardProviderMetadata;
}

namespace Horo::Editor {
    struct BlackboardWorkspaceDocument;
    struct DecisionGraphWorkspaceDocument;
    struct DecisionSchemaChoice;
    struct DecisionTaskChoice;
    struct EnvironmentQueryWorkspaceDocument;
    struct InitialTreeQueryReview;

    /** @brief AI authoring projection owned by the workspace and read synchronously by its surfaces. */
    struct WorkspaceAiPresentation final {
        WorkspaceAiPresentation();
        ~WorkspaceAiPresentation();
        WorkspaceAiPresentation(const WorkspaceAiPresentation &);
        WorkspaceAiPresentation(WorkspaceAiPresentation &&);
        WorkspaceAiPresentation &operator=(const WorkspaceAiPresentation &);
        WorkspaceAiPresentation &operator=(WorkspaceAiPresentation &&);

        std::vector<EnvironmentQueryWorkspaceDocument> environmentQueryDocuments;
        bool environmentQueryCreationAvailable{};
        std::vector<BlackboardWorkspaceDocument> blackboardDocuments;
        bool blackboardCreationAvailable{};
        std::vector<DecisionSchemaChoice> decisionSchemaChoices;
        std::vector<DecisionSchemaChoice> behaviorTreeSubtreeChoices;
        std::vector<DecisionSchemaChoice> behaviorTreeQueryChoices;
        std::vector<DecisionTaskChoice> decisionTaskChoices;
        std::vector<DecisionTaskChoice> decisionTaskPaletteChoices; /**< Observed contracts, including unavailable authoring roles. */
        std::vector<DecisionTaskChoice> behaviorTreeTaskChoices;
        std::shared_ptr<const InitialTreeQueryReview> initialTreeQueryReview;
        std::shared_ptr<const AI::DecisionBlackboardProviderMetadata> decisionProviderMetadata; /**< Detached current Project catalog. */
        bool decisionPackageActivationTrustRequired{}; /**< Current package activation failure from the Project package owner. */
        std::vector<DecisionGraphWorkspaceDocument> decisionGraphDocuments;
    };
}  // namespace Horo::Editor
