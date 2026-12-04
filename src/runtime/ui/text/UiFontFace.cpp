#include "UiFontFaceStorage.h"

#include "Horo/Runtime/Ui/UiErrors.h"

#include <new>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        /** @brief Reports a malformed font descriptor or payload. */
        [[nodiscard]] Result<UiFontFace> InvalidFont() {
            return Result<UiFontFace>::Failure(MakeError(UiErrors::TextFontInvalid));
        }
    }  // namespace

    /** @copydoc UiFontFaceDescriptor::IsValid */
    bool UiFontFaceDescriptor::IsValid() const noexcept {
        return id.IsValid() && sourceAsset.IsValid() == revision.IsValid();
    }

    /** @brief Releases the native face before the immutable font blob. */
    UiFontFace::Storage::~Storage() {
        if (face != nullptr)
            hb_face_destroy(face);
        if (blob != nullptr)
            hb_blob_destroy(blob);
    }

    /** @copydoc UiFontFace::Create */
    Result<UiFontFace> UiFontFace::Create(const UiFontFaceDescriptor &descriptor, const std::span<const std::uint8_t> bytes) {
        if (!descriptor.IsValid() || bytes.empty() || bytes.size() > MaximumUiFontFaceBytes)
            return InvalidFont();
        try {
            auto storage = std::make_shared<Storage>();
            storage->descriptor = descriptor;
            storage->bytes.assign(bytes.begin(), bytes.end());
            storage->blob = hb_blob_create(reinterpret_cast<const char *>(storage->bytes.data()), storage->bytes.size(),
                                           HB_MEMORY_MODE_READONLY, nullptr, nullptr);
            if (storage->blob == nullptr || hb_face_count(storage->blob) <= descriptor.collectionIndex)
                return InvalidFont();
            storage->face = hb_face_create(storage->blob, descriptor.collectionIndex);
            if (storage->face == nullptr || hb_face_get_upem(storage->face) == 0 || hb_face_get_glyph_count(storage->face) == 0)
                return InvalidFont();
            return Result<UiFontFace>::Success(UiFontFace{std::move(storage)});
        } catch (const std::bad_alloc &) {
            return InvalidFont();
        }
    }

    /** @copydoc UiFontFace::~UiFontFace */
    UiFontFace::~UiFontFace() = default;

    /** @copydoc UiFontFace::UiFontFace(const UiFontFace&) */
    UiFontFace::UiFontFace(const UiFontFace &other) noexcept = default;

    /** @copydoc UiFontFace::operator=(const UiFontFace&) */
    UiFontFace &UiFontFace::operator=(const UiFontFace &other) noexcept = default;

    /** @copydoc UiFontFace::UiFontFace(UiFontFace&&) */
    UiFontFace::UiFontFace(UiFontFace &&other) noexcept = default;

    /** @copydoc UiFontFace::operator=(UiFontFace&&) */
    UiFontFace &UiFontFace::operator=(UiFontFace &&other) noexcept = default;

    /** @copydoc UiFontFace::UiFontFace(std::shared_ptr<const Storage>) */
    UiFontFace::UiFontFace(std::shared_ptr<const Storage> storage) noexcept : storage_(std::move(storage)) {}

    /** @copydoc UiFontFace::Id */
    UiFontFaceId UiFontFace::Id() const noexcept {
        return storage_ ? storage_->descriptor.id : UiFontFaceId{};
    }

    /** @copydoc UiFontFace::SourceAsset */
    Assets::AssetId UiFontFace::SourceAsset() const noexcept {
        return storage_ ? storage_->descriptor.sourceAsset : Assets::AssetId{};
    }

    /** @copydoc UiFontFace::Revision */
    UiFontFaceRevision UiFontFace::Revision() const noexcept {
        return storage_ ? storage_->descriptor.revision : UiFontFaceRevision{};
    }

    /** @copydoc UiFontFace::CollectionIndex */
    std::uint32_t UiFontFace::CollectionIndex() const noexcept {
        return storage_ ? storage_->descriptor.collectionIndex : 0;
    }

    /** @copydoc UiFontFace::UnitsPerEm */
    std::uint32_t UiFontFace::UnitsPerEm() const noexcept {
        return storage_ ? hb_face_get_upem(storage_->face) : 0;
    }

    /** @copydoc UiFontFace::IsValid */
    bool UiFontFace::IsValid() const noexcept {
        return storage_ != nullptr && storage_->face != nullptr && storage_->descriptor.IsValid() && UnitsPerEm() != 0;
    }

    /** @copydoc UiFontFace::SharesGeneration */
    bool UiFontFace::SharesGeneration(const UiFontFace &other) const noexcept {
        return storage_ && storage_ == other.storage_;
    }
}  // namespace Horo::Runtime::Ui
