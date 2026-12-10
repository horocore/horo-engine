#pragma once

/** @file BlackboardScalarInput.h @brief Converts bounded editor text to typed numeric Blackboard defaults. */

#include "Horo/AI/BlackboardSchema.h"
#include "editor/ui/EditorNumberParsing.h"

#include <array>
#include <format>
#include <string>
#include <string_view>

namespace Horo::Editor {
    namespace BlackboardInputDetail {
        /** @brief Validates a complete locale-independent number without reducing precision. */
        template <class Scalar> [[nodiscard]] std::optional<AI::BlackboardScalarValue> Read(std::string_view text) {
            Scalar value{};
            if (!ParseEditorNumber(text, value))
                return std::nullopt;
            return AI::BlackboardScalarValue{value};
        }
    }  // namespace BlackboardInputDetail

    /** @brief Parses the complete text as the exact selected numeric type, or returns no candidate. */
    [[nodiscard]] inline std::optional<AI::BlackboardScalarValue> ReadBlackboardNumericDefault(AI::BlackboardValueKind kind,
                                                                                               std::string_view text) {
        using enum AI::BlackboardValueKind;
        if (kind == SignedInteger)
            return BlackboardInputDetail::Read<std::int64_t>(text);
        if (kind == Scalar)
            return BlackboardInputDetail::Read<double>(text);
        return std::nullopt;
    }

    /** @brief Presents an exact round-trippable primitive numeric default or empty text when unavailable. */
    [[nodiscard]] inline std::string BlackboardNumericDefaultText(const AI::BlackboardScalarValue &value) {
        if (const auto *integer = std::get_if<std::int64_t>(&value))
            return std::format("{}", *integer);
        if (const auto *number = std::get_if<double>(&value))
            return std::format("{}", *number);
        return {};
    }

    /** @brief Presents exact numeric text from an admitted scalar default, when one exists. */
    [[nodiscard]] inline std::string BlackboardNumericDefaultText(const std::optional<AI::BlackboardValue> &value) {
        const auto *scalar = value ? std::get_if<AI::BlackboardScalarValue>(&*value) : nullptr;
        return scalar ? BlackboardNumericDefaultText(*scalar) : std::string{};
    }

    /** @brief Parses three complete signed millimeter fields without converting through floating point. */
    [[nodiscard]] inline std::optional<Math::WorldCoordinate64> ReadBlackboardCoordinateDefault(const std::array<std::string, 3> &text) {
        std::array<std::int64_t, 3> axes{};
        for (std::size_t index = 0; index < axes.size(); ++index)
            if (!ParseEditorNumber(text[index], axes[index]))
                return std::nullopt;
        return Math::WorldCoordinate64::FromMillimeters(axes[0], axes[1], axes[2]);
    }

    /** @brief Reads the scalar coordinate from the admitted descriptor's default, if present. */
    [[nodiscard]] inline const Math::WorldCoordinate64 *BlackboardDefaultCoordinate(const std::optional<AI::BlackboardValue> &value) {
        const auto *scalar = value ? std::get_if<AI::BlackboardScalarValue>(&*value) : nullptr;
        return scalar ? std::get_if<Math::WorldCoordinate64>(scalar) : nullptr;
    }

    /** @brief Rehydrates the three text fields from the exact selected default. */
    [[nodiscard]] inline std::array<std::string, 3> BlackboardCoordinateDefaultText(const Math::WorldCoordinate64 *coordinate) {
        if (coordinate) {
            const auto axes = coordinate->Millimeters();
            return {std::to_string(axes[0]), std::to_string(axes[1]), std::to_string(axes[2])};
        }
        return {};
    }

    /** @brief Rehydrates the three text fields from an admitted coordinate default. */
    [[nodiscard]] inline std::array<std::string, 3> BlackboardCoordinateDefaultText(const std::optional<AI::BlackboardValue> &value) {
        return BlackboardCoordinateDefaultText(BlackboardDefaultCoordinate(value));
    }
}  // namespace Horo::Editor
