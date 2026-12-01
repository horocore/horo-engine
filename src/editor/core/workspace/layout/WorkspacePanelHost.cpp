#include "Horo/Editor/WorkspacePanelHost.h"

#include "Horo/Editor/WorkspaceLayoutPersistence.h"

#include <algorithm>
#include <iterator>
#include <type_traits>
#include <variant>

namespace Horo::Editor {
    namespace {
        bool ContainsPanel(const LayoutNode &node, const std::string_view panelId) {
            return std::visit([&]<typename NodeValue>(const NodeValue &value) {
                using NodeType = std::decay_t<NodeValue>;
                if constexpr (std::is_same_v<NodeType, SplitNode>) {
                    return (value.first != nullptr && ContainsPanel(*value.first, panelId)) ||
                           (value.second != nullptr && ContainsPanel(*value.second, panelId));
                } else if constexpr (std::is_same_v<NodeType, TabStackNode>) {
                    return std::ranges::find(value.tabs, panelId) != value.tabs.end();
                } else {
                    return value.panel == panelId;
                }
            }, node.value);
        }

        bool SplitAround(LayoutNode &node, const std::string_view targetNodeId, const std::string_view panelId,
                         const WorkspacePanelHost::DropKind kind) {
            if (const bool isTarget = std::visit(
                    [&]<typename NodeValue>(const NodeValue &value) {
                return value.id == targetNodeId;
            }, node.value);
                isTarget) {
                const bool horizontal = kind == WorkspacePanelHost::DropKind::SplitLeft || kind == WorkspacePanelHost::DropKind::SplitRight;
                const bool panelFirst = kind == WorkspacePanelHost::DropKind::SplitLeft || kind == WorkspacePanelHost::DropKind::SplitTop;
                auto original = std::make_unique<LayoutNode>(std::move(node));
                auto panel = std::make_unique<LayoutNode>(
                    PanelNode{.id = std::string(targetNodeId) + ".panel." + std::string(panelId), .panel = std::string(panelId)});
                SplitNode split{.id = std::string(targetNodeId) + ".split." + std::string(panelId),
                                .axis = horizontal ? WorkspaceSplitAxis::Horizontal : WorkspaceSplitAxis::Vertical,
                                .ratio = 0.5F};
                if (panelFirst) {
                    split.first = std::move(panel);
                    split.second = std::move(original);
                } else {
                    split.first = std::move(original);
                    split.second = std::move(panel);
                }
                node = LayoutNode(std::move(split));
                return true;
            }

            return std::visit([&]<typename NodeValue>(NodeValue &value) {
                using NodeType = std::decay_t<NodeValue>;
                if constexpr (std::is_same_v<NodeType, SplitNode>) {
                    return (value.first != nullptr && SplitAround(*value.first, targetNodeId, panelId, kind)) ||
                           (value.second != nullptr && SplitAround(*value.second, targetNodeId, panelId, kind));
                }
                return false;
            }, node.value);
        }

        /** @brief Finds the tab for an instance while preserving the caller's const access. */
        [[nodiscard]] auto FindDocumentTab(auto &tabs, const DocumentInstanceId instance) {
            return std::ranges::find_if(tabs, [instance](const WorkspaceDocumentTab &tab) {
                return tab.identity.instance == instance;
            });
        }

        [[nodiscard]] bool ContainsDocumentKey(const std::vector<SerializedDocumentOpenKey> &documents,
                                               const SerializedDocumentOpenKey &candidate) {
            return std::ranges::find(documents, candidate) != documents.end();
        }
    }  // namespace

    /** @copydoc WorkspacePanelHost::WorkspacePanelHost() */
    WorkspacePanelHost::WorkspacePanelHost()
        : m_ownedPresentation(std::in_place), m_presentation(*m_ownedPresentation) {}

