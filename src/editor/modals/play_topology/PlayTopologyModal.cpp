#include "editor/modals/play_topology/PlayTopologyModal.h"

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiModal.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <algorithm>
#include <charconv>
#include <limits>

namespace Horo::Editor {
    namespace {
        /** @brief Decode inert numeric references; never resolve a provider or credential from presentation. */
        std::optional<std::uint64_t> Identity(const std::string_view value) {
            if (value.empty())
                return std::uint64_t{0};
            std::uint64_t number{};
            if (const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
                parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
                return std::nullopt;
            return number;
        }

        /** @brief Translate bounded network controls into one owned draft before issuing an application command. */
        bool ApplyNetworkDraft(Application::PlayTopologyProfile &profile, const int clients, const int port,
                               const std::string &providerText, const std::string &presetText) {
            if (clients < 0 || clients > 8 || port < 1 || port > 65535)
                return false;
            const auto provider = Identity(providerText);
            const auto preset = Identity(presetText);
            if (!provider.has_value() || !preset.has_value() || *provider == 0)
                return false;
            profile.serverCount = 1;
            profile.clientCount = static_cast<std::uint8_t>(clients);
            profile.port = static_cast<std::uint16_t>(port);
            profile.transport = GuiLive::HostSymbol<&Network::NetworkTransportProviderId::Create>()(*provider).Value();
            profile.simulationPreset = *preset;
            return true;
        }

        /** @brief Map declared errors to localized UI copy without rendering private filesystem diagnostics. */
        const char *ErrorKey(const Error &error) {
            if (error.code.Value() == GuiLive::HostSymbol<&Application::PlayTopologyErrors::Stale>().code.Value())
                return "stale";
            if (error.code.Value() == GuiLive::HostSymbol<&Application::PlayTopologyErrors::Invalid>().code.Value())
                return "invalid";
            return "storage";
        }
    }  // namespace

    /** @copydoc PlayTopologyModal::PlayTopologyModal */
    PlayTopologyModal::PlayTopologyModal(const EditorGuiContext &context, std::unique_ptr<Application::PlayTopologyStore> store)
        : EditorModal(kTextScope), context_(context), store_(std::move(store)) {}

    ModalId PlayTopologyModal::Id() const {
        return ModalId{0x504C4159544F504FULL};
    }

    ModalPresentation PlayTopologyModal::Presentation() const {
        return {.size = ModalSizePolicy::Large};
    }

    ModalClosePolicy PlayTopologyModal::ClosePolicy() const {
        return {};
    }

    Result<void> PlayTopologyModal::OnOpen(EditorModalContext &) {
        if (!store_)
            return Result<void>::Failure(MakeError(GuiLive::HostSymbol<&Application::PlayTopologyErrors::Disabled>()));
        loaded_ = false;
        Reload();
        return Result<void>::Success();
    }

    CloseDecision PlayTopologyModal::CanClose(ModalCloseReason) {
        return CloseDecision::Allow;
    }

    /** @brief Fetch one complete localized string; dynamic suffixes come only from a closed compiled vocabulary. */
    const std::string &PlayTopologyModal::Text(const char *suffix) const {
        return LocalizedText(context_.localization, suffix);
    }

    /** @brief Replace the transient draft from one immutable projection; cancellation never persists it. */
    void PlayTopologyModal::Select(const int index) {
        page_ = Page::Profile;
        selected_ = index;
        draft_ = {};
        if (index >= 0 && static_cast<std::size_t>(index) < projection_.profiles.size())
            draft_ = projection_.profiles[static_cast<std::size_t>(index)];
        else {
            draft_.id = 1;
            while (std::ranges::find(projection_.profiles, draft_.id, &Application::PlayTopologyProfile::id) != projection_.profiles.end())
                ++draft_.id;
        }
        kind_ = static_cast<int>(draft_.kind);
        clients_ = draft_.clientCount;
        port_ = draft_.port == 0 ? 7777 : draft_.port;
        transport_ = draft_.transport.IsValid() ? std::to_string(draft_.transport.Value()) : "";
        simulation_ = draft_.simulationPreset == 0 ? "" : std::to_string(draft_.simulationPreset);
        errorKey_.clear();
    }

