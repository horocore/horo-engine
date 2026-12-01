#pragma once

/** @file SceneSourceFiles.h @brief Non-installed Scene source file bounds and persistence diagnostics. */

#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace Horo::SceneSource::Detail {
    /** @brief Maximum admitted project metadata payload in bytes. */
    inline constexpr std::uintmax_t kMaximumProjectMetadataBytes = 64U * 1024U;
    /** @brief Maximum admitted canonical Scene payload in bytes. */
    inline constexpr std::uintmax_t kMaximumSceneBytes = 16U * 1024U * 1024U;
    /** @brief Maximum admitted Scene recovery record in bytes. */
    inline constexpr std::uintmax_t kMaximumRecoveryBytes = 20U * 1024U * 1024U;

    extern const ErrorDomainId ScenePersistenceDomain;
    extern const ErrorCodeDescriptor ScenePathInvalid;
    extern const ErrorCodeDescriptor SceneReadFailed;
    extern const ErrorCodeDescriptor SceneInvalid;
    extern const ErrorCodeDescriptor SceneChildReferencesUnsupported;

    /** @brief Creates a persistence-domain error with operation context.
     * @param descriptor Static descriptor of the persistence failure.
     * @param message Context from the operation that failed.
     * @return Owned error retaining the descriptor's domain, code and severity.
     */
    [[nodiscard]] Error PersistenceError(const ErrorCodeDescriptor &descriptor, std::string message);

    /** @brief Reads a measured nonempty file within the caller's byte limit.
     * @param absolutePath File selected by the caller.
     * @param maximumBytes Upper bound on measured bytes before allocation.
     * @return Owned bytes or the typed Scene read error for an invalid size or failed read.
     */
    [[nodiscard]] Result<std::string> ReadBoundedFile(const std::filesystem::path &absolutePath, std::uintmax_t maximumBytes);

    /** @brief Reports whether a path is safe for project-relative scene metadata.
     * @param path Proposed project-relative path.
     * @return True when the path has a filename, no root and no parent traversal.
     */
    [[nodiscard]] bool IsSafeProjectRelativePath(const std::filesystem::path &path);

    /** @brief Reports lexical containment of one path beneath another without resolving filesystem links.
     * @param absoluteRoot Project root.
     * @param absoluteCandidate Candidate path.
     * @return True when the candidate is the root or a descendant in lexical path order.
     */
    [[nodiscard]] bool IsContainedBy(const std::filesystem::path &absoluteRoot, const std::filesystem::path &absoluteCandidate);

    /** @brief Checks project containment after weakly canonicalizing both paths.
     * @param absoluteRoot Project root.
     * @param absoluteCandidate Candidate path.
     * @return True when both paths resolve and the resolved candidate is contained by the resolved root.
     */
    [[nodiscard]] bool IsResolvedContainedBy(const std::filesystem::path &absoluteRoot, const std::filesystem::path &absoluteCandidate);
}  // namespace Horo::SceneSource::Detail
