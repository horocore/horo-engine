#pragma once
/** @file DecisionCookErrors.h
 * @brief Shared descriptors for Decision cook admission and authored graph data.
 */
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/ProcessDataImport.h"

namespace Horo::Application {
    namespace DecisionCookErrors {
        /** @brief The input or publication authority failed admission. */
        extern const ErrorCodeDescriptor Invalid;
        /** @brief The captured source or provider generation changed. */
        extern HORO_ERROR_DESCRIPTOR_IMPORT const ErrorCodeDescriptor Stale;
        /** @brief The operation was cancelled before publication. */
        extern const ErrorCodeDescriptor Cancelled;
    }  // namespace DecisionCookErrors
}  // namespace Horo::Application
