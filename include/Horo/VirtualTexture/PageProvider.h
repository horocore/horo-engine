#pragma once

/**
 * @file PageProvider.h
 * @brief Bounded worker reads from one immutable, verified virtual texture generation.
 */

#include "Horo/Assets/AssetProvider.h"
#include "Horo/VirtualTexture/PageStore.h"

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
        ~PageProvider() override;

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
        explicit PageProvider(std::shared_ptr<State> state) noexcept;
        std::atomic<std::shared_ptr<State>> state_;
    };
}  // namespace Horo::VirtualTexture
