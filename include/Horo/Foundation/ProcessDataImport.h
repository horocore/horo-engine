#pragma once

/** @file ProcessDataImport.h
 * @brief Import annotation for shared process-owned descriptors used by live modules.
 */

#if defined(HORO_GUI_RUNTIME_COMPILATION) && defined(_MSC_VER)
#define HORO_ERROR_DESCRIPTOR_IMPORT __declspec(dllimport)
#else
#define HORO_ERROR_DESCRIPTOR_IMPORT
#endif
