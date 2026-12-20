#pragma once

/** @file PrefabAssetMutation.h @brief Check retained Prefab and Scene owners before browser filesystem mutations. */

#include "Horo/Assets/AssetRegistrySnapshot.h"
#include "Horo/Prefab/PrefabDocument.h"
#include "Horo/Scene/SceneSourceModel.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentSession.h"

#include <algorithm>
#include <memory>
#include <span>
#include <string_view>

namespace Horo::Editor::PrefabAssetMutation {
    /** @brief Match an exact source, its companion files or a containing directory at a path boundary. */
    [[nodiscard]] inline bool AffectsSource(std::string_view entry, std::string_view source) noexcept {
        if (source.starts_with(entry))
            return source.size() == entry.size() || source[entry.size()] == '/';
        if (!entry.starts_with(source))
            return false;
        const auto suffix = entry.substr(source.size());
        return suffix == ".horo" || suffix == ".meta";
    }

    /** @brief Match a retained document's accepted path and the latest registered path of its identity. */
    [[nodiscard]] inline bool HasSourceOwner(std::string_view entry, const Assets::AssetRegistrySnapshot &current,
                                             std::span<const std::unique_ptr<PrefabDocumentSession>> documents) {
        return std::ranges::any_of(documents, [&](const auto &document) {
            const auto view = document->Snapshot();
            if (AffectsSource(entry, view.identity.key.source.Value()))
                return true;
            const auto *record = current.Find(view.source->Data().assetId);
            return record && AffectsSource(entry, record->sourcePath.String());
        });
    }

    /** @brief Resolve live dependencies by current identity, falling back to the browser's last known record if absent. */
    [[nodiscard]] inline bool HasLiveReference(std::string_view entry, const Assets::AssetRegistrySnapshot &current,
                                               const Assets::AssetRegistrySnapshot &displayed,
                                               std::span<const SceneSource::ScenePrefabInstance> placements,
                                               std::span<const std::unique_ptr<PrefabDocumentSession>> documents) {
        const auto refersToEntry = [&](Assets::AssetId id) {
            const auto *record = current.Find(id);
            if (!record)
                record = displayed.Find(id);
            // A type mismatch invalidates resolution, but does not erase the authored AssetId reference.
            return record && AffectsSource(entry, record->sourcePath.String());
        };
        if (std::ranges::any_of(placements, [&](const auto &instance) {
            return refersToEntry(instance.sourcePrefab.Asset());
        }))
            return true;
        return std::ranges::any_of(documents, [&](const auto &document) {
            return std::ranges::any_of(document->Snapshot().source->Data().referencedAssets, refersToEntry);
        });
    }
}  // namespace Horo::Editor::PrefabAssetMutation
