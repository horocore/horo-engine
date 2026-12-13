#pragma once

/** @file EnvironmentQueryCache.h
 * @brief Bounded Scene-owner reuse of complete adaptive tactical query results.
 */

#include "Horo/AI/EnvironmentQueryExecution.h"
#include "Horo/Foundation/Sha256.h"

namespace Horo::AI {
    namespace Detail {
        struct QueryCacheEntry;
    }

    /** @brief Exact version of one global or spatial dependency in the complete read footprint. */
    struct QueryCacheDependency final {
        QueryProviderId provider;
        std::uint64_t incarnation{};
        std::uint64_t dependency{};
        std::uint64_t scope{}; /**< Zero denotes a conservative global read. */
        std::uint64_t revision{};
        auto operator<=>(const QueryCacheDependency &) const = default;
    };

    /** @brief Borrowed semantic key supplied by trusted host composition. */
    struct QueryCacheKey final {
        QueryId query;
        Sha256Digest artifact;
        std::span<const std::byte>
            canonicalInputs; /**< Exact parameters, versions, seeds and effective policies not captured as contexts. */
        std::span<const QueryCacheDependency> dependencies; /**< Strictly ordered complete dependency set. */
        bool completeFootprint{};                           /**< True only if every dependency used by the query is represented. */
        bool sharedPointData{}; /**< Opt-in for requester-independent point data. The default isolates exact agents. */
    };

    /** @brief Bounded owner-thread cache keyed by a non-owning Scene incarnation.
     * @details The host stores complete adaptive results after publication and attempts reuse after fresh input capture.
     * Caller-owned snapshots are historical and survive eviction. The host accounts for those copies separately.
     */
    class QueryResultCache final {
    public:
        /** @brief Validates the configured cache ceilings independently of a live Scene.
         * @param limits The requested entry, byte, and lifetime ceilings.
         * @return Success when the limits can hold at least one entry's metadata, or a typed limit failure.
         */
        [[nodiscard]] static Result<void> ValidateLimits(QueryResultCacheLimits limits);
        /** @brief Creates the empty Scene cache with validated positive limits. @return Cache or typed limit failure. */
        [[nodiscard]] static Result<QueryResultCache> Create(const Runtime::RuntimeSceneView &scene, QueryResultCacheLimits limits);
        QueryResultCache(const QueryResultCache &) = delete;
        QueryResultCache &operator=(const QueryResultCache &) = delete;
        QueryResultCache(QueryResultCache &&other) noexcept;
        QueryResultCache &operator=(QueryResultCache &&) = delete;
        /** @brief Releases the detached results retained by this Scene cache. */
        ~QueryResultCache() noexcept;

        /** @brief Checks the exact Scene incarnation across structural revisions. */
        [[nodiscard]] bool IsFor(const Runtime::RuntimeSceneView &scene) const noexcept;

        /** @brief Copies a complete current result after admission and evicts oldest entries as needed.
         * @details A delayed publication cannot replace a newer entry with the same cache identity.
         * @param scene Fresh matching Scene view. @param inputs Exact request owner and original execution capture.
         * @param source Live authorization for the captured inputs. @param key Complete host-owned cache identity.
         * @param result Just-published adaptive result from the original capture. @param tick Current simulation tick.
         * @return True if retained, false if uncacheable, or a typed storage limit failure.
         */
        [[nodiscard]] Result<bool> Store(const Runtime::RuntimeSceneView &scene, const QueryExecutionInputs &inputs,
                                         const IQueryExecutionSource &source, const QueryCacheKey &key, const QueryExecutionResult &result,
                                         std::uint64_t tick);

        /** @brief Reads a matching unexpired result after revalidating authorization and entity-bearing Scene revisions.
         * @param scene Fresh matching Scene view. @param inputs Exact current request owner/context.
         * @param source Live authorization for the captured inputs. @param key Complete host-owned cache identity.
         * @param tick Current simulation tick. @return Retained historical result without publication authority, or null on miss.
         */
        [[nodiscard]] std::shared_ptr<const QueryExecutionResult> Lookup(const Runtime::RuntimeSceneView &scene,
                                                                         const QueryExecutionInputs &inputs,
                                                                         const IQueryExecutionSource &source, const QueryCacheKey &key,
                                                                         std::uint64_t tick) const;
        /** @brief Drops retained entries and fences pending native requests on explicit invalidation.
         * @details Previously admitted queries may still finish for their owners but cannot reuse or repopulate this cache.
         */
        void Clear() noexcept;

    private:
        friend class QueryExecution;
        using Entry = Detail::QueryCacheEntry;

        QueryResultCache(const Runtime::RuntimeSceneView &scene, QueryResultCacheLimits limits);
        [[nodiscard]] bool Expired(const Entry &entry, std::uint64_t tick) const noexcept;
        [[nodiscard]] static bool Matches(const Entry &entry, const QueryCacheKey &key, const QueryExecutionInputs &inputs);
        Runtime::RuntimeSceneView scene_;
        QueryResultCacheLimits limits_;
        std::vector<Entry> entries_;
        std::size_t bytes_{};
        std::uint64_t generation_{1}; /**< Cache lifetime captured by native requests before provider work starts. */
    };
}  // namespace Horo::AI