    /** @copydoc WorkspacePanelHost::WorkspacePanelHost(WorkspacePanelPresentation &, DocumentIdentityRegistry &) */
    WorkspacePanelHost::WorkspacePanelHost(WorkspacePanelPresentation &presentation, DocumentIdentityRegistry &registry) noexcept
        : m_presentation(presentation), m_documentRegistry_(&registry) {}

    /** @copydoc WorkspacePanelHost::AttachDocumentIdentityRegistry */
    void WorkspacePanelHost::AttachDocumentIdentityRegistry(DocumentIdentityRegistry &registry) noexcept {
        if (m_presentation.m_documentTabs.empty())
            m_documentRegistry_ = &registry;
    }

    WorkspaceLayoutOperationResult WorkspacePanelHost::OpenPanel(const std::string_view panelId, const std::string_view stackId) {
        using enum WorkspaceLayoutOperationCode;
        if (panelId.empty())
            return {UnknownPanel};
        auto *stack = Layout().FindTabStack(stackId);
        if (stack == nullptr)
            return {UnknownStack};
        if (ContainsPanel(Layout().root, panelId))
            return {UnknownPanel};
        stack->tabs.emplace_back(panelId);
        stack->activeTab = stack->tabs.back();
        return {};
    }

    WorkspaceLayoutOperationResult WorkspacePanelHost::MovePanel(const std::string_view panelId, const TabPlacement &placement) {
        if (panelId == "horo.viewport")
            return {WorkspaceLayoutOperationCode::UnknownPanel};
        return Layout().MoveTab(panelId, placement);
    }

    WorkspaceLayoutOperationResult WorkspacePanelHost::ClosePanel(const std::string_view panelId) {
        if (panelId == "horo.viewport")
            return {WorkspaceLayoutOperationCode::UnknownPanel};
        return Layout().CloseTab(panelId);
    }

    WorkspaceLayoutOperationResult WorkspacePanelHost::SetActiveTab(const std::string_view stackId, const std::string_view panelId) {
        using enum WorkspaceLayoutOperationCode;
        auto *stack = Layout().FindTabStack(stackId);
        if (stack == nullptr)
            return {UnknownStack};
        if (std::ranges::find(stack->tabs, panelId) == stack->tabs.end()) {
            return {UnknownPanel};
        }
        stack->activeTab = std::string(panelId);
        return {};
    }

    WorkspaceLayoutOperationResult WorkspacePanelHost::DockPanel(const std::string_view panelId, const std::string_view targetNodeId,
                                                                 const DropKind kind) {
        using enum WorkspaceLayoutOperationCode;
        if (panelId.empty() || panelId == "horo.viewport")
            return {UnknownPanel};
        auto &layout = Layout();
        if (layout.FindNode(targetNodeId) == nullptr)
            return {UnknownStack};
        // The document region is one fixed stack. It accepts tabs but never another dock.
        if (targetNodeId == "workspace.document" && kind != DropKind::TabCenter)
            return {UnknownStack};

        const WorkspaceLayout backup = layout;
        const bool alreadyPresent = ContainsPanel(layout.root, panelId);
        if (kind == DropKind::TabCenter) {
            auto *stack = layout.FindTabStack(targetNodeId);
            if (stack == nullptr)
                return {UnknownStack};
            if (alreadyPresent) {
                const auto result = layout.MoveTab(panelId, TabPlacement{std::string(targetNodeId), std::nullopt});
                if (!result.Succeeded())
                    layout = backup;
                return result;
            }
            stack->tabs.emplace_back(panelId);
            stack->activeTab = stack->tabs.back();
            return {};
        }

        if (alreadyPresent && !layout.CloseTab(panelId).Succeeded()) {
            layout = backup;
            return {UnknownPanel};
        }
        if (!SplitAround(layout.root, targetNodeId, panelId, kind)) {
            layout = backup;
            return {UnknownStack};
        }
        return {};
    }

