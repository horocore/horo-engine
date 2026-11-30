#pragma once

#include "Horo/Foundation/ErrorCode.h"

namespace Horo::Editor::ViewportSceneErrors {
    extern const ErrorCodeDescriptor HierarchyCycle;
    extern const ErrorCodeDescriptor InstanceIdentityMismatch;
    extern const ErrorCodeDescriptor InvalidCamera;
    extern const ErrorCodeDescriptor InvalidObjectId;
    extern const ErrorCodeDescriptor InvalidResult;
    extern const ErrorCodeDescriptor ObjectNotFound;
    extern const ErrorCodeDescriptor ParentNotFound;
}  // namespace Horo::Editor::ViewportSceneErrors
