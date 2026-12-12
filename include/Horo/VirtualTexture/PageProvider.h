#pragma once

/**
 * @file PageProvider.h
 * @brief Bounded worker reads from one immutable, verified virtual texture generation.
 */

#include "Horo/Assets/AssetProvider.h"
#include "Horo/VirtualTexture/PageStore.h"
#include "Horo/VirtualTexture/TextureReference.h"

#include <atomic>

namespace Horo::VirtualTexture {
    /** @brief Exact identity and per-request decoded byte ceiling supplied by the owning scheduler. */
    struct PageReadRequest final {
        Sha256Digest generation; /**< Complete manifest envelope digest. */
        PageCoordinate page;
        std::uint64_t operation{}; /**< Nonzero owner-issued ID echoed on completion. */
        std::size_t maximumResultBytes{};
    };

    /** @brief Detached page bytes and operation evidence for the owner's final freshness check. */
    struct PageReadResult final {
        PageReadRequest request;
        std::vector<std::byte> bytes;
    };

    /** @brief Admission and result ceilings shared by page and complete envelope requests. */
    struct PageProviderLimits final {
        std::size_t maximumOutstanding{};
        std::size_t maximumPageBytes{};
        std::size_t maximumAssetBytes{};
    };

    /** @brief Detached sampling and storage description for a single verified publication. */
    struct TextureDescriptor final {
        ImportPlan image; /**< Geometry, channel layout, sampling settings and immutable target capabilities. */
        Sha256Digest generation;
        PageCodec codec;
        std::size_t pageBytes{};
        TextureTier tier;
        PageProviderLimits limits;
    };

    /** @brief Trusted selection and bounded inventory supplied by a package or project publication owner. */
    struct PageOpenRequest final {
        Assets::AssetId asset;
        Sha256Digest generation; /**< Complete manifest envelope digest from the publication. */
        Sha256Digest dependencyFingerprint;
        TargetProfile profile;
        Assets::AssetCookLimits limits; /**< Maximum individual envelope bytes and total asset count. */
        std::size_t maximumGenerationBytes{}; /**< Combined root and pack envelope budget. */
    };

    namespace PageReadErrors {
        /** @brief Provider is retired or the request has already terminated. */
        extern const ErrorCodeDescriptor Closed;
        /** @brief Requested coordinate or artifact does not exist in this generation. */
        extern const ErrorCodeDescriptor Missing;
        /** @brief Retry after an outstanding reservation completes or is released. */
        extern const ErrorCodeDescriptor Busy;
    }  // namespace PageReadErrors

    /** @brief Exclusive reservation transferable to a worker. Destruction releases an unconsumed slot. */
    class PageReadHandle final {
    public:
        PageReadHandle(const PageReadHandle &) = delete;
        PageReadHandle &operator=(const PageReadHandle &) = delete;
        PageReadHandle(PageReadHandle &&) noexcept;
        PageReadHandle &operator=(PageReadHandle &&) noexcept;
        ~PageReadHandle();

        /**
         * @brief Consumes the reservation on a worker and verifies only the exact stored range.
         * @return Owned decoded bytes or a typed error. Every terminal path releases admission.
         * @pre The caller has sole access to this handle. Concurrent cancellation uses the supplied token.
         */
        [[nodiscard]] Result<PageReadResult> Complete();

    private:
        friend class PageProvider;
        struct Reservation;
        explicit PageReadHandle(std::unique_ptr<Reservation> reservation) noexcept;
        std::unique_ptr<Reservation> reservation_;
    };

    /** @brief Thread-safe in-memory provider pinned to one generation. No mutable selector or path lookup. */
    class PageProvider final : public Assets::IAssetProvider {
    public:
        /**
         * @brief Checks a sealed generation against the host-selected publication before serving requests.
         * @param published Bounded Assets provider pinned to one published generation or package for this call.
         * @param generation Shared immutable root and pack bytes.
         * @param limits Nonzero concurrency, decoded page and full envelope limits.
         * @param cancellation Stop signal rechecked between publication reads.
         * @return A provider retaining only verified texture artifacts, or a typed rejection.
         * @pre Call on a worker. Verification loads one full envelope at a time through the supplied authority.
         */
        [[nodiscard]] static Result<std::shared_ptr<PageProvider>>
        Create(const Assets::IAssetProvider &published, PageGenerationLease generation, PageProviderLimits limits,
               const CancellationToken &cancellation = {});
        /**
         * @brief Opens a published generation without source pixels, cache access or a prior cook lease.
         * @param published Host provider pinned for this call and bounded at the I/O boundary.
         * @param request Trusted manifest identity, active profile and inventory limits.
         * @param limits Admission and read limits for the returned provider.
         * @param cancellation Stop signal checked between artifact loads and page decodes.
         * @return An independent immutable provider after every pack and range verifies, or a typed failure.
         * @pre Call on a worker. The owner checks selection freshness before installing the result.
         */
        [[nodiscard]] static Result<std::shared_ptr<PageProvider>>
        Open(const Assets::IAssetProvider &published, const PageOpenRequest &request, PageProviderLimits limits,
             const CancellationToken &cancellation = {});
        ~PageProvider() override;

        /**
         * @brief Resolves a durable texture slot against the current sealed metadata without source pixels.
         * @param reference Required asset, sampling intent and tier from the owning document.
         * @param admitted Host-qualified tier for this composition.
         * @return Owned descriptor or an identity, compatibility or lifecycle failure.
         * @details Call during binding preparation. The result keeps no provider or page data alive.
         */
        [[nodiscard]] Result<TextureDescriptor> Describe(const TextureReference &reference, TextureTier admitted) const;

        /**
         * @brief Reserves one exact page without decoding or waiting for worker capacity.
         * @param request Generation, coordinates, operation and limit copied for the worker.
         * @param cancellation Shared stop signal retained by the handle.
         * @return A move-only reservation or an immediate admission error.
         */
        [[nodiscard]] Result<PageReadHandle> BeginRead(PageReadRequest request, CancellationToken cancellation = {}) const;
        /** @copydoc Assets::IAssetProvider::Exists */
        [[nodiscard]] Result<bool> Exists(Assets::AssetId id, const CancellationToken &cancellation) const override;
        /** @copydoc Assets::IAssetProvider::Load */
        [[nodiscard]] Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &cancellation) const override;
        /** @brief Rejects new work and invalidates outstanding results without joining any worker. */
        void Shutdown() noexcept;

    private:
        friend class PageReadHandle;
        struct State;
        /** @brief Indexes a sealed generation, optionally comparing an existing lease with a publication. */
        static Result<std::shared_ptr<PageProvider>> Admit(PageGenerationLease generation, PageProviderLimits limits,
                                                           const CancellationToken &cancellation,
                                                           const Assets::IAssetProvider *compare);
        explicit PageProvider(std::shared_ptr<State> state) noexcept;
        std::atomic<std::shared_ptr<State>> state_;
    };
}  // namespace Horo::VirtualTexture
