#include "Horo/Editor/WorkspacePanelPresentation.h"

#include <memory>
#include <utility>

namespace Horo::Editor {
    /** @copydoc WorkspacePanelPresentation::WorkspacePanelPresentation */
    WorkspacePanelPresentation::WorkspacePanelPresentation() {
        auto left =
            std::make_unique<LayoutNode>(TabStackNode{.id = "workspace.left", .tabs = {"horo.hierarchy"}, .activeTab = "horo.hierarchy"});
        auto document =
            std::make_unique<LayoutNode>(TabStackNode{.id = "workspace.document", .tabs = {"horo.viewport"}, .activeTab = "horo.viewport"});
        auto right =
            std::make_unique<LayoutNode>(TabStackNode{.id = "workspace.right", .tabs = {"horo.inspector"}, .activeTab = "horo.inspector"});

        auto documentAndRight = std::make_unique<LayoutNode>(SplitNode{.id = "workspace.document_right",
                                                                       .axis = WorkspaceSplitAxis::Horizontal,
                                                                       .ratio = 0.72F,
                                                                       .first = std::move(document),
                                                                       .second = std::move(right)});
        m_layout.root = LayoutNode(SplitNode{.id = "workspace.root",
                                             .axis = WorkspaceSplitAxis::Horizontal,
                                             .ratio = 0.24F,
                                             .first = std::move(left),
                                             .second = std::move(documentAndRight)});
    }
}  // namespace Horo::Editor