    /** @copydoc WorkspacePanelHost::OpenDocument */
    Result<DocumentOpenResult> WorkspacePanelHost::OpenDocument(const DocumentOpenKey &key) {
        const Result<SerializedDocumentOpenKey> serialized = SerializeDocumentOpenKey(key);
        if (serialized.HasError())
            return Result<DocumentOpenResult>::Failure(serialized.ErrorValue());

        const Result<DocumentOpenResult> opened = m_documentRegistry_->Open(key);
        if (opened.HasError())
            return opened;

        const DocumentIdentity identity = opened.Value().identity;
        auto &tabs = m_presentation.m_documentTabs;
        if (FindDocumentTab(tabs, identity.instance) == tabs.end()) {
            tabs.push_back(WorkspaceDocumentTab{.identity = identity});
            auto &persisted = Layout().openDocuments;
            if (!ContainsDocumentKey(persisted, serialized.Value()))
                persisted.push_back(serialized.Value());
        }
        m_presentation.m_activeDocument = identity.instance;
        return opened;
    }

    /** @copydoc WorkspacePanelHost::CloseDocument */
    Result<void> WorkspacePanelHost::CloseDocument(const DocumentInstanceId instance, const WorkspaceDocumentClosePolicy policy) {
        auto &tabs = m_presentation.m_documentTabs;
        const auto tab = FindDocumentTab(tabs, instance);
        if (tab == tabs.end())
            return Result<void>::Failure(MakeError(WorkspaceDocumentErrors::DocumentUnknown));
        if (tab->dirty && policy == WorkspaceDocumentClosePolicy::RequireClean)
            return Result<void>::Failure(MakeError(WorkspaceDocumentErrors::DirtyDocument));

        const DocumentOpenKey key = tab->identity.key;
        if (const Result<void> closed = m_documentRegistry_->Close(instance); closed.HasError())
            return closed;

        if (const Result<SerializedDocumentOpenKey> serialized = SerializeDocumentOpenKey(key); serialized.HasValue()) {
            std::erase(Layout().openDocuments, serialized.Value());
        }
        const auto index = static_cast<std::size_t>(tab - tabs.begin());
        tabs.erase(tab);
        auto &active = m_presentation.m_activeDocument;
        if (active == instance)
            active = tabs.empty() ? std::nullopt : std::optional{tabs[std::min(index, tabs.size() - 1)].identity.instance};
        return Result<void>::Success();
    }

    /** @copydoc WorkspacePanelHost::SetDocumentDirty */
    Result<void> WorkspacePanelHost::SetDocumentDirty(const DocumentInstanceId instance, const bool dirty) {
        auto &tabs = m_presentation.m_documentTabs;
        const auto tab = FindDocumentTab(tabs, instance);
        if (tab == tabs.end())
            return Result<void>::Failure(MakeError(WorkspaceDocumentErrors::DocumentUnknown));
        tab->dirty = dirty;
        return Result<void>::Success();
    }

    /** @copydoc WorkspacePanelHost::FocusDocument */
    Result<void> WorkspacePanelHost::FocusDocument(const DocumentInstanceId instance) {
        const auto &tabs = m_presentation.m_documentTabs;
        if (FindDocumentTab(tabs, instance) == tabs.end())
            return Result<void>::Failure(MakeError(WorkspaceDocumentErrors::DocumentUnknown));
        m_presentation.m_activeDocument = instance;
        return Result<void>::Success();
    }

