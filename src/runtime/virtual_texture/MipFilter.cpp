#include "MipFilter.h"

#include <algorithm>
#include <array>

namespace Horo::VirtualTexture::Detail {
    namespace {
        // IEC 61966-2-1 inverse transfer sampled at n/255, rounded to the closest 16-bit linear value.
        // Fixed entries and integer interpolation keep cook output independent of host math libraries.
        constexpr std::array<std::uint16_t, 256> LinearValues{
            0,     20,    40,    60,    80,    99,    119,   139,   159,   179,   199,   219,   241,   264,   288,   313,   340,   367,
            396,   427,   458,   491,   526,   562,   599,   637,   677,   718,   761,   805,   851,   898,   947,   997,   1048,  1101,
            1156,  1212,  1270,  1330,  1391,  1453,  1517,  1583,  1651,  1720,  1790,  1863,  1937,  2013,  2090,  2170,  2250,  2333,
            2418,  2504,  2592,  2681,  2773,  2866,  2961,  3058,  3157,  3258,  3360,  3464,  3570,  3678,  3788,  3900,  4014,  4129,
            4247,  4366,  4488,  4611,  4736,  4864,  4993,  5124,  5257,  5392,  5530,  5669,  5810,  5953,  6099,  6246,  6395,  6547,
            6700,  6856,  7014,  7174,  7335,  7500,  7666,  7834,  8004,  8177,  8352,  8528,  8708,  8889,  9072,  9258,  9445,  9635,
            9828,  10022, 10219, 10417, 10619, 10822, 11028, 11235, 11446, 11658, 11873, 12090, 12309, 12530, 12754, 12980, 13209, 13440,
            13673, 13909, 14146, 14387, 14629, 14874, 15122, 15371, 15623, 15878, 16135, 16394, 16656, 16920, 17187, 17456, 17727, 18001,
            18277, 18556, 18837, 19121, 19407, 19696, 19987, 20281, 20577, 20876, 21177, 21481, 21787, 22096, 22407, 22721, 23038, 23357,
            23678, 24002, 24329, 24658, 24990, 25325, 25662, 26001, 26344, 26688, 27036, 27386, 27739, 28094, 28452, 28813, 29176, 29542,
            29911, 30282, 30656, 31033, 31412, 31794, 32179, 32567, 32957, 33350, 33745, 34143, 34544, 34948, 35355, 35764, 36176, 36591,
            37008, 37429, 37852, 38278, 38706, 39138, 39572, 40009, 40449, 40891, 41337, 41785, 42236, 42690, 43147, 43606, 44069, 44534,
            45002, 45473, 45947, 46423, 46903, 47385, 47871, 48359, 48850, 49344, 49841, 50341, 50844, 51349, 51858, 52369, 52884, 53401,
            53921, 54445, 54971, 55500, 56032, 56567, 57105, 57646, 58190, 58737, 59287, 59840, 60396, 60955, 61517, 62082, 62650, 63221,
            63795, 64372, 64952, 65535,
        };

        /** @brief Selects the nearest representable sRGB channel, rounding ties upward. */
        std::byte EncodeSrgb(const std::uint32_t sum, const std::uint32_t count) noexcept {
            // Compare against the exact mean. At most nine 16-bit samples contribute to a footprint.
            const auto scaled = [count](const std::uint16_t linear) {
                return linear * count;
            };
            const auto upper = std::ranges::lower_bound(LinearValues, sum, {}, scaled);
            auto index = static_cast<std::size_t>(upper - LinearValues.begin());
            if (index && sum - scaled(LinearValues[index - 1]) < scaled(LinearValues[index]) - sum)
                --index;
            return static_cast<std::byte>(index);
        }

        /** @brief Quantizes the normalized component without a floating-point square root. */
        std::byte EncodeNormal(const std::int64_t component, const std::int64_t lengthSquared) noexcept {
            // Round (1 + component / length) * 127.5 to nearest. Compare squared half-step thresholds.
            std::int64_t low = 0;
            std::int64_t high = 255;
            const auto square = component * component * 255 * 255;
            while (low < high) {
                const auto mid = (low + high) / 2;
                const auto threshold = 2 * mid - 254;
                const auto boundary = threshold * threshold * lengthSquared;
                const bool above = threshold < 0 ? (component >= 0 || square <= boundary) : (component >= 0 && square >= boundary);
                if (above)
                    low = mid + 1;
                else
                    high = mid;
            }
            return static_cast<std::byte>(low);
        }

        /** @brief Consumes at most a 3x3 footprint, retaining the odd trailing row and column. */
        struct Filter final {
            std::array<std::uint32_t, 4> sums{};
            std::uint32_t count{};

            void Add(const std::span<const std::byte> pixel, const Semantic semantic) noexcept {
                for (std::size_t i = 0; i < pixel.size(); ++i) {
                    const auto value = std::to_integer<std::uint8_t>(pixel[i]);
                    sums[i] += semantic == Semantic::SrgbColor && i < 3 ? LinearValues[value] : value;
                }
                ++count;
            }

            void Write(const std::span<std::byte> destination, const Semantic semantic) const noexcept {
                for (std::size_t i = 0; i < destination.size(); ++i) {
                    if (semantic == Semantic::SrgbColor && i < 3)
                        destination[i] = EncodeSrgb(sums[i], count);
                    else
                        destination[i] = static_cast<std::byte>((sums[i] + count / 2) / count);
                }
                if (semantic != Semantic::TangentNormal)
                    return;
                std::array<std::int64_t, 3> vector{};
                std::int64_t lengthSquared{};
                for (std::size_t i = 0; i < vector.size(); ++i) {
                    vector[i] = 2 * static_cast<std::int64_t>(sums[i]) - 255 * count;
                    lengthSquared += vector[i] * vector[i];
                }
                // Opposing normals cancel exactly. Use a neutral tangent-space normal.
                if (!lengthSquared) {
                    vector[2] = 1;
                    lengthSquared = 1;
                }
                for (std::size_t i = 0; i < vector.size(); ++i)
                    destination[i] = EncodeNormal(vector[i], lengthSquared);
            }
        };
    }  // namespace

    /** @copydoc Level::Next */
    Level Level::Next(const std::span<std::byte> scratch) const noexcept {
        const auto w = std::max(1U, width / 2);
        const auto h = std::max(1U, height / 2);
        return {scratch.first(channels * w * h), w, h, channels};
    }

    /** @copydoc Reduce */
    bool Reduce(const Level level, const Semantic semantic, const std::span<std::byte> scratch,
                const CancellationToken &cancellation) noexcept {
        const auto next = level.Next(scratch);
        std::size_t offset{};
        for (std::uint32_t y = 0; y < next.height; ++y) {
            const auto endY = y + 1 == next.height ? level.height : 2 * y + 2;
            for (std::uint32_t x = 0; x < next.width; ++x) {
                if (x % 256 == 0 && cancellation.IsCancellationRequested())
                    return false;
                const auto endX = x + 1 == next.width ? level.width : 2 * x + 2;
                Filter filter;
                for (auto sy = 2 * y; sy < endY; ++sy)
                    for (auto sx = 2 * x; sx < endX; ++sx)
                        filter.Add(level.bytes.subspan((static_cast<std::size_t>(sy) * level.width + sx) * level.channels, level.channels),
                                   semantic);
                // Each footprint is consumed in full before its output can overwrite the first sample.
                filter.Write(scratch.subspan(offset, level.channels), semantic);
                offset += level.channels;
            }
        }
        return true;
    }
}  // namespace Horo::VirtualTexture::Detail
