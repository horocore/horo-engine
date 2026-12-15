#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"

#include "AssetBrowserPath.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/AI/UtilityConsideration.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <limits>

namespace Horo::Editor {
    namespace {
        [[nodiscard]] bool IsEntryName(const std::string_view name) {
            if (name.empty())
                return false;
            const std::filesystem::path path{name};
            return path == path.filename() && name != "." && name != "..";
        }

        /** @brief Fences a path operation to an absolute browser entry. */
        [[nodiscard]] AssetBrowserCommand PathCommand(const AssetBrowserPathRequest::Action action, const std::string_view path) {
            if (!IsAbsoluteAssetBrowserPath(path))
                return {};
            return AssetBrowserPathRequest{action, std::string{path}};
        }

        /** @brief Validates the shared single-component name rule for rename and folder creation. */
        [[nodiscard]] AssetBrowserCommand NameCommand(const AssetBrowserNameRequest::Action action, const std::string_view path,
                                                      const std::string_view name) {
            if (!IsAbsoluteAssetBrowserPath(path) || !IsEntryName(name))
                return {};
            return AssetBrowserNameRequest{action, std::string{path}, std::string{name}};
        }
    }  // namespace

    /** @copydoc AssetBrowserInteractionSession::State */
    AssetBrowserInteractionState &AssetBrowserInteractionSession::State() noexcept {
        return m_state;
    }

    /** @copydoc AssetBrowserInteractionSession::State */
    const AssetBrowserInteractionState &AssetBrowserInteractionSession::State() const noexcept {
        return m_state;
    }

    /** @copydoc AssetBrowserInteractionSession::OpenRename */
    void AssetBrowserInteractionSession::OpenRename(const ContentBrowserEntry &entry) {
        m_state.popupEntry = entry;
        m_state.renameBuffer.fill('\0');
        const std::size_t copyLength = std::min(entry.displayName.size(), m_state.renameBuffer.size() - 1U);
        std::memcpy(m_state.renameBuffer.data(), entry.displayName.data(), copyLength);
        m_state.openRename = true;
    }

    /** @copydoc AssetBrowserInteractionSession::OpenInfo */
    void AssetBrowserInteractionSession::OpenInfo(const ContentBrowserEntry &entry) {
        m_state.popupEntry = entry;
        m_state.openAssetInfo = true;
    }

    /** @copydoc AssetBrowserInteractionSession::OpenDelete */
    void AssetBrowserInteractionSession::OpenDelete(const ContentBrowserEntry &entry) {
        m_state.popupEntry = entry;
        m_state.openDeleteConfirmation = true;
    }

    /** @copydoc AssetBrowserInteractionSession::OpenCreateFolder */
    void AssetBrowserInteractionSession::OpenCreateFolder() {
        m_state.BeginEntry();
    }

    /** @copydoc AssetBrowserInteractionSession::OpenCreateSequence */
    void AssetBrowserInteractionSession::OpenCreateSequence(std::string_view directory) {
        m_state.BeginEntry(std::string{directory});
    }

    /** @copydoc AssetBrowserInteractionSession::CreateSequence */
    AssetBrowserCommand AssetBrowserInteractionSession::CreateSequence(std::string_view directory, std::string_view name) {
        return NameCommand(AssetBrowserNameRequest::Action::CreateSequence, directory, name);
    }

    /** @copydoc AssetBrowserInteractionSession::OpenCreateTaskDecision */
    void AssetBrowserInteractionSession::OpenCreateTaskDecision(std::string_view directory, AI::DecisionPlanKind family,
                                                                std::uint64_t catalogRevision) {
        m_state.createTaskDecision = {.directory = std::string{directory}, .family = family, .catalogRevision = catalogRevision};
        m_state.initialTaskPalette = {};
        m_state.initialQueryTimeout = "60";
        if (family == AI::DecisionPlanKind::Utility)
            m_state.createTaskDecision.score.emplace();
        m_state.utilityMinimum = 0;
        m_state.utilityMaximum = 1;
        m_state.openCreateTaskDecision = true;
    }

    /** @copydoc AssetBrowserInteractionSession::CanConfirmTaskDecision */
    bool AssetBrowserInteractionSession::CanConfirmTaskDecision(const TaskDecisionCreationRequest &draft) noexcept {
        if (draft.directory.empty() || !AI::IsValidBlackboardDisplayName(draft.name) || !draft.schema.IsValid() || !draft.task.IsValid() ||
            !draft.provider.IsValid() || draft.version == 0 || draft.catalogRevision == 0)
            return false;
        if (draft.family == AI::DecisionPlanKind::BehaviorTree)
            return !draft.score && draft.version <= std::numeric_limits<std::uint16_t>::max() &&
                   (!draft.queryOutput || (draft.queryOutput->query.IsValid() && draft.queryOutput->key.IsValid() &&
                                           draft.queryOutput->timeoutTicks != 0 && draft.queryOutput->reviewedSources));
        return draft.family == AI::DecisionPlanKind::Utility && !draft.queryOutput && draft.score && draft.score->key.IsValid() &&
               AI::IsValidUtilityRange(draft.score->minimum, draft.score->maximum);
    }

