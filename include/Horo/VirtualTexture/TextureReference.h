#pragma once

/**
 * @file TextureReference.h
 * @brief Durable, backend-independent virtual texture references for authored asset fields.
 */

#include "Horo/VirtualTexture/SourceImport.h"

#include <array>

namespace Horo::VirtualTexture {
    /** @brief Host-admitted feature tier. Atlas and Sparse require independent qualification. */
    enum class TextureTier : std::uint8_t {
        Unavailable = 0,
        Atlas = 1,
        Sparse = 2
    };

    /** @brief A required logical slot. The owning material chooses any separate fallback variant. */
    struct TextureReference final {
        Assets::AssetId asset;
        Semantic semantic{};
        AddressMode address{};
        MipPolicy mips{};
        TextureTier required{};
        bool operator==(const TextureReference &) const = default;
    };

    /** @brief VTR1 header, persistent asset UUID, semantic, addressing, mip policy and exact required tier. */
    using SerializedTextureReference = std::array<std::uint8_t, 24>;

    /**
     * @brief Encodes one durable reference without consulting the current project or runtime.
     * @param reference Authored asset and sampling intent.
     * @return Canonical V1 field or a typed rejection of an invalid identity or setting.
     */
    [[nodiscard]] Result<SerializedTextureReference> SerializeTextureReference(const TextureReference &reference);

    /**
     * @brief Decodes exactly one field, rejecting unknown versions and trailing data.
     * @param bytes Bounded field from the owning document.
     * @return Owned authored value. Resolve against the selected project before use.
     */
    [[nodiscard]] Result<TextureReference> DeserializeTextureReference(std::span<const std::uint8_t> bytes);

    /**
     * @brief Checks an authored slot against the current source, profile and explicitly admitted tier.
     * @param reference Persistent slot selected by the document.
     * @param source Borrowed source resolved by the Assets owner, or null when absent.
     * @param currentSourceRevision Current tracked revision, independent of the captured source.
     * @param profile Selected target capabilities and limits.
     * @param admitted Host-qualified tier for this variant. Never inferred from target names.
     * @return Detached validated import plan or a failure naming the offending reference.
     */
    [[nodiscard]] Result<ImportPlan> ResolveTextureReference(const TextureReference &reference, const ImportRequest *source,
                                                             std::uint64_t currentSourceRevision, const TargetProfile &profile,
                                                             TextureTier admitted);
}  // namespace Horo::VirtualTexture
