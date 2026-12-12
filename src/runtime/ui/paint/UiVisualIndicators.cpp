#include "Horo/Runtime/Ui/UiVisualIndicators.h"

#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiPaintSnapshot.h"

#include <algorithm>
#include <array>
#include <limits>

namespace Horo::Runtime::Ui {
    namespace {
        /** @brief Integer cell bounds relative to the interior of a five-cell status badge. */
        struct IndicatorStroke final {
            std::int32_t x{};
            std::int32_t y{};
            std::int32_t width{};
            std::int32_t height{};
        };

        /** @brief Distinct silhouettes in stable order so simultaneous states retain independent meaning. */
        struct IndicatorShape final {
            UiVisualState state;
            std::array<IndicatorStroke, 3> strokes;
        };

        constexpr std::array IndicatorShapes{
            IndicatorShape{UiVisualState::Checked, {{{0, 1, 1, 1}, {1, 2, 1, 1}, {2, 0, 1, 2}}}},
            IndicatorShape{UiVisualState::Selected, {{{1, 1, 1, 1}}}},
            IndicatorShape{UiVisualState::Pressed, {{{0, 0, 3, 1}, {1, 1, 1, 2}}}},
            IndicatorShape{UiVisualState::Disabled, {{{0, 1, 3, 1}}}},
            IndicatorShape{UiVisualState::Invalid, {{{1, 0, 1, 1}, {1, 2, 1, 1}}}},
            IndicatorShape{UiVisualState::Busy, {{{0, 0, 1, 1}, {1, 1, 1, 1}, {2, 2, 1, 1}}}},
        };

        constexpr auto IndicatorStateMask = [] {
            UiVisualStateMask state{UiVisualState::Focused};
            for (const auto &shape : IndicatorShapes)
                state = state | shape.state;
            return state;
        }();

        constexpr auto IndicatorCommandCount = [] {
            unsigned count = UiVisualIndicatorLimits::FocusCommands;
            for (const auto &shape : IndicatorShapes) {
                ++count;
                for (const auto &stroke : shape.strokes)
                    count += stroke.width != 0;
            }
            return count;
        }();
        static_assert(IndicatorCommandCount == UiVisualIndicatorLimits::Commands);

        constexpr UiLinearColor IndicatorBackground{0, 0, 0, 1};
        constexpr UiLinearColor IndicatorForeground{1, 1, 1, 1};
        constexpr std::int32_t IndicatorCellMaximum = 2 * UiScalarUnitsPerDip;
        constexpr std::int32_t BadgeCells = 5;
        constexpr std::int32_t BadgeStride = BadgeCells + 1;

        /** @brief Counts occupied cells including the single gap between adjacent badges. */
        constexpr std::int32_t BadgeSpan(const std::int32_t count) noexcept {
            return count > 0 ? count * BadgeStride - 1 : 0;
        }

        struct BadgeGrid final {
            std::int32_t columns;
            std::int32_t rows;
            std::int32_t cell;
        };

        /** @brief Preserves the preferred row unless a compact target needs wrapping to keep strokes after edge snapping. */
        BadgeGrid FitBadges(const UiLogicalExtent extent, const std::int32_t inset, const std::int32_t badges) noexcept {
            const auto width = extent.width - 2 * inset;
            const auto height = extent.height - 2 * inset;
            const auto row = BadgeSpan(badges);
            const auto preferred = std::min({IndicatorCellMaximum, extent.width / (row + 2), extent.height / 10, width / row,
                                             height / BadgeCells});
            // A stroke exactly one DIP wide can still collapse when both edges round to the same even pixel.
            constexpr auto minimum = UiScalarUnitsPerDip + 1;
            if (preferred < minimum) {
                const auto columns = std::min(badges, (width / minimum + 1) / BadgeStride);
                if (columns > 0) {
                    const auto rows = (badges + columns - 1) / columns;
                    if (BadgeSpan(rows) * minimum <= height)
                        return {columns, rows, minimum};
                }
            }
            return {badges, 1, preferred};
        }

        /** @brief Internal writer preserving the surface's inherited presentation scopes on every emitted draw. */
        struct IndicatorWriter final {
            const UiDrawCommand &surface;
            std::span<UiDrawCommand> output;
            std::size_t count{};

            void Add(UiLogicalRect rect, UiDrawPayload paint) noexcept {
                auto draw = surface;
                draw.rect = rect;
                draw.opacity = 1.0F;
                draw.payload = paint;
                output[count++] = draw;
            }

