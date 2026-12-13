#include "Horo/Application/PlayPreviewWorkspace.h"

#include "Horo/Platform/NativePublicationFileSystem.h"

#include <algorithm>
#include <utility>

namespace Horo::Application {
    namespace {
        constexpr std::string_view PreviewNamespace = "horo-preview";

        /** @brief Never adopt an existing child destination, even an empty directory from a previous run. */
        bool CreateFresh(DurableFileSystem &files, const std::filesystem::path &path) {
            const auto created = files.CreateDirectoryPath(path, DirectoryCreationMode::Single);
            return created.HasValue() && created.Value();
        }

        /** @brief Only prune empty, known directories after writers stop. Unknown entries and redirects stay untouched. */
        void PruneEmpty(DurableFileSystem &files, const std::filesystem::path &path) {
            const auto entries = files.ListDirectory(path, 1);
            if (entries.HasValue() && entries.Value().empty())
                (void)files.RemoveDurable(path);
        }

        /** @brief Prepare a fresh run subtree, tracking only directories actually created during this attempt. */
        bool PrepareChildren(DurableFileSystem &files, const std::filesystem::path &directory, std::span<const PlayPreviewChild> children) {
            std::vector<const std::filesystem::path *> prepared;
            prepared.reserve(children.size() * 5);
            if (!CreateFresh(files, directory))
                return false;
            for (const auto &child : children) {
                for (const auto *path : {&child.working, &child.settings, &child.cache, &child.saves, &child.diagnostics}) {
                    if (!CreateFresh(files, *path)) {
                        for (const auto *created : prepared)
                            PruneEmpty(files, *created);
                        PruneEmpty(files, directory);
                        return false;
                    }
                    prepared.push_back(path);
                }
            }
            return true;
        }
    }  // namespace

    /** @copydoc PlayPreviewWorkspace::PlayPreviewWorkspace */
    PlayPreviewWorkspace::PlayPreviewWorkspace(const PlayTopologyPlan &plan, PlayPreviewRun run, std::shared_ptr<DurableFileSystem> files,
                                               const std::filesystem::path &root)
        : plan_(plan), run_(run), files_(std::move(files)),
          identity_("run-" + std::to_string(run.generation) + "-" + std::to_string(run.id)), directory_(root / identity_) {
        if (plan_.profile.port) {
            const auto port = "port-" + std::to_string(plan_.profile.port);
            lockPath_ = root / (port + ".lock");
            marker_ = root / (port + ".owner");
        }
        children_.reserve(plan_.participantCount);
        for (std::size_t i = 0; i < plan_.participantCount; ++i) {
            const auto prefix = "child-" + std::to_string(i) + "-";
            children_.push_back({directory_ / (prefix + "work"), directory_ / (prefix + "settings"), directory_ / (prefix + "cache"),
                                 directory_ / (prefix + "saves"), directory_ / (prefix + "diagnostics")});
        }
    }

    /** @copydoc PlayPreviewWorkspace::Acquire */
    Result<std::unique_ptr<PlayPreviewWorkspace>> PlayPreviewWorkspace::Acquire(
        const PlayTopologyPlan &plan, const PlayTopologyCatalog &catalog, const PlayTopologyUserSettings &user,
        const PlayTopologyCapabilities &capabilities, const std::filesystem::path &scratchRoot, PlayPreviewRun run) {
        using Lease = Result<std::unique_ptr<PlayPreviewWorkspace>>;
        if (auto validated = ValidatePlayTopologyPlan(plan, catalog, user, capabilities); validated.HasError())
            return Lease::Failure(validated.ErrorValue());
        if (!run.id || run.generation != plan.generation || scratchRoot == scratchRoot.root_path())
            return Lease::Failure(MakeError(PlayTopologyErrors::Invalid));
        auto files = Platform::CreateNativePublicationFileSystem(scratchRoot, PreviewNamespace);
        if (files.HasError())
            return Lease::Failure(MakeError(PlayTopologyErrors::Storage));
        auto workspace = std::unique_ptr<PlayPreviewWorkspace>(
            new PlayPreviewWorkspace(plan, run, std::move(files).Value(), scratchRoot / PreviewNamespace));
        if (!workspace->Prepare())
            return Lease::Failure(MakeError(PlayTopologyErrors::Storage));
        return Lease::Success(std::move(workspace));
    }

    /** @copydoc PlayPreviewWorkspace::Prepare */
    bool PlayPreviewWorkspace::Prepare() {
        if (files_->CreateDirectoryPath(directory_.parent_path(), DirectoryCreationMode::Single).HasError())
            return false;
        if (!plan_.profile.port)
            return PrepareChildren(*files_, directory_, children_);

        // A server owns the listener. All additional clients use this port only as their destination.
        auto lock = files_->TryAcquireExclusive(lockPath_, identity_);
        if (lock.HasError())
            return false;
        port_ = std::move(lock).Value();
        bool created = false;
        if (files_->WritePrivateDurable(marker_, std::as_bytes(std::span{identity_}), created).HasError()) {
            if (created)
                (void)files_->RemoveDurable(marker_);
            return false;
        }
        if (PrepareChildren(*files_, directory_, children_))
            return true;
        (void)files_->RemoveDurable(marker_);
        return false;
    }

    /** @copydoc PlayPreviewWorkspace::OwnsPort */
    bool PlayPreviewWorkspace::OwnsPort() const {
        if (!port_.ProtectsPath(lockPath_))
            return false;
        const auto marker = files_->ReadFileBounded(marker_, identity_.size());
        return marker.HasValue() && std::ranges::equal(marker.Value(), identity_);
    }

    /** @copydoc PlayPreviewWorkspace::Release */
    Result<void> PlayPreviewWorkspace::Release(PlayPreviewRun terminal) {
        if (children_.empty() || terminal != run_ || (plan_.profile.port && !OwnsPort()))
            return Result<void>::Failure(MakeError(PlayTopologyErrors::Stale));
        if (plan_.profile.port) {
            if (files_->RemoveDurable(marker_).HasError())
                return Result<void>::Failure(MakeError(PlayTopologyErrors::Storage));
            port_ = {};
        }
        // Keep the run directory as a tombstone so delayed completion cannot address a later launch.
        for (const auto &child : children_)
            for (const auto *path : {&child.working, &child.settings, &child.cache, &child.saves})
                PruneEmpty(*files_, *path);
        children_.clear();
        return Result<void>::Success();
    }
}  // namespace Horo::Application