    /** @copydoc AssetBrowserInteractionSession::ConfirmTaskDecision */
    std::optional<TaskDecisionCreationRequest> AssetBrowserInteractionSession::ConfirmTaskDecision(
        const TaskDecisionCreationRequest &draft) {
        if (!CanConfirmTaskDecision(draft))
            return {};
        return draft;
    }

    /** @copydoc AssetBrowserInteractionSession::OpenCreateStateMachine */
    void AssetBrowserInteractionSession::OpenCreateStateMachine(std::string_view directory) {
        m_state.createStateMachine = {.directory = std::string{directory}};
        m_state.openCreateStateMachine = true;
    }

    /** @copydoc AssetBrowserInteractionSession::CanConfirmStateMachine */
    bool AssetBrowserInteractionSession::CanConfirmStateMachine(const StateMachineCreationRequest &draft) noexcept {
        return !draft.directory.empty() && AI::IsValidBlackboardDisplayName(draft.name) && draft.schema.IsValid() &&
               (draft.outcome == AI::DecisionStateTerminal::Succeeded || draft.outcome == AI::DecisionStateTerminal::Failed);
    }

    /** @copydoc AssetBrowserInteractionSession::ConfirmStateMachine */
    std::optional<StateMachineCreationRequest> AssetBrowserInteractionSession::ConfirmStateMachine(
        const StateMachineCreationRequest &draft) {
        if (!CanConfirmStateMachine(draft))
            return {};
        return draft;
    }

    /** @copydoc AssetBrowserInteractionSession::OpenCreateBlackboard */
    void AssetBrowserInteractionSession::OpenCreateBlackboard(std::string_view directory) {
        m_state.createBlackboard = {
            .request = {.directory = std::string{directory}, .key = {.presence = AI::BlackboardKeyPresence::Optional}}};
        m_state.openCreateBlackboard = true;
    }

    /** @copydoc AssetBrowserInteractionSession::CanConfirmCreateBlackboard */
    bool AssetBrowserInteractionSession::CanConfirmCreateBlackboard(const BlackboardCreationDraft &draft) noexcept {
        const auto &request = draft.request;
        return !request.directory.empty() && AI::IsValidBlackboardDisplayName(request.name) &&
               AI::IsValidBlackboardDisplayName(request.keyName) &&
               (request.key.presence != AI::BlackboardKeyPresence::Required || request.key.defaultValue.has_value());
    }

    /** @copydoc AssetBrowserInteractionSession::ConfirmCreateBlackboard */
    std::optional<BlackboardCreationRequest> AssetBrowserInteractionSession::ConfirmCreateBlackboard(const BlackboardCreationDraft &draft) {
        if (!CanConfirmCreateBlackboard(draft))
            return {};
        return draft.request;
    }

    /** @copydoc AssetBrowserInteractionSession::OpenCreateQuery */
    void AssetBrowserInteractionSession::OpenCreateQuery(std::string_view directory) {
        m_state.createQuery = {.directory = std::string{directory}};
        m_state.openCreateQuery = true;
    }

    /** @copydoc AssetBrowserInteractionSession::CanConfirmCreateQuery */
    bool AssetBrowserInteractionSession::CanConfirmCreateQuery(const EnvironmentQueryCreationDraft &draft) noexcept {
        if (draft.directory.empty() || draft.name.front() == char{} || draft.maximumResults <= 0 ||
            draft.maximumResults > static_cast<int>(AI::EnvironmentQuerySchemaLimits::MaximumResults))
            return false;
        if (draft.perceivedActors)
            return true;
        if (draft.distance && draft.radiusMillimeters <= 0)
            return false;
        if (draft.pointGenerator != EnvironmentQueryPointGenerator::Lattice)
            return draft.pointGenerator == EnvironmentQueryPointGenerator::Authored ||
                   draft.pointGenerator == EnvironmentQueryPointGenerator::NavigationSurface;
        return draft.stepMillimeters > 0 && draft.outerSteps >= 0 &&
               draft.outerSteps <= static_cast<int>(AI::MaximumQueryLatticeOuterSteps) &&
               (!draft.annulus || (draft.innerSteps >= 0 && draft.innerSteps <= draft.outerSteps));
    }

