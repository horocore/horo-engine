#pragma once

/** @file FiniteDecimal.h @brief Strict, locale-independent decimal input for configuration and command arguments. */

#include <charconv>
#include <cmath>
#include <concepts>
#include <optional>
#include <string_view>

#if defined(__APPLE__)
#include <locale>
#include <new>
#include <sstream>
#include <string>
#endif

namespace Horo {
    /** @brief Reads one complete finite decimal, with optional exponent and no whitespace or leading plus. */
    template <std::floating_point Number> [[nodiscard]] std::optional<Number> ParseFiniteDecimal(std::string_view text) noexcept {
        if (text.empty() || text.front() == '+')
            return std::nullopt;
        Number value{};
#if defined(__APPLE__)
        // Floating-point from_chars requires macOS 26. Keep the same grammar on earlier deployment targets.
        // libc++ streams also accept hexadecimal floats, unlike decimal from_chars.
        if (text.find_first_not_of("0123456789.+-eE") != std::string_view::npos)
            return std::nullopt;
        try {
            std::istringstream input{std::string{text}};
            input.imbue(std::locale::classic());
            if (!(input >> std::noskipws >> value) || !input.eof())
                return std::nullopt;
            // Some stream implementations silently round underflow to zero.
            if (value == 0 && text.substr(0, text.find_first_of("eE")).find_first_of("123456789") != std::string_view::npos)
                return std::nullopt;
        } catch (const std::bad_alloc &) {
            return std::nullopt;
        }
#else
        const auto *end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end)
            return std::nullopt;
#endif
        if (!std::isfinite(value))
            return std::nullopt;
        return value;
    }
}  // namespace Horo
