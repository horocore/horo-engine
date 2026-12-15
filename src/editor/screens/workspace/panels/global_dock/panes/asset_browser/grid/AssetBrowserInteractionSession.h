#pragma once

#include "../AssetBrowserCommand.h"
#include "AssetBrowserBrowseState.h"
#include "Horo/AI/EnvironmentQuerySchema.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo::Editor {
    /** @brief Asset Browser layout selected by the grid/list switch. */
    enum class AssetBrowserViewMode : std::uint8_t {
        Grid,
        List,
    };

    /** @brief Unsaved first Blackboard source and its user-authored initial key. */
    struct BlackboardCreationDraft final {
        BlackboardCreationRequest request;
        std::string numericDefault;
        std::array<std::string, 3> coordinateDefault;
        std::optional<std::size_t> collectionDefaultItem;
    };

    enum class EnvironmentQueryPointGenerator : std::uint8_t {
        Lattice,
        Authored,
        NavigationSurface
    };

    /** @brief Draft of the typed query creation dialog. Signed controls preserve invalid draft values. */
    struct EnvironmentQueryCreationDraft final {
        std::string directory;
        std::array<char, AI::EnvironmentQuerySchemaLimits::DisplayNameBytes + 1> name{};
        int stepMillimeters{1000};
        int outerSteps{1};
        int innerSteps{};
        int maximumResults{9};
        bool perceivedActors{};
        EnvironmentQueryPointGenerator pointGenerator{};
        bool currentlySensed{true};
        bool annulus{};
        bool distance{};
        int radiusMillimeters{1500};
        bool preferNearer{true};
    };

    /** @brief Cross-frame presentation state for one Content Browser panel. */
    struct AssetBrowserInteractionState {
        std::optional<ContentBrowserEntry> popupEntry;
        AssetBrowserBrowseState browse;
        AssetBrowserViewMode viewMode{AssetBrowserViewMode::Grid};
        std::array<char, 256> renameBuffer{};
        std::array<char, 256> entryNameBuffer{};
        bool openAssetInfo{false};
        bool openRename{false};
        bool openDeleteConfirmation{false};
        bool openCreateEntry{false};
        std::optional<std::string> sequenceDirectory;

        /** @brief Clear the previous name and pin a directory only for sequence creation. */
        void BeginEntry(std::optional<std::string> sequenceTarget = {}) {
            sequenceDirectory = std::move(sequenceTarget);
            entryNameBuffer.fill('\0');
            openCreateEntry = true;
        }

        EnvironmentQueryCreationDraft createQuery;
        bool openCreateQuery{};
        BlackboardCreationDraft createBlackboard;
        bool openCreateBlackboard{};
        StateMachineCreationRequest createStateMachine;
        bool openCreateStateMachine{};
        TaskDecisionCreationRequest createTaskDecision;
        DecisionTaskPaletteDraft initialTaskPalette;
        std::string initialQueryTimeout;
        float utilityMinimum{};
        float utilityMaximum{1};
        bool openCreateTaskDecision{};
    };

    /**
     * @brief Owns Content Browser interaction state and typed command reduction.
     *
     * ImGui code reports semantic actions to this session. Filesystem mutation
     * remains exclusively owned by the workspace controller.
     */
    class AssetBrowserInteractionSession {
    public:
        /** @brief Returns mutable presentation state used by widgets. */
        [[nodiscard]] AssetBrowserInteractionState &State() noexcept;

        /** @brief Returns the current presentation state. */
        [[nodiscard]] const AssetBrowserInteractionState &State() const noexcept;

        /** @brief Prepares the rename workflow for an entry. */
        void OpenRename(const ContentBrowserEntry &entry);

        /** @brief Prepares the information workflow for an entry. */
        void OpenInfo(const ContentBrowserEntry &entry);

        /** @brief Prepares the destructive confirmation workflow for an entry. */
        void OpenDelete(const ContentBrowserEntry &entry);

        /** @brief Prepares the create-folder workflow. */
        void OpenCreateFolder();
        /** @brief Pin the target directory when opening the sequence creation prompt. */
        void OpenCreateSequence(std::string_view directory);

        /** @brief Captures the selected folder and exact task catalog publication for first source creation. */
        void OpenCreateTaskDecision(std::string_view directory, AI::DecisionPlanKind family, std::uint64_t catalogRevision);
        /** @brief Checks the explicit native task, schema and Utility score input. */
        [[nodiscard]] static bool CanConfirmTaskDecision(const TaskDecisionCreationRequest &draft) noexcept;
        /** @brief Returns a typed creation request for a valid task-based Decision draft. */
        [[nodiscard]] static std::optional<TaskDecisionCreationRequest> ConfirmTaskDecision(const TaskDecisionCreationRequest &draft);

        /** @brief Captures the selected folder for the initial State Machine modal. */
        void OpenCreateStateMachine(std::string_view directory);

        /** @brief Checks that a registered schema and terminal outcome are explicitly selected. */
        [[nodiscard]] static bool CanConfirmStateMachine(const StateMachineCreationRequest &draft) noexcept;
        /** @brief Returns the confirmed initial State Machine request. */
        [[nodiscard]] static std::optional<StateMachineCreationRequest> ConfirmStateMachine(const StateMachineCreationRequest &draft);

        /** @brief Captures the selected Assets directory for the first schema modal. */
        void OpenCreateBlackboard(std::string_view directory);

        /** @brief Checks that required values and initial display labels are authored. */
        [[nodiscard]] static bool CanConfirmCreateBlackboard(const BlackboardCreationDraft &draft) noexcept;

        /** @brief Returns a creation request for a complete Blackboard draft. */
        [[nodiscard]] static std::optional<BlackboardCreationRequest> ConfirmCreateBlackboard(const BlackboardCreationDraft &draft);

        /** @brief Captures the active asset folder for the independent query creation modal. */
        void OpenCreateQuery(std::string_view directory);

        /** @brief Checks signed draft input and native lattice bounds without allocating. */
        [[nodiscard]] static bool CanConfirmCreateQuery(const EnvironmentQueryCreationDraft &draft) noexcept;

        /** @brief Returns a creation request for representable, bounded query inputs. */
        [[nodiscard]] static std::optional<EnvironmentQueryCreationRequest> ConfirmCreateQuery(const EnvironmentQueryCreationDraft &draft);

        /** @brief Creates an absolute directory-navigation command. */
        [[nodiscard]] static AssetBrowserCommand Navigate(std::string_view absolutePath);

        /** @brief Creates a validated rename command. */
        [[nodiscard]] static AssetBrowserCommand Rename(std::string_view absolutePath, std::string_view name);

        /** @brief Creates a delete command. */
        [[nodiscard]] static AssetBrowserCommand Delete(std::string_view absolutePath);

        /** @brief Confirm a sequence name in the directory captured when opening the dialog. */
        [[nodiscard]] static AssetBrowserCommand CreateSequence(std::string_view directory, std::string_view name);

        /** @brief Creates a create-folder command. */
        [[nodiscard]] static AssetBrowserCommand CreateFolder(std::string_view absoluteDirectory, std::string_view name);

        /** @brief Creates an asset duplicate command. */
        [[nodiscard]] static AssetBrowserCommand Duplicate(std::string_view absolutePath);

        /** @brief Creates an asset copy command. */
        [[nodiscard]] static AssetBrowserCommand Copy(std::string_view absolutePath);

        /** @brief Creates an asset cut command. */
        [[nodiscard]] static AssetBrowserCommand Cut(std::string_view absolutePath);

        /** @brief Creates an asset paste command. */
        [[nodiscard]] static AssetBrowserCommand Paste(std::string_view absoluteDirectory);

        /** @brief Creates an absolute drag/drop transfer command. */
        [[nodiscard]] static AssetBrowserCommand Transfer(std::string_view absoluteSource, std::string_view absoluteDestinationDirectory,
                                                          ContentBrowserTransferMode mode);

        /** @brief Creates an asset reimport command. */
        [[nodiscard]] static AssetBrowserCommand Reimport(std::string_view absolutePath);

        /** @brief Creates a native-file-manager reveal command. */
        [[nodiscard]] static AssetBrowserCommand Reveal(std::string_view absolutePath);

        /** @brief Creates an asset-import menu invocation for a directory. */
        [[nodiscard]] static AssetBrowserCommand ImportHere(std::string_view absoluteDirectory);

    private:
        AssetBrowserInteractionState m_state;
    };
}  // namespace Horo::Editor
