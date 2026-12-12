#pragma once

/** @file SaveTemporaryDirectory.h
 * @brief Isolated, process-local scratch directory for save tests. */

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>

namespace Horo::Runtime::SaveFilesystemTest {
    class TemporaryDirectory final {
    public:
        TemporaryDirectory() {
            static std::atomic_uint64_t next{0};
            const auto base = std::filesystem::temp_directory_path();
            const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
            for (std::uint64_t attempt = 0; attempt < 256; ++attempt) {
                path_ = base / ("hsr-" + std::to_string(nonce) + "-" + std::to_string(next.fetch_add(1)));
                std::error_code error;
                if (std::filesystem::create_directory(path_, error))
                    return;
            }
            FAIL("Could not create a unique save-root test directory");
        }

        ~TemporaryDirectory() {
            std::error_code ignored;
            auto cleanup = path_;
#if defined(_WIN32)
            // Retire the complete private fixture even when typed namespace/slot names exceed classic Win32 path limits.
            auto native = cleanup.native();
            if (!native.starts_with(L"\\\\?\\")) {
                native = native.starts_with(L"\\\\") ? std::wstring{L"\\\\?\\UNC\\"} + native.substr(2) : std::wstring{L"\\\\?\\"} + native;
                cleanup = std::filesystem::path{native};
            }
#endif
            std::filesystem::permissions(cleanup, std::filesystem::perms::owner_all, std::filesystem::perm_options::add, ignored);
            std::filesystem::remove_all(cleanup, ignored);
        }

        [[nodiscard]] const std::filesystem::path &Path() const noexcept {
            return path_;
        }

    private:
        std::filesystem::path path_;
    };
}  // namespace Horo::Runtime::SaveFilesystemTest
