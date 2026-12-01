#include "SourceTabProjection.h"

#include "Horo/Editor/SourceDocumentService.h"
#include "Horo/Editor/WorkspacePanelHost.h"

#include <algorithm>
#include <cstddef>

namespace Horo::Editor {
    /** @copydoc RefreshSourceTabProjection */
    SourceDocumentSnapshot RefreshSourceTabProjection(WorkspacePanelHost &host, const SourceDocumentService &documents,
                                                      std::vector<SourceDocumentSnapshot> &snapshots,
                                                      std::vector<SourceHistoryState> &history) {
        const auto active = host.ActiveDocument();
        SourceDocumentSnapshot focused;
        std::size_t sourceCount = 0;
        const auto tabCount = host.DocumentTabs().size();
        // Reacquire the tab at each iteration because writing its dirty flag mutates the host.
        for (std::size_t tab = 0; tab < tabCount; ++tab) {
            if (host.DocumentTabs()[tab].identity.key.kind != DocumentKind::Source)
                continue;
            const auto instance = host.DocumentTabs()[tab].identity.instance;
            const auto slot = sourceCount++;
            const auto source = documents.Snapshot(instance);
            if (source.HasError()) {
                if (slot < snapshots.size())
                    snapshots[slot] = {};
                else
                    snapshots.emplace_back();
                continue;
            }
            if (active == instance)
                focused = source.Value();
            const auto first = snapshots.begin() + static_cast<std::ptrdiff_t>(slot);
            if (const auto cached = std::find_if(first, snapshots.end(),
                                                 [&](const SourceDocumentSnapshot &candidate) {
                return candidate.SharesStateWith(source.Value());
            });
                cached != snapshots.end()) {
                // Reorder leases without recomputing byte-derived dirty state for unchanged publications.
                std::rotate(first, cached, cached + 1);
                continue;
            }
            static_cast<void>(host.SetDocumentDirty(instance, source.Value().Dirty()));
            if (slot < snapshots.size() && snapshots[slot].Identity().instance == instance)
                snapshots[slot] = source.Value();
            else
                snapshots.insert(first, source.Value());
        }
        snapshots.resize(sourceCount);

        history.clear();
        history.reserve(snapshots.size());
        for (const auto &tab : host.DocumentTabs()) {
            if (tab.identity.key.kind != DocumentKind::Source)
                continue;
            const auto state = documents.History(tab.identity.instance);
            history.push_back(state.HasValue() ? state.Value() : SourceHistoryState{});
        }
        return focused;
    }
}  // namespace Horo::Editor