    /** @brief Build a complete validated typed command; reject negative/narrowing input before conversion. */
    std::optional<Application::PlayTopologyProfile> PlayTopologyModal::Draft() const {
        if (!loaded_ || kind_ < 0 || kind_ >= static_cast<int>(Application::PlayTopologyKind::Count))
            return std::nullopt;
        auto profile = draft_;
        profile.kind = static_cast<Application::PlayTopologyKind>(kind_);
        if (profile.kind == Application::PlayTopologyKind::Standalone) {
            profile.serverCount = 0;
            profile.clientCount = 0;
            profile.port = 0;
            profile.transport = {};
            profile.simulationPreset = 0;
        } else if (!ApplyNetworkDraft(profile, clients_, port_, transport_, simulation_))
            return std::nullopt;
        return Application::ValidatePlayTopology(profile).HasValue() ? std::optional{std::move(profile)} : std::nullopt;
    }

    namespace {
        /** @brief Uses equal field columns when both can retain readable labels; narrow forms stack in source order. */
        template <typename Left, typename Right> void FieldPair(const char *id, Left &&left, Right &&right) {
            if (ImGui::GetContentRegionAvail().x < 500.0F * Theme::GetActiveTokens().sizes.uiScale) {
                left();
                right();
                return;
            }
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{8, 4});
            if (ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchSame)) {
                ImGui::TableNextColumn();
                left();
                ImGui::TableNextColumn();
                // The previous cell's input baseline must not shift this cell's label.
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ImGui::GetStyle().ItemSpacing.x, 0});
                ImGui::Dummy({0, 0});
                ImGui::PopStyleVar();
                right();
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
        }
    }  // namespace

    /** @brief Renders bounded portable fields in responsive pairs without selecting transport implementations. */
    void PlayTopologyModal::DrawFields() {
        const auto &fonts = context_.theme.fonts;
        FieldPair("##TopologyIdentity", [this, &fonts] {
            Ui::FieldLabel(Text("name").c_str(), fonts);
            (void)Ui::InputTextControl("##TopologyName", draft_.name, 97, fonts);
        }, [this, &fonts] {
            Ui::FieldLabel(Text("map").c_str(), fonts);
            (void)Ui::InputTextControl("##TopologyMap", draft_.map, 257, fonts);
        });
        FieldPair("##TopologyModeClients", [this, &fonts] {
            const std::array kinds{Text("standalone").c_str(), Text("listen").c_str(), Text("dedicated").c_str()};
            Ui::FieldLabel(Text("kind").c_str(), fonts);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            (void)Ui::ComboControl("##TopologyKind", &kind_, kinds.data(), static_cast<int>(kinds.size()), fonts);
        }, [this, &fonts] {
            ImGui::BeginDisabled(kind_ == static_cast<int>(Application::PlayTopologyKind::Standalone));
            Ui::FieldLabel(Text("clients").c_str(), fonts);
            Ui::InputIntControl("##TopologyClients", &clients_, fonts);
            ImGui::EndDisabled();
        });
        ImGui::BeginDisabled(kind_ == static_cast<int>(Application::PlayTopologyKind::Standalone));
        FieldPair("##TopologyConnection", [this, &fonts] {
            Ui::FieldLabel(Text("transport").c_str(), fonts);
            (void)Ui::InputTextControl("##TopologyTransport", transport_, 21, fonts);
        }, [this, &fonts] {
            Ui::FieldLabel(Text("port").c_str(), fonts);
            Ui::InputIntControl("##TopologyPort", &port_, fonts);
        });
        Ui::FieldLabel(Text("simulation").c_str(), fonts);
        (void)Ui::InputTextControl("##TopologySimulation", simulation_, 21, fonts);
        Ui::Hint(Text("simulation_hint").c_str(), fonts);
        ImGui::EndDisabled();
    }

    /** @brief A draft must refer to the selected saved network profile before separate preset writes are available. */
    bool PlayTopologyModal::HasPresetTarget() const {
        return loaded_ && selected_ >= 0 && draft_.kind != Application::PlayTopologyKind::Standalone &&
               kind_ == static_cast<int>(draft_.kind) && draft_.simulationPreset != 0 && Identity(simulation_) == draft_.simulationPreset;
    }

    /** @brief Choose one immutable catalog without merging machine overrides into project defaults. */
    const std::vector<Application::PlayConditionPreset> &PlayTopologyModal::Presets() const {
        return page_ == Page::UserConditions ? user_.presets : projection_.presets;
    }

    /** @brief Match the saved preset identity, which may be shared by multiple profiles. */
    const Application::PlayConditionPreset *PlayTopologyModal::SavedConditions() const {
        const auto &list = Presets();
        const auto found = std::ranges::find(list, draft_.simulationPreset, &Application::PlayConditionPreset::id);
        return found == list.end() ? nullptr : &*found;
    }

    /** @brief Begin an isolated edit. Returning to the profile discards these fields without saving either document. */
    void PlayTopologyModal::EditConditions(const Page page) {
        if (!HasPresetTarget())
            return;
        page_ = page;
        const auto *saved = SavedConditions();
        const Application::PlayConditionPreset empty{.id = draft_.simulationPreset};
        const auto &value = saved ? *saved : empty;
        conditions_ = {std::to_string(value.latencyTicks),
                       std::to_string(value.jitterTicks),
                       std::to_string(value.lossPerTenThousand),
                       std::to_string(value.duplicatePerTenThousand),
                       std::to_string(value.reorderPerTenThousand),
                       std::to_string(value.bandwidthBytesPerTick),
                       value};
        for (std::size_t index = 0; index < value.timeline.size(); ++index)
            conditions_.ticks[index] = std::to_string(value.timeline[index].tick);
        errorKey_.clear();
    }

    /** @brief Preserve unsigned transport ranges and reject empty, overflowing or partially parsed fields. */
    bool PlayTopologyModal::ReadInitialConditions() {
        auto &value = conditions_.preset;
        const auto parse = []<typename Number>(const std::string &text, Number &field, const std::uint32_t limit) {
            const auto number = Identity(text);
            if (text.empty() || !number || *number > limit)
                return false;
            field = static_cast<Number>(*number);
            return true;
        };
        constexpr auto maximum = std::numeric_limits<std::uint32_t>::max();
        return parse(conditions_.latency, value.latencyTicks, maximum) &&
               parse(conditions_.jitter, value.jitterTicks, maximum - value.latencyTicks) &&
               parse(conditions_.loss, value.lossPerTenThousand, 10000) &&
               parse(conditions_.duplicate, value.duplicatePerTenThousand, 10000) &&
               parse(conditions_.reorder, value.reorderPerTenThousand, 10000) &&
               parse(conditions_.bandwidth, value.bandwidthBytesPerTick, maximum);
    }

    /** @brief Require an explicit save and reject unchanged records, stale retries and additions beyond the document limit. */
    bool PlayTopologyModal::CanSaveConditions() const {
        if (page_ == Page::Profile || !HasPresetTarget() || errorKey_ == "stale")
            return false;
        const auto *saved = SavedConditions();
        if (conditions_.remove)
            return saved != nullptr;
        const auto &value = conditions_.preset;
        return conditions_.initialValid && Application::ValidPlayConditionTimeline(value.timeline) &&
               (saved ? *saved != value : Presets().size() < 16);
    }

    /** @brief Keep invalid decimal edits visible while the application validates the typed sequence before publication. */
    void PlayTopologyModal::DrawTimeline() {
        using Action = Application::PlayConditionAction;
        const auto &fonts = context_.theme.fonts;
        auto &steps = conditions_.preset.timeline;
        auto &ticks = conditions_.ticks;
        Ui::FieldLabel(Text("timeline").c_str(), fonts);
        Ui::Hint(Text("timeline_hint").c_str(), fonts);
        const std::array actions{Text("step_clear").c_str(),      Text("step_congested").c_str(), Text("step_blackout").c_str(),
                                 Text("step_restore").c_str(),    Text("step_stall").c_str(),     Text("step_resume").c_str(),
                                 Text("step_disconnect").c_str(), Text("step_restart").c_str()};
        static_assert(actions.size() == static_cast<std::size_t>(Action::Count));
        std::size_t removed = steps.size();
        for (std::size_t index = 0; index < steps.size(); ++index) {
            ImGui::PushID(static_cast<int>(index));
            auto &step = steps[index];
            FieldPair("##ConditionStep", [&] {
                Ui::FieldLabel(Text("step_tick").c_str(), fonts);
                (void)Ui::InputTextControl("##ConditionTick", ticks[index], 21, fonts);
                step.tick = Identity(ticks[index]).value_or(0);
            }, [&] {
                Ui::FieldLabel(Text("step_action").c_str(), fonts);
                int action = static_cast<int>(step.action);
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
                if (Ui::ComboControl("##ConditionAction", &action, actions.data(), static_cast<int>(actions.size()), fonts))
                    step.action = static_cast<Action>(action);
            });
            if (Ui::Button({.label = Text("remove_step").c_str(), .variant = Ui::ButtonVariant::Secondary, .font = fonts.sans}))
                removed = index;
            ImGui::PopID();
        }
        if (removed < steps.size()) {
            steps.erase(steps.begin() + static_cast<std::ptrdiff_t>(removed));
            for (auto index = removed; index < steps.size(); ++index)
                ticks[index] = std::move(ticks[index + 1]);
        }
        const auto last = steps.empty() ? 0 : steps.back().tick;
        const bool canAppend = steps.size() < ticks.size() && last < std::numeric_limits<std::uint64_t>::max();
        if (Ui::Button(
                {.label = Text("add_step").c_str(), .variant = Ui::ButtonVariant::Secondary, .enabled = canAppend, .font = fonts.sans})) {
            ticks[steps.size()] = std::to_string(last + 1);
            steps.push_back({last + 1, Action::Congested});
            conditions_.revealAppendedStep = true;
        } else if (conditions_.revealAppendedStep) {
            // The new row and trailing button acquire their final responsive positions one frame after insertion.
            ImGui::SetScrollHereY(1.0F);
            conditions_.revealAppendedStep = false;
        }
        if (!conditions_.remove && !Application::ValidPlayConditionTimeline(steps))
            Ui::ErrorText(Text("invalid_timeline").c_str(), fonts);
    }

    /** @brief Edit only inert numeric conditions. The preview owner retains seed, revision, capabilities and activation. */
    void PlayTopologyModal::DrawConditions() {
        const auto &fonts = context_.theme.fonts;
        const bool user = page_ == Page::UserConditions;
        Ui::FieldLabel(Text(user ? "user_conditions" : "project_conditions").c_str(), fonts);
        Ui::Hint(Text(user ? "override_hint" : "project_hint").c_str(), fonts);
        Ui::FieldLabel(Text("preset_id").c_str(), fonts);
        Ui::Hint(simulation_.c_str(), fonts);
        if (SavedConditions())
            (void)Ui::CheckboxControl(Text("remove_conditions").c_str(), &conditions_.remove, fonts);
        else if (Presets().size() >= 16) {
            Ui::ErrorText(Text("preset_limit").c_str(), fonts);
            return;
        }
        const auto field = [this, &fonts](const char *key, const char *id, std::string &text) {
            Ui::FieldLabel(Text(key).c_str(), fonts);
            (void)Ui::InputTextControl(id, text, 21, fonts);
        };
        ImGui::BeginDisabled(conditions_.remove);
        FieldPair("##ConditionTiming", [&] {
            field("latency", "##ConditionLatency", conditions_.latency);
        }, [&] {
            field("jitter", "##ConditionJitter", conditions_.jitter);
        });
        FieldPair("##ConditionRates", [&] {
            field("loss", "##ConditionLoss", conditions_.loss);
        }, [&] {
            field("duplicate", "##ConditionDuplicate", conditions_.duplicate);
        });
        FieldPair("##ConditionLink", [&] {
            field("reorder", "##ConditionReorder", conditions_.reorder);
        }, [&] {
            field("bandwidth", "##ConditionBandwidth", conditions_.bandwidth);
        });
        Ui::Hint(Text("rates_hint").c_str(), fonts);
        conditions_.initialValid = ReadInitialConditions();
        if (!conditions_.remove && !conditions_.initialValid)
            Ui::ErrorText(Text("invalid_conditions").c_str(), fonts);
        DrawTimeline();
        ImGui::EndDisabled();
    }

    /** @brief Publish only the selected ID and scope through the store. A failed write preserves the draft and projections. */
    void PlayTopologyModal::SaveConditions() {
        if (!CanSaveConditions())
            return;
        auto list = Presets();
        std::erase_if(list, [this](const auto &entry) {
            return entry.id == draft_.simulationPreset;
        });
        if (!conditions_.remove)
            list.push_back(conditions_.preset);
        if (page_ == Page::UserConditions) {
            auto saved = store_->SaveUserPresets(user_.revision, std::move(list));
            if (saved.HasError()) {
                errorKey_ = ErrorKey(saved.ErrorValue());
                return;
            }
            user_ = std::move(saved).Value();
        } else {
            auto saved = store_->SaveProjectPresets(projection_.revision, std::move(list));
            if (saved.HasError()) {
                errorKey_ = ErrorKey(saved.ErrorValue());
                return;
            }
            projection_ = std::move(saved).Value();
        }
        page_ = Page::Profile;
        errorKey_.clear();
    }

    /** @brief Commit one portable profile; retain draft and projection when persistence fails. */
    void PlayTopologyModal::SaveProject() {
        const auto profile = Draft();
        if (!profile) {
            errorKey_ = "invalid";
            return;
        }
        auto saved = store_->SaveProfile(projection_.revision, *profile);
        if (saved.HasError()) {
            errorKey_ = ErrorKey(saved.ErrorValue());
            return;
        }
        projection_ = std::move(saved).Value();
        const auto selected = std::ranges::find(projection_.profiles, profile->id, &Application::PlayTopologyProfile::id);
        Select(static_cast<int>(selected - projection_.profiles.begin()));
    }

    /** @brief Selects or starts a transient portable profile; the footer owns the save action. */
    void PlayTopologyModal::DrawProject() {
        const auto &fonts = context_.theme.fonts;
        const auto metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Medium);
        float newWidth{};
        {
            Theme::ScopedTextStyle text(fonts.sans, metrics.fontSize, Theme::FontPx::Sans);
            newWidth = ImGui::CalcTextSize(Text("new").c_str()).x + metrics.paddingX * 2;
        }
        if (!projection_.profiles.empty()) {
            Ui::FieldLabel(Text("profile").c_str(), fonts);
            const Ui::ComboItemSource source{.label = [this](int index) {
                return projection_.profiles[static_cast<std::size_t>(index)].name.c_str();
            }};
            const bool sameRow = ImGui::GetContentRegionAvail().x >= newWidth + 180;
            ImGui::SetNextItemWidth(sameRow ? ImGui::GetContentRegionAvail().x - newWidth - ImGui::GetStyle().ItemSpacing.x
                                            : ImGui::GetContentRegionAvail().x);
            if (Ui::ComboControl("##TopologySelect", &selected_, static_cast<int>(projection_.profiles.size()), source, fonts))
                Select(selected_);
            if (sameRow)
                ImGui::SameLine();
        } else {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0F, ImGui::GetContentRegionAvail().x - newWidth));
        }
        if (Ui::Button({.label = Text("new").c_str(),
                        .variant = Ui::ButtonVariant::Secondary,
                        .enabled = projection_.profiles.size() < 16,
                        .font = fonts.sans}))
            Select(-1);
        DrawFields();
        Ui::Hint(Text("preset_hint").c_str(), fonts);
        const auto action = [this, &fonts](const char *key, const Page page) {
            if (Ui::Button({.label = Text(key).c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .enabled = HasPresetTarget(),
                            .font = fonts.sans}))
                EditConditions(page);
        };
        action("project_conditions", Page::ProjectConditions);
        action("user_conditions", Page::UserConditions);
    }

    /** @brief Keeps measured save/close actions bounded and right aligned, stacking only on narrow viewports. */
    bool PlayTopologyModal::DrawFooter() {
        const auto &fonts = context_.theme.fonts;
        const auto metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Medium);
        Theme::ScopedTextStyle text(fonts.sans, metrics.fontSize, Theme::FontPx::Sans);
        const bool editing = page_ != Page::Profile;
        const auto &closeText = Text(editing ? "back" : "close");
        const auto buttonWidth = [&metrics](const std::string &label) {
            return ImGui::CalcTextSize(label.c_str()).x + metrics.paddingX * 2;
        };
        const auto &fullLabel = Text(editing ? "save_conditions" : "save_project");
        const auto &saveText = buttonWidth(fullLabel) > ImGui::GetContentRegionAvail().x ? Text("save_compact") : fullLabel;
        const float closeWidth = buttonWidth(closeText);
        const float saveWidth = buttonWidth(saveText);
        const float total = closeWidth + saveWidth + ImGui::GetStyle().ItemSpacing.x;
        const bool stacked = total > ImGui::GetContentRegionAvail().x;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0F, ImGui::GetContentRegionAvail().x - (stacked ? closeWidth : total)));
        const bool close = Ui::Button({.label = closeText.c_str(), .variant = Ui::ButtonVariant::Secondary, .font = fonts.sans});
        if (stacked)
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0F, ImGui::GetContentRegionAvail().x - saveWidth));
        else
            ImGui::SameLine();
        const bool enabled = editing ? CanSaveConditions() : loaded_ && Draft().has_value();
        if (Ui::Button({.label = saveText.c_str(), .enabled = enabled, .font = fonts.sans})) {
            if (editing)
                SaveConditions();
            else
                SaveProject();
        }
        if (close && editing) {
            page_ = Page::Profile;
            errorKey_.clear();
        }
        return close && !editing;
    }

    /** @brief Replace the portable profile projection only after complete successful reloading. */
    void PlayTopologyModal::Reload() {
        const auto loaded = store_->Reload();
        if (loaded.HasValue()) {
            loaded_ = true;
            projection_ = store_->Project();
            user_ = store_->User();
            Select(projection_.profiles.empty() ? -1 : 0);
        } else
            errorKey_ = ErrorKey(loaded.ErrorValue());
    }

    ModalFrameResult PlayTopologyModal::Draw() {
        Ui::ScopedModalShell shell({.id = "PlayTopologyProfiles",
                                    .title = Text("title").c_str(),
                                    .requestedSize = {720, 500},
                                    .viewportPadding = 32,
                                    .minimumWidth = 280,
                                    .minimumHeight = 240,
                                    .headerHeight = 38,
                                    .headerHorizontalPadding = 13,
                                    .footerHeight = ImGui::GetMainViewport()->WorkSize.x < 500.0F * Theme::GetActiveTokens().sizes.uiScale
                                                        ? 100.0F
                                                        : 60.0F,
                                    .foregroundBorder = true,
                                    .closeButtonVariant = Ui::CloseButtonVariant::Compact,
                                    .titleFontSize = Theme::TextPx::Label()},
                                   context_.theme.fonts);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{20, 14});
        // Reserve the scroll lane before the first layout, including narrow stacked forms.
        ImGui::BeginChild(page_ == Page::Profile ? "##TopologyBody" : "##ConditionBody", {0, shell.BodyHeight()}, false,
                          ImGuiWindowFlags_AlwaysUseWindowPadding | ImGuiWindowFlags_AlwaysVerticalScrollbar);
        ImGui::PushTextWrapPos(0);
        ImGui::BeginDisabled(!loaded_);
        if (page_ == Page::Profile)
            DrawProject();
        else
            DrawConditions();
        ImGui::EndDisabled();
        if (!errorKey_.empty()) {
            Ui::ErrorText(Text(errorKey_.c_str()).c_str(), context_.theme.fonts);
            if (Ui::Button({.label = Text("reload").c_str(), .variant = Ui::ButtonVariant::Secondary, .font = context_.theme.fonts.sans}))
                Reload();
        }
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        shell.BeginFooter({20, 12});
        const bool close = DrawFooter();
        shell.EndFooter();
        return close || shell.CloseRequested() ? ModalFrameResult::RequestClose(ModalCloseReason::Cancelled) : ModalFrameResult::None();
    }
}  // namespace Horo::Editor
