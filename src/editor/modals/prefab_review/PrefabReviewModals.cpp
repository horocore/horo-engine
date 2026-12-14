#include "PrefabReviewModals.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/EditorUiModal.h"
#include "Horo/Editor/EditorUiStack.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <format>
#include <imgui.h>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Confirms the exact two paths without granting access during read-only review. */
        class PrefabApplyRecoveryModal final : public EditorModal {
        public:
            PrefabApplyRecoveryModal(const EditorGuiContext &context, std::array<std::string, 2> paths,
                                     const PrefabApplyRecoveryAction action, std::function<PrefabApplyRecoveryNotice()> confirm)
                : EditorModal(GuiLocalizationScope{"workspace.paired_recovery"}), context_(context), paths_(std::move(paths)),
                  action_(action), confirm_(std::move(confirm)) {}

            ModalId Id() const override {
                return ModalId{0x5046424150524356ULL};
            }

            ModalPresentation Presentation() const override {
                return {.size = ModalSizePolicy::Medium, .dimWorkspace = true};
            }

            ModalClosePolicy ClosePolicy() const override {
                return {};
            }

            Result<void> OnOpen(EditorModalContext &) override {
                return Result<void>::Success();
            }

            CloseDecision CanClose(ModalCloseReason) override {
                return CloseDecision::Allow;
            }

            ModalFrameResult Draw() override {
                const auto &fonts = context_.theme.fonts;
                const auto &tokens = Theme::GetActiveTokens();
                const auto metrics = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Medium);
                const float footerHeight = (metrics.minimumHeight * 2.0F + tokens.spacing.propertyRowGap) / tokens.sizes.uiScale + 24.0F;
                Ui::ScopedModalShell modal({.id = "PrefabApplyRecovery",
                                            .title = Text("title").c_str(),
                                            .requestedSize = {600.0F, 380.0F},
                                            .minimumWidth = 240.0F,
                                            .minimumHeight = 280.0F,
                                            .footerHeight = footerHeight},
                                           fonts);
                const bool keep = action_ == PrefabApplyRecoveryAction::KeepPublished;
                {
                    const Ui::ScopedContentRegion body({.id = "##PrefabApplyRecoveryReview", .size = {0, modal.BodyHeight()}});
                    if (body.IsVisible())
                        DrawReview(ImGui::GetContentRegionAvail().x, keep);
                }
                modal.BeginFooter({16, 12});
                bool restored = false;
                if (Ui::Button({.label = Text(keep ? "keep" : "restore").c_str(),
                                .font = fonts.sans,
                                .style = {.width = Ui::StyleWidth::FillAvailable}})) {
                    notice_ = confirm_();
                    restored = notice_ == PrefabApplyRecoveryNotice::None;
                }
                const bool cancelled = Ui::Button({.label = Text("cancel").c_str(),
                                                   .variant = Ui::ButtonVariant::Secondary,
                                                   .font = fonts.sans,
                                                   .style = {.width = Ui::StyleWidth::FillAvailable}});
                modal.EndFooter();
                if (restored)
                    return ModalFrameResult::RequestClose(ModalCloseReason::Completed);
                return cancelled || modal.CloseRequested() ? ModalFrameResult::RequestClose(ModalCloseReason::Cancelled)
                                                           : ModalFrameResult::None();
            }

        private:
            /** @brief Draws the selected recovery action, paths, and latest result. */
            void DrawReview(const float width, const bool keep) const {
                const auto &fonts = context_.theme.fonts;
                Ui::WrappedText(width, Text(keep ? "keep_description" : "description"), Theme::Text(), fonts);
                for (const auto &path : paths_)
                    Ui::WrappedText(width, path, Theme::Muted(), fonts);
                if (notice_ != PrefabApplyRecoveryNotice::None)
                    Ui::WrappedText(width, Text(notice_ == PrefabApplyRecoveryNotice::Blocked ? "blocked" : "failed"), Theme::Warn(),
                                    fonts);
            }

            [[nodiscard]] const std::string &Text(const char *key) const {
                return LocalizedText(context_.localization, key);
            }

            const EditorGuiContext &context_;
            std::array<std::string, 2> paths_;
            PrefabApplyRecoveryAction action_;
            std::function<PrefabApplyRecoveryNotice()> confirm_;
            PrefabApplyRecoveryNotice notice_{};
        };

        /** @brief Read-only view of one stable source comparison. Keep sends only a fenced owner intent. */
        class PrefabExternalComparisonModal final : public EditorModal {
        public:
            PrefabExternalComparisonModal(const EditorGuiContext &context, std::shared_ptr<const PrefabExternalDifferences> comparison,
                                          std::function<void()> keep)
                : EditorModal(GuiLocalizationScope{"workspace.prefab_document"}), context_(context), comparison_(std::move(comparison)),
                  keep_(std::move(keep)) {}

            ModalId Id() const override {
                return ModalId{0x504642434F4D5041ULL};
            }

            ModalPresentation Presentation() const override {
                return {.size = ModalSizePolicy::Medium, .dimWorkspace = true};
            }

            ModalClosePolicy ClosePolicy() const override {
                return {};
            }

            Result<void> OnOpen(EditorModalContext &) override {
                return Result<void>::Success();
            }

            CloseDecision CanClose(ModalCloseReason) override {
                return CloseDecision::Allow;
            }

            ModalFrameResult Draw() override {
                const auto &title = Text("compare");
                Ui::ScopedModalShell modal({.id = "PrefabExternalComparison",
                                            .title = title.c_str(),
                                            .requestedSize = {740.0F, 510.0F},
                                            .footerHeight = 0.0F,
                                            .showClose = true},
                                           context_.theme.fonts);
                if (Ui::Button({.label = Text("keep").c_str(), .font = context_.theme.fonts.sans})) {
                    keep_();
                    return ModalFrameResult::RequestClose(ModalCloseReason::Completed);
                }
                Ui::VerticalStack({.id = "##PrefabCompareBody", .fillHeight = true}, [&] {
                    DrawDifferences();
                });
                return modal.CloseRequested() ? ModalFrameResult::RequestClose(ModalCloseReason::Cancelled) : ModalFrameResult::None();
            }

        private:
            [[nodiscard]] const std::string &Text(const char *key) const {
                return LocalizedText(context_.localization, key);
            }

            void DrawDifferences() const {
                if (comparison_->diskError) {
                    Ui::ErrorText(Text("compare_unavailable").c_str(), context_.theme.fonts);
                    const auto code = comparison_->diskError->code.Value();
                    ImGui::TextUnformatted(code.data(), code.data() + code.size());
                    return;
                }
                if (comparison_->compositionChanged)
                    ImGui::TextUnformatted(Text("composition_changed").c_str());
                if (comparison_->members.empty() && !comparison_->compositionChanged)
                    ImGui::TextUnformatted(Text("no_member_changes").c_str());
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(comparison_->members.size()));
                while (clipper.Step()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        const auto &member = comparison_->members[static_cast<std::size_t>(row)];
                        const auto *key = member.change == PrefabExternalChange::DraftOnly  ? "draft_only"
                                          : member.change == PrefabExternalChange::DiskOnly ? "disk_only"
                                                                                            : "member_changed";
                        auto label = std::format("{}  {}  {}  /  {}", member.localObjectSlot, Text(key), member.draftName, member.diskName);
                        if (member.parentChanged)
                            label += std::format("  [{}]", Text("parent_changed"));
                        if (member.transformChanged)
                            label += std::format("  [{}]", Text("transform_changed"));
                        if (member.payloadChanged)
                            label += std::format("  [{}]", Text("payload_changed"));
                        ImGui::TextUnformatted(label.c_str());
                    }
                }
            }

            const EditorGuiContext &context_;
            std::shared_ptr<const PrefabExternalDifferences> comparison_;
            std::function<void()> keep_;
        };

    }  // namespace

    /** @copydoc MakePrefabApplyRecoveryModal */
    std::unique_ptr<EditorModal> MakePrefabApplyRecoveryModal(const EditorGuiContext &context, std::array<std::string, 2> paths,
                                                              const PrefabApplyRecoveryAction action,
                                                              std::function<PrefabApplyRecoveryNotice()> confirm) {
        return std::make_unique<PrefabApplyRecoveryModal>(context, std::move(paths), action, std::move(confirm));
    }

    /** @copydoc MakePrefabExternalComparisonModal */
    std::unique_ptr<EditorModal> MakePrefabExternalComparisonModal(const EditorGuiContext &context,
                                                                   std::shared_ptr<const PrefabExternalDifferences> differences,
                                                                   std::function<void()> keep) {
        return std::make_unique<PrefabExternalComparisonModal>(context, std::move(differences), std::move(keep));
    }
}  // namespace Horo::Editor
