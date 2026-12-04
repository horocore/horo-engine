#pragma once

/** @file SourceTabProjection.h @brief Retained workspace publication of source tabs and their history. */

#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditingTypes.h"

#include <vector>

namespace Horo::Editor {
    class SourceDocumentService;
    class WorkspacePanelHost;

    /** @brief Projects current source document leases and history in source tab order.
     * @param host Workspace tab owner. Dirty badges follow newly observed source publications.
     * @param documents Current owner-thread source document service.
     * @param snapshots Retained snapshot slots from the previous refresh, reused in place.
     * @param history Retained history slots in the same order as the snapshots.
     * @return The focused source snapshot, or an empty lease when the focus has no live source owner.
     * @details Missing source owners keep empty slots so later tabs retain their alignment.
     */
    [[nodiscard]] SourceDocumentSnapshot RefreshSourceTabProjection(WorkspacePanelHost &host, const SourceDocumentService &documents,
                                                                    std::vector<SourceDocumentSnapshot> &snapshots,
                                                                    std::vector<SourceHistoryState> &history);
}  // namespace Horo::Editor
