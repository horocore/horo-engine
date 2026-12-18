#include "SceneSourceInternal.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace Horo::SceneSource::Detail {
    namespace {
        using Delta = Prefab::PrefabHierarchyDelta;
        using Changes = std::vector<Delta>;
        constexpr auto MaximumChanges = 2 * Prefab::PrefabHardLimits::SourceObjectCount;

        bool ValidId(const Json &row, const char *key) {
            return row.contains(key) && row[key].is_number_unsigned() &&
                   row[key].get<std::uint64_t>() <= std::numeric_limits<std::uint32_t>::max();
        }

        bool ValidEdge(const Delta &delta) {
            if (delta.child.IsRoot() || delta.action.valueless_by_exception())
                return false;
            if (const auto *add = std::get_if<Prefab::AddPrefabChild>(&delta.action))
                return add->parent != delta.child && add->name.size() <= Prefab::PrefabHardLimits::ObjectNameBytes &&
                       add->transform.TryToMatrix().HasValue();
            if (const auto *move = std::get_if<Prefab::MovePrefabChild>(&delta.action))
                return move->parent != delta.child && move->expectedParent != delta.child;
            return std::get<Prefab::RemovePrefabChild>(delta.action).expectedParent != delta.child;
        }

        bool ReadAction(const Json &row, Delta &delta) {
            if (row["action"] == "add") {
                if (row.size() != 6 || !ValidId(row, "parent") || !row.contains("name") || !row["name"].is_string() ||
                    !row.contains("transform") || row["transform"].size() != 3)
                    return false;
                const auto &name = row["name"].get_ref<const std::string &>();
                const auto transform = ParseTransform(row["transform"]);
                if (name.size() > Prefab::PrefabHardLimits::ObjectNameBytes || transform.HasError())
                    return false;
                delta.action = Prefab::AddPrefabChild{{row["parent"].get<std::uint32_t>()}, name, transform.Value()};
                return true;
            }
            if (!ValidId(row, "expectedParent"))
                return false;
            const Prefab::LocalObjectId expected{row["expectedParent"].get<std::uint32_t>()};
            if (row["action"] == "remove" && row.size() == 4)
                delta.action = Prefab::RemovePrefabChild{expected};
            else if (row["action"] == "move" && row.size() == 5 && ValidId(row, "parent"))
                delta.action = Prefab::MovePrefabChild{expected, {row["parent"].get<std::uint32_t>()}};
            else
                return false;
            return true;
        }

        WireJson WriteAction(const Delta &delta) {
            WireJson row{{"child", delta.child.value}, {"order", delta.orderKey}};
            if (const auto *add = std::get_if<Prefab::AddPrefabChild>(&delta.action)) {
                row["action"] = "add";
                row["parent"] = add->parent.value;
                row["name"] = add->name;
                row["transform"] = TransformJson(add->transform);
            } else if (const auto *move = std::get_if<Prefab::MovePrefabChild>(&delta.action)) {
                row["action"] = "move";
                row["expectedParent"] = move->expectedParent.value;
                row["parent"] = move->parent.value;
            } else {
                row["action"] = "remove";
                row["expectedParent"] = std::get<Prefab::RemovePrefabChild>(delta.action).expectedParent.value;
            }
            return row;
        }
    }  // namespace

    WireJson HierarchyJson(const Changes &edits) {
        if (edits.empty() || edits.size() > MaximumChanges || !std::ranges::all_of(edits, ValidEdge))
            throw std::invalid_argument("Invalid scene prefab hierarchy edits.");
        std::vector<const Delta *> ordered;
        ordered.reserve(edits.size());
        for (const auto &edit : edits)
            ordered.push_back(&edit);
        std::ranges::sort(ordered, {}, &Delta::child);
        auto output = WireJson::array();
        Prefab::LocalObjectId previous{};
        for (const auto *edit : ordered) {
            if (edit->child == previous)
                throw std::invalid_argument("Duplicate scene prefab child edit.");
            output.push_back(WriteAction(*edit));
            previous = edit->child;
        }
        return output;
    }

    Result<Changes> ParseHierarchy(const Json &input) {
        if (!input.is_array() || input.empty() || input.size() > MaximumChanges)
            return Result<Changes>::Failure(PersistenceError(SceneInvalid, "Prefab hierarchy requires a bounded nonempty edit list."));
        Changes edits;
        edits.reserve(input.size());
        for (const auto &row : input) {
            if (!row.is_object() || !ValidId(row, "child") || !row.contains("order") || !row["order"].is_number_unsigned() ||
                !row.contains("action"))
                return Result<Changes>::Failure(PersistenceError(SceneInvalid, "Invalid prefab hierarchy target or order key."));
            Delta edit{{row["child"].get<std::uint32_t>()}, row["order"].get<std::uint64_t>(), {}};
            if (!ReadAction(row, edit) || !ValidEdge(edit))
                return Result<Changes>::Failure(PersistenceError(SceneInvalid, "Invalid prefab child edit."));
            edits.push_back(std::move(edit));
        }
        std::ranges::sort(edits, {}, &Delta::child);
        if (std::ranges::adjacent_find(edits, {}, &Delta::child) != edits.end())
            return Result<Changes>::Failure(PersistenceError(SceneInvalid, "Duplicate prefab child edit."));
        return Result<Changes>::Success(std::move(edits));
    }
}  // namespace Horo::SceneSource::Detail
