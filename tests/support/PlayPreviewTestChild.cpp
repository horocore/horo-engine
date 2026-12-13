/** @file PlayPreviewTestChild.cpp
 * @brief Native preview fixture. Publishes filesystem evidence, then waits for cancellation, orderly exit or abrupt termination.
 */
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <thread>

namespace {
    namespace fs = std::filesystem;
    using namespace std::chrono_literals;

    /** @brief Resolve one native environment value without losing Unicode workspace paths. */
    fs::path Destination(const fs::path &key) {
#ifdef _WIN32
        wchar_t *value{};
        std::size_t length{};
        if (_wdupenv_s(&value, &length, key.c_str()) != 0)
            return {};
        const std::unique_ptr<wchar_t, decltype(&std::free)> owned{value, &std::free};
        return owned ? fs::path{owned.get()} : fs::path{};
#else
        const auto *value = std::getenv(key.c_str());
        return value ? fs::path{value} : fs::path{};
#endif
    }

    /** @brief The last, relative marker confirms exact argv, cwd and all per-child writable destinations. */
    int Run(const fs::path &marker, const fs::path &diagnostics) {
        const auto cwd = fs::current_path();
        if (marker.has_parent_path() || marker.empty() || !fs::equivalent(cwd, Destination("HOME")))
            return 2;
        for (const auto &root :
             {Destination("XDG_CONFIG_HOME"), Destination("XDG_CACHE_HOME"), Destination("XDG_STATE_HOME"), diagnostics}) {
            if (!root.is_absolute() || !fs::equivalent(root.parent_path(), cwd.parent_path()) || !fs::create_directory(root / marker))
                return 3;
        }
        std::cout << "preview child output" << std::endl;
        std::cerr << "preview child diagnostic" << std::endl;
        if (!fs::create_directory(marker))
            return 4;

        const auto deadline = std::chrono::steady_clock::now() + 20s;
        while (std::chrono::steady_clock::now() < deadline) {
            if (fs::is_directory("exit-request"))
                return 0;
            if (fs::is_directory("crash-request")) {
                // Terminate only this fixture without unwinding, generating a core or showing a crash dialog.
#ifndef _WIN32
                std::raise(SIGKILL);
#endif
                std::_Exit(71);
            }
            std::this_thread::sleep_for(5ms);
        }
        return 5;
    }
}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    try {
        return argc == 3 ? Run(argv[1], argv[2]) : 1;
    } catch (const std::filesystem::filesystem_error &) {
        return 6;
    }
}