    /** @copydoc WorkspacePanelHost::MoveDocument */
    Result<void> WorkspacePanelHost::MoveDocument(const DocumentInstanceId instance, const std::optional<DocumentInstanceId> before) {
        auto &currentTabs = m_presentation.m_documentTabs;
        const auto source = FindDocumentTab(currentTabs, instance);
        if (source == currentTabs.end() || (before && FindDocumentTab(currentTabs, *before) == currentTabs.end()))
            return Result<void>::Failure(MakeError(WorkspaceDocumentErrors::DocumentUnknown));
        if (before == instance)
            return Result<void>::Success();
        auto tabs = currentTabs;
        const auto position = std::next(tabs.begin(), source - currentTabs.begin());
        const auto moving = *position;
        tabs.erase(position);
        tabs.insert(before ? FindDocumentTab(tabs, *before) : tabs.end(), moving);
        std::vector<SerializedDocumentOpenKey> persisted;
        persisted.reserve(tabs.size());
        for (const auto &tab : tabs) {
            const auto key = SerializeDocumentOpenKey(tab.identity.key);
            if (key.HasError())
                return Result<void>::Failure(key.ErrorValue());
            persisted.push_back(key.Value());
        }
        currentTabs.swap(tabs);
        Layout().openDocuments.swap(persisted);
        return Result<void>::Success();
    }

    /** @copydoc WorkspacePanelHost::RefreshDocuments */
    void WorkspacePanelHost::RefreshDocuments() {
        auto &currentTabs = m_presentation.m_documentTabs;
        if (std::ranges::all_of(currentTabs, [this](const WorkspaceDocumentTab &tab) {
            return m_documentRegistry_->IsCurrent(tab.identity);
        }))
            return;
        std::vector<WorkspaceDocumentTab> tabs;
        std::vector<SerializedDocumentOpenKey> persisted;
        tabs.reserve(currentTabs.size());
        persisted.reserve(currentTabs.size());
        for (const auto &tab : currentTabs) {
            const auto current = m_documentRegistry_->Find(tab.identity.instance);
            if (!current)
                continue;
            const auto key = SerializeDocumentOpenKey(current->key);
            if (key.HasError())
                continue;
            tabs.emplace_back(*current, tab.dirty);
            persisted.push_back(key.Value());
        }
        auto &active = m_presentation.m_activeDocument;
        if (active && FindDocumentTab(tabs, *active) == tabs.end()) {
            const auto previous = FindDocumentTab(currentTabs, *active);
            const auto index = previous == currentTabs.end() ? 0U : static_cast<std::size_t>(previous - currentTabs.begin());
            active = tabs.empty() ? std::nullopt : std::optional{tabs[std::min(index, tabs.size() - 1)].identity.instance};
        }
        currentTabs.swap(tabs);
        Layout().openDocuments.swap(persisted);
    }

    /** @copydoc WorkspacePanelHost::CloseDocumentTabs */
    bool WorkspacePanelHost::CloseDocumentTabs(const std::span<const WorkspaceDocumentTab> tabs, std::string *error) {
        for (const WorkspaceDocumentTab &tab : tabs) {
            if (const Result<void> closed = m_documentRegistry_->Close(tab.identity.instance); closed.HasError()) {
                if (error)
                    *error = closed.ErrorValue().message;
                return false;
            }
        }
        return true;
    }

    /** @copydoc WorkspacePanelHost::ReopenDocumentTabs */
    std::vector<WorkspaceDocumentTab> WorkspacePanelHost::ReopenDocumentTabs(const std::span<const WorkspaceDocumentTab> tabs) {
        std::vector<WorkspaceDocumentTab> reopenedTabs;
        reopenedTabs.reserve(tabs.size());
        for (const WorkspaceDocumentTab &tab : tabs) {
            const Result<DocumentOpenResult> reopened = m_documentRegistry_->Open(tab.identity.key);
            if (reopened.HasError())
                continue;
            reopenedTabs.push_back(WorkspaceDocumentTab{.identity = reopened.Value().identity, .dirty = tab.dirty});
        }
        return reopenedTabs;
    }

