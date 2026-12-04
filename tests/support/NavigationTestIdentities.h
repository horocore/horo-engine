#pragma once

#include "Horo/Assets/AssetId.h"

#include <array>
#include <cstdint>

namespace Horo::Tests::NavigationSettingsSupport {
    template <class T> T Id(std::uint64_t value) {
        return T::Create(value).Value();
    }

    inline Assets::AssetId Asset(std::uint8_t value) {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = value;
        return Assets::AssetId::FromBytes(bytes);
    }
}  // namespace Horo::Tests::NavigationSettingsSupport