    /** @copydoc AssetBrowserInteractionSession::ConfirmCreateQuery */
    std::optional<EnvironmentQueryCreationRequest> AssetBrowserInteractionSession::ConfirmCreateQuery(
        const EnvironmentQueryCreationDraft &draft) {
        if (!CanConfirmCreateQuery(draft))
            return {};
        EnvironmentQueryCreationRequest request{.directory = draft.directory,
                                                .name = {draft.name.begin(), std::ranges::find(draft.name, char{})},
                                                .maximumResults = static_cast<std::uint32_t>(draft.maximumResults)};
        if (draft.perceivedActors) {
            request.perception = draft.currentlySensed ? AI::QueryPerceptionMatch::CurrentlySensed : AI::QueryPerceptionMatch::Remembered;
        } else {
            switch (draft.pointGenerator) {
                case EnvironmentQueryPointGenerator::Authored:
                    request.alternateGenerator = std::vector{Math::WorldCoordinate64::FromMillimeters(0, 0, 0)};
                    break;
                case EnvironmentQueryPointGenerator::NavigationSurface:
                    request.alternateGenerator = AI::QueryNavigationSurfaceSettings{2000, 16};
                    break;
                case EnvironmentQueryPointGenerator::Lattice:
                    request.lattice = {.stepMillimeters = static_cast<std::uint32_t>(draft.stepMillimeters),
                                       .outerSteps = static_cast<std::uint32_t>(draft.outerSteps),
                                       .innerSteps =
                                           draft.annulus ? std::optional{static_cast<std::uint32_t>(draft.innerSteps)} : std::nullopt};
                    break;
            }
            if (draft.distance)
                request.distance = AI::QueryPointDistanceTest{static_cast<std::uint32_t>(draft.radiusMillimeters), draft.preferNearer};
        }
        return request;
    }

    /** @copydoc AssetBrowserInteractionSession::Navigate */
    AssetBrowserCommand AssetBrowserInteractionSession::Navigate(const std::string_view absolutePath) {
        return PathCommand(AssetBrowserPathRequest::Action::Navigate, absolutePath);
    }

    /** @copydoc AssetBrowserInteractionSession::Rename */
    AssetBrowserCommand AssetBrowserInteractionSession::Rename(const std::string_view absolutePath, const std::string_view name) {
        return NameCommand(AssetBrowserNameRequest::Action::Rename, absolutePath, name);
    }

    /** @copydoc AssetBrowserInteractionSession::Delete */
    AssetBrowserCommand AssetBrowserInteractionSession::Delete(const std::string_view absolutePath) {
        return PathCommand(AssetBrowserPathRequest::Action::Delete, absolutePath);
    }

    /** @copydoc AssetBrowserInteractionSession::CreateFolder */
    AssetBrowserCommand AssetBrowserInteractionSession::CreateFolder(const std::string_view absoluteDirectory,
                                                                     const std::string_view name) {
        return NameCommand(AssetBrowserNameRequest::Action::CreateFolder, absoluteDirectory, name);
    }

    /** @copydoc AssetBrowserInteractionSession::Duplicate */
    AssetBrowserCommand AssetBrowserInteractionSession::Duplicate(const std::string_view absolutePath) {
        return PathCommand(AssetBrowserPathRequest::Action::Duplicate, absolutePath);
    }

    /** @copydoc AssetBrowserInteractionSession::Copy */
    AssetBrowserCommand AssetBrowserInteractionSession::Copy(const std::string_view absolutePath) {
        return PathCommand(AssetBrowserPathRequest::Action::Copy, absolutePath);
    }

    /** @copydoc AssetBrowserInteractionSession::Cut */
    AssetBrowserCommand AssetBrowserInteractionSession::Cut(const std::string_view absolutePath) {
        return PathCommand(AssetBrowserPathRequest::Action::Cut, absolutePath);
    }

    /** @copydoc AssetBrowserInteractionSession::Paste */
    AssetBrowserCommand AssetBrowserInteractionSession::Paste(const std::string_view absoluteDirectory) {
        return PathCommand(AssetBrowserPathRequest::Action::Paste, absoluteDirectory);
    }

    /** @copydoc AssetBrowserInteractionSession::Transfer */
    AssetBrowserCommand AssetBrowserInteractionSession::Transfer(const std::string_view absoluteSource,
                                                                 const std::string_view absoluteDestinationDirectory,
                                                                 const ContentBrowserTransferMode mode) {
        if (!IsAbsoluteAssetBrowserPath(absoluteSource) || !IsAbsoluteAssetBrowserPath(absoluteDestinationDirectory))
            return {};
        return ContentBrowserAssetTransferRequest{
            .absoluteSourcePath = std::string{absoluteSource},
            .absoluteDestinationDirectory = std::string{absoluteDestinationDirectory},
            .mode = mode,
        };
    }

    /** @copydoc AssetBrowserInteractionSession::Reimport */
    AssetBrowserCommand AssetBrowserInteractionSession::Reimport(const std::string_view absolutePath) {
        return PathCommand(AssetBrowserPathRequest::Action::Reimport, absolutePath);
    }

    /** @copydoc AssetBrowserInteractionSession::Reveal */
    AssetBrowserCommand AssetBrowserInteractionSession::Reveal(const std::string_view absolutePath) {
        return PathCommand(AssetBrowserPathRequest::Action::Reveal, absolutePath);
    }

    /** @copydoc AssetBrowserInteractionSession::ImportHere */
    AssetBrowserCommand AssetBrowserInteractionSession::ImportHere(const std::string_view absoluteDirectory) {
        if (!IsAbsoluteAssetBrowserPath(absoluteDirectory))
            return {};
        return AssetBrowserImportRequest{std::filesystem::path{absoluteDirectory}.lexically_normal()};
    }
}  // namespace Horo::Editor
