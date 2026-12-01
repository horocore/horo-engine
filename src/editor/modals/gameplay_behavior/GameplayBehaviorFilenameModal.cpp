#include "GameplayBehaviorFilenameModal.h"

#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiModalStack.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/Paths.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorDestination.h"
#include "editor/widgets/controls/EditorUiFormRows.h"

#include <array>
#include <filesystem>
#include <imgui.h>
#include <system_error>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Decodes the modal's UTF-8 text before native filesystem admission. */
        std::filesystem::path DestinationPath(const std::string_view text) {
            return std::filesystem::path{std::u8string{text.begin(), text.end()}};
        }

        /** @brief Preserves native folder names in UTF-8 modal state and presentation. */
        std::string DestinationText(const std::filesystem::path &path) {
            const auto encoded = path.u8string();
            return {encoded.begin(), encoded.end()};
        }

        const char *ExtensionFor(const GameplayBehaviorKind kind) {
            return kind == GameplayBehaviorKind::Lua ? ".horo_script" : ".cpp";
        }

        /** @brief Prefers the authored destination when it exists, otherwise keeps browsing rooted in the project. */
        std::filesystem::path InitialBrowseDirectory(const std::filesystem::path &project, const std::filesystem::path &destination) {
            std::error_code error;
            return std::filesystem::is_directory(destination, error) ? destination : project;
        }
    }  // namespace

    GameplayBehaviorFilenameModal::GameplayBehaviorFilenameModal(const EditorGuiContext &context, const GameplayBehaviorKind kind,
                                                                 std::string destination, std::string baseName,
                                                                 std::filesystem::path projectRoot, BrowseCallback onBrowse,
                                                                 CreateCallback onCreate)
        : EditorModal(kTextScope), context_(context), state_(kind, std::move(destination), std::move(baseName)),
          projectRoot_(std::move(projectRoot)),
          luaDestination_(kind == GameplayBehaviorKind::Lua ? DestinationPath(state_.Destination())
                                                            : ProjectLayout::ScriptsRoot(projectRoot_)),
          onBrowse_(std::move(onBrowse)), onCreate_(std::move(onCreate)) {}

    ModalId GameplayBehaviorFilenameModal::Id() const {
        return ModalId{kModalId};
    }

    ModalPresentation GameplayBehaviorFilenameModal::Presentation() const {
        return {.size = ModalSizePolicy::Compact, .dimWorkspace = true};
    }

    ModalClosePolicy GameplayBehaviorFilenameModal::ClosePolicy() const {
        return {.allowCloseButton = true, .allowEscape = true, .allowOutsideClick = false, .allowApplicationShutdown = true};
    }

    Result<void> GameplayBehaviorFilenameModal::OnOpen(EditorModalContext &) {
        RefreshAvailability();
        return Result<void>::Success();
    }

    const std::string &GameplayBehaviorFilenameModal::Text(const char *key) const {
        return LocalizedText(context_.localization, key);
    }

    void GameplayBehaviorFilenameModal::RefreshAvailability() {
        nameAvailable_ = false;
        if (state_.Validation().HasError())
            return;
        std::error_code error;
        const std::filesystem::path source =
            DestinationPath(state_.Destination()) / DestinationPath(state_.BaseName() + ExtensionFor(state_.Kind()));
        nameAvailable_ = !std::filesystem::exists(source, error) && !error;
    }

    void GameplayBehaviorFilenameModal::DrawLanguage() {
        using enum Horo::Editor::GameplayBehaviorKind;
        const auto &fonts = context_.theme.fonts;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text("type"), Theme::Text(), fonts);
        const std::array languages{Text("lua").c_str(), Text("native").c_str()};
        int selected = state_.Kind() == Lua ? 0 : 1;
        const bool changed = Ui::ComboControl("##GameplayBehaviorLanguage", &selected, languages.data(), static_cast<int>(languages.size()),
                                              fonts, {.componentSize = Ui::ComponentSize::Medium});
        if (changed) {
            const GameplayBehaviorKind kind = selected == 0 ? Lua : Native;
            const std::filesystem::path destination = kind == Lua ? luaDestination_ : projectRoot_ / "source" / "gameplay";
            state_.SetKind(kind, DestinationText(destination));
            destinationError_ = false;
            RefreshAvailability();
        }
    }

    void GameplayBehaviorFilenameModal::DrawName() {
        const auto &fonts = context_.theme.fonts;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text("filename"), Theme::Text(), fonts);
        if (Ui::InputTextWithSuffix({.id = "##GameplayBehaviorFilename",
                                     .suffixId = "##GameplayBehaviorExtension",
                                     .suffix = ExtensionFor(state_.Kind()),
                                     .input = {.error = state_.Validation().HasError(), .componentSize = Ui::ComponentSize::Medium}},
                                    state_.MutableBaseName(), 256, fonts)) {
            state_.SetBaseName(state_.BaseName());
            RefreshAvailability();
        }
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(NameStatusKey()),
                        state_.Validation().HasValue() && nameAvailable_ ? Theme::Ok() : Theme::Err(), fonts);
    }

    /** @copydoc GameplayBehaviorFilenameModal::NameStatusKey */
    const char *GameplayBehaviorFilenameModal::NameStatusKey() const {
        if (state_.Validation().HasError())
            return "invalid_filename";
        if (!nameAvailable_)
            return "name_exists";
        return "available";
    }

    void GameplayBehaviorFilenameModal::BrowseDestination() {
        if (!onBrowse_ || state_.Kind() != GameplayBehaviorKind::Lua)
            return;
        std::error_code error;
        const auto initialDirectory = InitialBrowseDirectory(projectRoot_, DestinationPath(state_.Destination()));
        if (!std::filesystem::is_directory(initialDirectory, error)) {
            destinationError_ = true;
            return;
        }
        const std::optional<std::filesystem::path> chosen = onBrowse_(Text("browse_title"), initialDirectory);
        if (!chosen)
            return;
        const auto destination = ResolveBrowsedLuaBehaviorDestination(projectRoot_, *chosen);
        if (!destination) {
            destinationError_ = true;
            return;
        }
        destinationError_ = false;
        luaDestination_ = *destination;
        state_.SetDestination(DestinationText(*destination));
        RefreshAvailability();
    }

    void GameplayBehaviorFilenameModal::DrawDestination() {
        const auto &fonts = context_.theme.fonts;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text("destination"), Theme::Text(), fonts);
        const std::filesystem::path relative = DestinationPath(state_.Destination()).lexically_relative(projectRoot_);
        std::string displayPath = state_.Destination();
        if (!relative.empty()) {
            displayPath.clear();
            for (const auto &component : relative) {
                if (!displayPath.empty())
                    displayPath += " / ";
                displayPath += DestinationText(component);
            }
        }
        if (Ui::ReadOnlyTextWithAction({.id = "##GameplayBehaviorDestination",
                                        .text = displayPath,
                                        .actionLabel = Text("browse").c_str(),
                                        .actionEnabled = state_.Kind() == GameplayBehaviorKind::Lua && static_cast<bool>(onBrowse_)},
                                       fonts))
            BrowseDestination();
        if (destinationError_)
            Ui::ErrorText(Text("invalid_destination").c_str(), fonts);
    }

    void GameplayBehaviorFilenameModal::DrawTemplate() const {
        const auto &fonts = context_.theme.fonts;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text("template"), Theme::Text(), fonts);
        const std::array templates{Text("basic_template").c_str()};
        int selected = 0;
        static_cast<void>(Ui::ComboControl("##GameplayBehaviorTemplate", &selected, templates.data(), 1, fonts,
                                           {.componentSize = Ui::ComponentSize::Medium}));
    }

    ModalFrameResult GameplayBehaviorFilenameModal::Draw() {
        const std::string title = Text("title");
        Ui::ScopedModalShell modal({.id = "GameplayBehaviorFilename",
                                    .title = title.c_str(),
                                    .requestedSize = {620.0F, 450.0F},
                                    .viewportPadding = 48.0F,
                                    .minimumWidth = 460.0F,
                                    .minimumHeight = 400.0F,
                                    .headerHeight = 38.0F,
                                    .headerHorizontalPadding = 13.0F,
                                    .footerHeight = 60.0F,
                                    .showClose = true,
                                    .foregroundBorder = true,
                                    .closeButtonVariant = Ui::CloseButtonVariant::Compact,
                                    .titleFontSize = Theme::TextPx::Label()},
                                   context_.theme.fonts);

        if (!modal.IsOpen())
            return ModalFrameResult::None();

        Ui::ModalBodyStack(modal, {.id = "##GameplayBehaviorBody",
                                  .padding = {20.0F, 12.0F},
                                  .spacing = 12.0F,
                                  .background = Theme::Bg1()},
                           [this] { DrawLanguage(); }, [this] { DrawName(); },
                           [this] { DrawDestination(); }, [this] { DrawTemplate(); });

        modal.BeginFooter({Ui::ScaledLayoutValue(20.0F), Ui::ScaledLayoutValue(12.0F)});
        const std::string create = Text("confirm");
        const bool confirm = Ui::EndAlignedButton({.label = create.c_str(),
                                                   .enabled = state_.Validation().HasValue() && nameAvailable_ && !destinationError_,
                                                   .font = context_.theme.fonts.sans});
        modal.EndFooter();

        if (modal.CloseRequested())
            return ModalFrameResult::RequestClose(ModalCloseReason::Cancelled);
        if (confirm) {
            RefreshAvailability();
            if (!nameAvailable_)
                return ModalFrameResult::None();
            if (const auto request = state_.Confirm(); request.has_value()) {
                if (onCreate_)
                    onCreate_(*request);
                return ModalFrameResult::RequestClose(ModalCloseReason::Completed);
            }
        }
        return ModalFrameResult::None();
    }

    CloseDecision GameplayBehaviorFilenameModal::CanClose(ModalCloseReason) {
        return CloseDecision::Allow;
    }

    const GameplayBehaviorFilenameModalState &GameplayBehaviorFilenameModal::State() const noexcept {
        return state_;
    }
}  // namespace Horo::Editor
