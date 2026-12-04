#include "editor/core/document/SceneFileInspection.h"

#include "Horo/Foundation/Sha256.h"
#include "SceneSourceFiles.h"

#include <span>
#include <system_error>

namespace Horo::Editor {
    /** @copydoc FingerprintSceneBytes */
    SceneFileFingerprint FingerprintSceneBytes(const std::string_view bytes) {
        const auto data = std::as_bytes(std::span{bytes.data(), bytes.size()});
        return {
            .exists = true,
            .byteSize = bytes.size(),
            .checksum = FormatSha256(ComputeSha256(data)),
        };
    }

    /** @copydoc InspectProjectSceneFingerprint */
    Result<SceneFileFingerprint> InspectProjectSceneFingerprint(const std::filesystem::path &absoluteProjectRoot,
                                                                const std::filesystem::path &absoluteScenePath) {
        using SceneSource::Detail::IsResolvedContainedBy;
        using SceneSource::Detail::kMaximumSceneBytes;
        using SceneSource::Detail::PersistenceError;
        using SceneSource::Detail::ReadBoundedFile;
        using SceneSource::Detail::ScenePathInvalid;
        using SceneSource::Detail::SceneReadFailed;

        if (!absoluteProjectRoot.is_absolute() || !absoluteScenePath.is_absolute() ||
            !IsResolvedContainedBy(absoluteProjectRoot, absoluteScenePath)) {
            return Result<SceneFileFingerprint>::Failure(
                PersistenceError(ScenePathInvalid, "Scene fingerprint inspection requires an absolute project-contained path."));
        }

        if (std::error_code error; !std::filesystem::exists(absoluteScenePath, error)) {
            if (error) {
                return Result<SceneFileFingerprint>::Failure(
                    PersistenceError(SceneReadFailed, "Unable to inspect '" + absoluteScenePath.string() + "'."));
            }
            return Result<SceneFileFingerprint>::Success(SceneFileFingerprint{});
        }
        auto bytes = ReadBoundedFile(absoluteScenePath, kMaximumSceneBytes);
        if (bytes.HasError()) {
            return Result<SceneFileFingerprint>::Failure(bytes.ErrorValue());
        }
        return Result<SceneFileFingerprint>::Success(FingerprintSceneBytes(bytes.Value()));
    }
}  // namespace Horo::Editor
