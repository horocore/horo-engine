#pragma once

/** @file VfxAlphaSort.h @brief CPU ordering for a frozen translucent view using the scheduler's retained scratch. */
#include "Horo/Runtime/Render/VfxGraphWorkload.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::Render::Detail {
    /** @brief Least-significant words first, with scene identity common to the entire frame. */
    using SortKey = std::array<std::uint32_t, 7>;

    inline SortKey KeyWords(const VfxDrawReference &reference, const RenderWorldSnapshot &snapshot) noexcept {
        const auto &id = snapshot.Batches()[reference.batch].id;
        const auto particle = snapshot.Instances()[reference.instance].particle;
        return {static_cast<std::uint32_t>(particle),
                static_cast<std::uint32_t>(particle >> 32),
                id.emitterGeneration,
                id.emitterSlot,
                id.effectGeneration,
                id.effectSlot,
                reference.depthKey};
    }

    /** @brief Constant digits leave every stable pass unchanged. Skip their scans and scratch copies. */
    inline SortKey VaryingBits(const VfxDrawOrder &order, const RenderWorldSnapshot &snapshot) noexcept {
        const auto first = KeyWords(order.instances.front(), snapshot);
        SortKey varying{};
        for (const auto &reference : order.instances) {
            const auto key = KeyWords(reference, snapshot);
            for (std::size_t i = 0; i < key.size(); ++i)
                varying[i] |= key[i] ^ first[i];
        }
        return varying;
    }

    /** @brief Starts before view key generation. Untimed views never sample the clock. */
    class SortDeadline final {
    public:
        explicit SortDeadline(std::optional<std::uint64_t> budget) noexcept : budget_(budget) {
            if (budget_)
                start_ = Clock::now();
        }

        [[nodiscard]] bool Expired() noexcept {
            if (!budget_)
                return false;
            const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start_);
            elapsed_ = static_cast<std::uint64_t>(elapsed.count());
            return elapsed_ >= *budget_;
        }

        /** @brief Account for actual CPU work once, even if a later graph operation fails. */
        [[nodiscard]] std::optional<std::uint64_t> ChargeElapsed(std::optional<std::uint64_t> &remaining) const noexcept {
            if (!budget_)
                return std::nullopt;
            if (remaining)
                *remaining -= std::min(*remaining, elapsed_);
            return elapsed_;
        }

    private:
        using Clock = std::chrono::steady_clock;
        Clock::time_point start_{};
        std::optional<std::uint64_t> budget_;
        std::uint64_t elapsed_{};
    };

    /** @brief Stable sorting by depth alone preserves a single emitter's already canonical tie order.
     * Compacted particle buffers can break that order, so verify it on the frozen frame.
     */
    inline SortKey RequiredDigits(const VfxDrawOrder &order, const RenderWorldSnapshot &snapshot) noexcept {
        const auto &first = order.instances.front();
        if (first.batch != order.instances.back().batch)
            return VaryingBits(order, snapshot);
        const auto instances = snapshot.Instances();
        std::uint64_t previous{};
        SortKey varying{};
        for (const auto &ref : order.instances) {
            const auto particle = instances[ref.instance].particle;
            if (particle < previous)
                return VaryingBits(order, snapshot);
            previous = particle;
            varying.back() |= ref.depthKey ^ first.depthKey;
        }
        return varying;
    }

    /** @brief One stable counting pass into preallocated view storage. */
    inline void RadixPass(std::vector<VfxDrawReference> &instances, std::vector<VfxDrawReference> &scratch, const auto &digit) {
        std::array<std::size_t, 256> offsets{};
        for (const auto &reference : instances)
            ++offsets[digit(reference)];
        std::size_t next{};
        for (auto &offset : offsets) {
            const auto count = offset;
            offset = next;
            next += count;
        }
        for (const auto &reference : instances)
            scratch[offsets[digit(reference)]++] = reference;
        instances.swap(scratch);
    }

    /** @brief Stable LSD radix sort over depth, batch identity, and stable particle identity; never touches simulation. */
    inline bool SortAlpha(VfxDrawOrder &order, const RenderWorldSnapshot &snapshot, std::vector<VfxDrawReference> &scratch,
                          SortDeadline &deadline) {
        if (deadline.Expired())
            return false;
        if (order.instances.size() < 2)
            return true;
        const auto varying = RequiredDigits(order, snapshot);
        if (deadline.Expired())
            return false;
        scratch.resize(order.instances.size());
        for (unsigned byte = 0; byte < varying.size() * 4; ++byte) {
            const auto word = byte / 4;
            const auto shift = 8 * (byte % 4);
            if (((varying[word] >> shift) & 0xffU) == 0)
                continue;
            if (word == varying.size() - 1)
                RadixPass(order.instances, scratch, [shift](const VfxDrawReference &ref) {
                    return static_cast<std::uint8_t>(ref.depthKey >> shift);
                });
            else
                RadixPass(order.instances, scratch, [&](const VfxDrawReference &ref) {
                    return static_cast<std::uint8_t>(KeyWords(ref, snapshot)[word] >> shift);
                });
            if (deadline.Expired())
                return false;
        }
        return true;
    }

}  // namespace Horo::Render::Detail
