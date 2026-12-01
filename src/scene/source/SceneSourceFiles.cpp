#include "SceneSourceFiles.h"

#include <fstream>
#include <system_error>
#include <utility>

namespace Horo::SceneSource::Detail {
    const ErrorDomainId ScenePersistenceDomain{"horo.editor.scene_persistence"};
    const ErrorCodeDescriptor ScenePathInvalid{
        .domain = ScenePersistenceDomain,
        .code = ErrorCode{"scene_persistence.path_invalid"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "The project default scene path is invalid.",
        .remediationHint = "Use a project-relative defaultScene path without parent traversal.",
        .retryable = false,
        .userActionable = true,
    };
    const ErrorCodeDescriptor SceneReadFailed{
        .domain = ScenePersistenceDomain,
        .code = ErrorCode{"scene_persistence.read_failed"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "The scene document could not be read.",
        .remediationHint = "Check that the scene is readable and within the supported size limit.",
        .retryable = true,
        .userActionable = true,
    };
    const ErrorCodeDescriptor SceneInvalid{
        .domain = ScenePersistenceDomain,
        .code = ErrorCode{"scene_persistence.invalid"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "The scene document is invalid.",
        .remediationHint = "Repair the scene JSON or restore a valid recovery copy.",
        .retryable = false,
        .userActionable = true,
    };

    const ErrorCodeDescriptor SceneChildReferencesUnsupported{
        .domain = ScenePersistenceDomain,
        .code = ErrorCode{"scene_persistence.child_references_unsupported"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "This Scene source consumer cannot admit the declared child composition.",
        .remediationHint = "Use a child-aware Scene projection with the declared composition mode.",
        .retryable = false,
        .userActionable = true,
    };

    /** @copydoc PersistenceError */
    Error PersistenceError(const ErrorCodeDescriptor &descriptor, std::string message) {
        return MakeError(descriptor, std::move(message));
    }

    /** @copydoc ReadBoundedFile */
    Result<std::string> ReadBoundedFile(const std::filesystem::path &absolutePath, const std::uintmax_t maximumBytes) {
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(absolutePath, error);
        if (error || size == 0 || size > maximumBytes) {
            return Result<std::string>::Failure(
                PersistenceError(SceneReadFailed, "Unable to read bounded file '" + absolutePath.string() + "'."));
        }

        std::ifstream input(absolutePath, std::ios::binary);
        if (!input.is_open()) {
            return Result<std::string>::Failure(PersistenceError(SceneReadFailed, "Unable to open '" + absolutePath.string() + "'."));
        }
        std::string contents(size, '\0');
        input.read(contents.data(), static_cast<std::streamsize>(contents.size()));
        if (input.bad() || input.gcount() != static_cast<std::streamsize>(contents.size())) {
            return Result<std::string>::Failure(
                PersistenceError(SceneReadFailed, "Unable to read all bytes from '" + absolutePath.string() + "'."));
        }
        return Result<std::string>::Success(std::move(contents));
    }

    /** @copydoc IsSafeProjectRelativePath */
    bool IsSafeProjectRelativePath(const std::filesystem::path &path) {
        if (path.empty() || path.is_absolute() || path.has_root_path()) {
            return false;
        }
        for (const std::filesystem::path &component : path) {
            if (component == "..") {
                return false;
            }
        }
        return !path.filename().empty();
    }

    /** @copydoc IsContainedBy */
    bool IsContainedBy(const std::filesystem::path &absoluteRoot, const std::filesystem::path &absoluteCandidate) {
        const std::filesystem::path relative = absoluteCandidate.lexically_relative(absoluteRoot);
        return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
    }

    /** @copydoc IsResolvedContainedBy */
    bool IsResolvedContainedBy(const std::filesystem::path &absoluteRoot, const std::filesystem::path &absoluteCandidate) {
        std::error_code error;
        const std::filesystem::path resolvedRoot = std::filesystem::weakly_canonical(absoluteRoot, error);
        if (error) {
            return false;
        }
        const std::filesystem::path resolvedCandidate = std::filesystem::weakly_canonical(absoluteCandidate, error);
        return !error && IsContainedBy(resolvedRoot, resolvedCandidate);
    }
}  // namespace Horo::SceneSource::Detail
