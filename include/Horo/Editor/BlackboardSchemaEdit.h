#pragma once

/** @file BlackboardSchemaEdit.h @brief Typed requests for editing a Blackboard schema document. */

#include "Horo/Editor/BlackboardSchemaSnapshot.h"

#include <cstddef>
#include <string>
#include <variant>

namespace Horo::Editor {
    /** @brief Adds a new never-issued stable key at a zero-based position in the typed table. */
    struct AddBlackboardKey final {
        BlackboardSchemaRow row;
        std::size_t index{};
    };

    /** @brief Edits authored display text without changing the runtime schema or stable key. */
    struct RenameBlackboardKey final {
        AI::BlackboardKeyId key;
        std::string displayName;
    };

    /** @brief Moves a row to its final zero-based position with the same stable identity. */
    struct MoveBlackboardKey final {
        AI::BlackboardKeyId key;
        std::size_t index{};
    };

    /** @brief Replaces the typed descriptor of a draft-only key. Durable keys require a reference-resolution transaction. */
    struct EditBlackboardKey final {
        AI::BlackboardKeyDescriptor descriptor;
    };

    /** @brief Removes a draft-only key. A registered durable key is fenced pending explicit reference resolution. */
    struct RemoveBlackboardKey final {
        AI::BlackboardKeyId key;
    };

    /** @brief Closed authoring command vocabulary; the editor never modifies a live Blackboard instance. */
    using BlackboardSchemaEdit =
        std::variant<AddBlackboardKey, RenameBlackboardKey, MoveBlackboardKey, EditBlackboardKey, RemoveBlackboardKey>;
}  // namespace Horo::Editor