            /** @brief Returns the inset occupied by both borders, reserving room for a minimum badge row when present. */
            [[nodiscard]] std::int32_t DrawFocus(const std::int32_t rowCells) noexcept {
                auto [origin, extent] = surface.rect;
                auto width = std::min({IndicatorCellMaximum / 2, extent.width / 4, extent.height / 4});
                if (rowCells > 0 && extent.width >= rowCells + 4 && extent.height >= BadgeCells + 4)
                    width = std::min({width, (extent.width - rowCells) / 4, (extent.height - BadgeCells) / 4});
                if (width <= 0)
                    return 0;
                Add(surface.rect, UiBorderDraw{IndicatorBackground, width});
                origin.x += width;
                origin.y += width;
                extent.width -= 2 * width;
                extent.height -= 2 * width;
                Add({origin, extent}, UiBorderDraw{IndicatorForeground, width});
                return 2 * width;
            }

            void DrawBadge(const IndicatorShape &shape, const UiLogicalPoint origin, const std::int32_t cell) noexcept {
                Add({origin, {BadgeCells * cell, BadgeCells * cell}}, UiSolidDraw{IndicatorBackground});
                for (const auto &stroke : shape.strokes) {
                    if (stroke.width == 0)
                        break;
                    const UiLogicalPoint point{origin.x + (stroke.x + 1) * cell, origin.y + (stroke.y + 1) * cell};
                    Add({point, {stroke.width * cell, stroke.height * cell}}, UiSolidDraw{IndicatorForeground});
                }
            }
        };
    }  // namespace

    /** @copydoc HasUiVisualIndicators */
    bool HasUiVisualIndicators(const UiVisualStateMask state) noexcept {
        return (state.bits & IndicatorStateMask.bits) != 0;
    }

    /** @copydoc ProjectUiVisualIndicators */
    Result<std::size_t> ProjectUiVisualIndicators(const UiVisualStateMask state, const UiDrawCommand &surface,
                                                  const std::span<UiDrawCommand> output) {
        if (!HasUiVisualIndicators(state) || surface.opacity == 0 || surface.rect.extent.width == 0 || surface.rect.extent.height == 0)
            return Result<std::size_t>::Success(0);
        const bool focused = state.Contains(UiVisualStateMask{UiVisualState::Focused});
        const auto badges = static_cast<std::int32_t>(std::ranges::count_if(IndicatorShapes, [state](const auto &shape) {
            return state.Contains(UiVisualStateMask{shape.state});
        }));
        const auto [origin, extent] = surface.rect;
        const auto right = static_cast<std::int64_t>(origin.x) + extent.width;
        const auto bottom = static_cast<std::int64_t>(origin.y) + extent.height;
        if (!surface.rect.IsValid() || right > std::numeric_limits<std::int32_t>::max() ||
            bottom > std::numeric_limits<std::int32_t>::max())
            return Result<std::size_t>::Failure(MakeError(UiErrors::HandleMalformed));
        if (output.size() < UiVisualIndicatorLimits::Commands)
            return Result<std::size_t>::Failure(MakeError(UiErrors::CapacityExceeded));
        IndicatorWriter writer{surface, output};
        const auto rowCells = BadgeSpan(badges);
        const auto inset = focused ? writer.DrawFocus(rowCells) : 0;
        if (badges == 0)
            return Result<std::size_t>::Success(writer.count);
        const auto [columns, rows, cell] = FitBadges(extent, inset, badges);
        if (cell == 0)
            return Result<std::size_t>::Success(writer.count);
        const auto width = BadgeSpan(columns) * cell;
        const auto rightMargin = std::clamp(2 * cell, inset, extent.width - inset - width);
        const auto topMargin = std::clamp(3 * cell, inset, extent.height - inset - BadgeSpan(rows) * cell);
        const auto left = static_cast<std::int32_t>(right) - rightMargin - width;
        std::int32_t index = 0;
        for (const auto &shape : IndicatorShapes) {
            if (state.Contains(UiVisualStateMask{shape.state})) {
                const UiLogicalPoint position{left + (index % columns) * BadgeStride * cell,
                                              origin.y + topMargin + (index / columns) * BadgeStride * cell};
                writer.DrawBadge(shape, position, cell);
                ++index;
            }
        }
        return Result<std::size_t>::Success(writer.count);
    }
}  // namespace Horo::Runtime::Ui
