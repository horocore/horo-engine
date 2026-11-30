#pragma once

#include "Horo/Foundation/ErrorCode.h"

namespace Horo::Assets::AssetErrors {
    inline constexpr char DomainName[]{"horo.asset"};
    extern const ErrorCodeDescriptor IdentityInvalid;
    extern const ErrorCodeDescriptor TypeInvalid;
}  // namespace Horo::Assets::AssetErrors