    /** @copydoc WorkspacePanelHost::RestoreDocumentSnapshot */
    void WorkspacePanelHost::RestoreDocumentSnapshot(const WorkspaceLayout &layout, const std::span<const WorkspaceDocumentTab> tabs,
                                                     const std::optional<DocumentOpenKey> &activeKey) {
        Layout() = layout;
        auto &reopened = m_presentation.m_documentTabs;
        reopened = ReopenDocumentTabs(tabs);
        auto &focused = m_presentation.m_activeDocument;
        focused.reset();
        if (activeKey.has_value()) {
            const auto active = std::ranges::find_if(reopened, [&](const WorkspaceDocumentTab &tab) {
                return tab.identity.key == activeKey.value();
            });
            if (active != reopened.end())
                focused = active->identity.instance;
        }
        if (!focused && !reopened.empty())
            focused = reopened.front().identity.instance;
    }

    /** @copydoc WorkspacePanelHost::OpenRestoredDocumentTabs */
    Result<std::vector<WorkspaceDocumentTab>> WorkspacePanelHost::OpenRestoredDocumentTabs(
        const std::span<const SerializedDocumentOpenKey> documents, std::string *error) {
        std::vector<WorkspaceDocumentTab> restoredTabs;
        restoredTabs.reserve(documents.size());
        for (const SerializedDocumentOpenKey &serialized : documents) {
            const Result<DocumentOpenKey> key = DeserializeDocumentOpenKey(serialized);
            if (key.HasError()) {
                if (error)
                    *error = "workspace document identity is invalid";
                static_cast<void>(CloseDocumentTabs(restoredTabs, nullptr));
                return Result<std::vector<WorkspaceDocumentTab>>::Failure(key.ErrorValue());
            }
            const Result<DocumentOpenResult> opened = m_documentRegistry_->Open(key.Value());
            if (opened.HasError()) {
                if (error)
                    *error = opened.ErrorValue().message;
                static_cast<void>(CloseDocumentTabs(restoredTabs, nullptr));
                return Result<std::vector<WorkspaceDocumentTab>>::Failure(opened.ErrorValue());
            }
            restoredTabs.push_back(WorkspaceDocumentTab{.identity = opened.Value().identity});
        }
        return Result<std::vector<WorkspaceDocumentTab>>::Success(std::move(restoredTabs));
    }

    bool WorkspacePanelHost::SaveLayout(DurableFileSystem &files, AtomicFileReplacementReceipt &receipt, const std::filesystem::path &path,
                                        std::string *error) const {
        return WorkspaceLayoutPersistence::Save(files, receipt, path, Layout(), error);
    }

    bool WorkspacePanelHost::RestoreLayout(const std::filesystem::path &path, std::string *error) {
        auto restored = WorkspaceLayoutPersistence::Load(path, error);
        if (!restored.has_value())
            return false;

        const std::vector<WorkspaceDocumentTab> previousTabs = m_presentation.m_documentTabs;
        const auto previousActive = ActiveDocument();
        const WorkspaceLayout previousLayout = Layout();
        const auto previousActiveTab =
            previousActive.has_value() ? FindDocumentTab(previousTabs, previousActive.value()) : previousTabs.end();
        const std::optional<DocumentOpenKey> previousActiveKey =
            previousActiveTab != previousTabs.end() ? std::optional{previousActiveTab->identity.key} : std::nullopt;

        if (!CloseDocumentTabs(previousTabs, error)) {
            RestoreDocumentSnapshot(previousLayout, previousTabs, previousActiveKey);
            return false;
        }
        Result<std::vector<WorkspaceDocumentTab>> restoredTabs = OpenRestoredDocumentTabs(restored->openDocuments, error);
        if (restoredTabs.HasError()) {
            RestoreDocumentSnapshot(previousLayout, previousTabs, previousActiveKey);
            return false;
        }

        Layout() = std::move(*restored);
        auto &tabs = m_presentation.m_documentTabs;
        tabs = std::move(restoredTabs).Value();
        m_presentation.m_activeDocument = tabs.empty() ? std::nullopt : std::optional{tabs.front().identity.instance};
        return true;
    }

}  // namespace Horo::Editor
