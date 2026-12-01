#include "PhysicsInspectorDraft.h"

#include <algorithm>
#include <charconv>

namespace Horo::Editor {
    /** @copydoc PhysicsInspectorText::Decimal */
    PhysicsInspectorText PhysicsInspectorText::Decimal(const std::uint64_t value) {
        PhysicsInspectorText text;
        const auto result = std::to_chars(text.bytes.data(), text.bytes.data() + text.bytes.size() - 1, value);
        text.valid = result.ec == std::errc{} && value != 0;
        return text;
    }

    /** @copydoc PhysicsInspectorText::Identity */
    PhysicsInspectorText PhysicsInspectorText::Identity(const std::string_view value) {
        PhysicsInspectorText text;
        text.valid = value.size() == 36;
        if (value.size() < text.bytes.size())
            std::ranges::copy(value, text.bytes.begin());
        return text;
    }
}  // namespace Horo::Editor
