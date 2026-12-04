#pragma once

#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/Platform.h"
#include "PCGDocumentTestSupport.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>

namespace Horo::Editor::PCGDocumentTestSupport {
    const ErrorCodeDescriptor Injected{ErrorDomainId{"test.pcg.document"}, ErrorCode{"test.pcg.document.failure"}, ErrorSeverity::Error,
                                       "Injected failure.", "Retry the fixture."};

    class Files final : public DurableFileSystem {
    public:
        NativeDurableFileSystem native;
        std::function<void()> duringWrite;
        std::function<void()> duringRemove;
        std::function<void(const std::filesystem::path &)> afterWrite;
        bool failWrite{}, failReplace{}, failAfterCommit{};
        std::function<void()> afterReplacement;
        std::function<void(bool &)> afterCreation;
        std::function<void()> beforeReplacement;
        std::function<void()> beforeLock;
        bool untrackedSuccess{};
        std::size_t writes{}, replacements{};

        Horo::Result<bool> CreateDirectoryPath(const std::filesystem::path &path, Horo::DirectoryCreationMode mode) override {
            return native.CreateDirectoryPath(path, mode);
        }

        Result<ExclusiveFileLock> TryAcquireExclusive(const std::filesystem::path &path, std::string_view owner) override {
            if (beforeLock)
                beforeLock();
            return native.TryAcquireExclusive(path, owner);
        }

        Result<std::uint64_t> AvailableBytes(const std::filesystem::path &path) const override {
            return native.AvailableBytes(path);
        }

        Result<void> WriteDurable(const std::filesystem::path &path, std::span<const std::byte> bytes) override {
            return native.WriteDurable(path, bytes);
        }

        Result<void> WritePrivateDurable(const std::filesystem::path &path, std::span<const std::byte> bytes, bool &created,
                                         std::filesystem::perms permissions = std::filesystem::perms::unknown) override {
            ++writes;
            if (duringWrite) {
                auto callback = std::move(duringWrite);
                duringWrite = {};
                callback();
            }
            auto written =
                failWrite ? Result<void>::Failure(MakeError(Injected)) : native.WritePrivateDurable(path, bytes, created, permissions);
            if (afterCreation)
                afterCreation(created);
            if (written.HasValue() && afterWrite) {
                auto callback = std::move(afterWrite);
                afterWrite = {};
                callback(path);
            }
            return written;
        }

        Result<void> CopyDurable(const std::filesystem::path &from, const std::filesystem::path &to) override {
            return native.CopyDurable(from, to);
        }

        Result<void> AtomicReplace(const std::filesystem::path &from, const std::filesystem::path &to) override {
            return native.AtomicReplace(from, to);
        }

        Result<void> AtomicReplaceTracked(const std::filesystem::path &from, const std::filesystem::path &to,
                                          AtomicFileReplacementReceipt &receipt) override {
            ++replacements;
            if (beforeReplacement)
                beforeReplacement();
            if (untrackedSuccess)
                return Result<void>::Success();
            if (failReplace)
                return Result<void>::Failure(MakeError(Injected));
            auto result = native.AtomicReplaceTracked(from, to, receipt);
            if (result.HasValue() && afterReplacement)
                afterReplacement();
            if (result.HasValue() && failAfterCommit)
                return Result<void>::Failure(MakeError(Injected));
            return result;
        }

        Result<void> RemoveDurable(const std::filesystem::path &path) override {
            if (duringRemove) {
                auto callback = std::move(duringRemove);
                duringRemove = {};
                callback();
            }
            return native.RemoveDurable(path);
        }

        Result<void> SyncDirectory(const std::filesystem::path &path) override {
            return native.SyncDirectory(path);
        }
    };

    inline std::filesystem::path StagingPath(std::filesystem::path source) {
        source += ".source-publication.tmp";
        return source;
    }

    class Project final {
    public:
        Project() : mutations(files) {
            const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
            root = std::filesystem::temp_directory_path() / ("horo-pcg-document-" + std::to_string(tick));
            std::filesystem::create_directories(root / "assets/graphs");
            root = std::filesystem::canonical(root);
            const std::string source{Identity().key.source.Value()};
            path = root / std::filesystem::path{std::u8string{source.begin(), source.end()}};
            Write(Capture());
        }

        ~Project() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }

        void Write(const Assets::AssetSourceCapture &capture) {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char *>(capture.bytes.data()), static_cast<std::streamsize>(capture.bytes.size()));
        }

        PCGGraphDocument Open(SemanticHistoryLimits limits = {}) {
            auto document = PCGGraphDocument::Open(Asset(), Identity(), {Asset(9), 1}, Capture(), Catalog(), limits);
            REQUIRE(document.HasValue());
            return std::move(document).Value();
        }

        Files files;
        ProjectMutationCoordinator mutations;
        std::filesystem::path root, path;
    };
}  // namespace Horo::Editor::PCGDocumentTestSupport
