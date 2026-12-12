#include "Horo/Runtime/Save/SaveRepository.h"

#include "SaveRepositoryJournal.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <new>
#include <type_traits>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Status = SaveRepositoryStatus;
        using Commit = SaveOperationCommitOutcome;
        using Reply = SaveRepositoryResult;
        using Admission = Result<SaveRepositoryTicket>;
        using OpenResult = Result<std::unique_ptr<ISaveRepository>>;

        /** @brief Bound the aggregate payload pinned by full request and response queues as well as each cut. */
        bool ValidLimits(const SaveRepositoryLimits &limits) noexcept {
            constexpr std::size_t queueBudget = 128U * 1024U * 1024U;
            return limits.operations > 0 && limits.operations <= 256 && limits.records > 0 && limits.records <= 65536 &&
                   limits.payloadBytes > 0 && limits.payloadBytes <= queueBudget / limits.operations && limits.receipts > 0 &&
                   limits.receipts <= 65536 && limits.batchRecords > 0 && limits.batchRecords <= 4096;
        }

        bool ValidKey(const SaveRepositoryKey &key) noexcept {
            return key.kind <= SaveRepositoryKind::Checkpoint && key.id.IsValid();
        }

        /** @brief Require a canonical ordering so different permutations cannot silently share a receipt. */
        bool ValidRequest(const SaveRepositoryRequest &request, const SaveRepositoryHead &expected,
                          const SaveRepositoryLimits &limits) noexcept {
            if (const auto *id = std::get_if<SaveRepositoryMutationId>(&request))
                return id->IsValid();
            if (const auto *query = std::get_if<SaveRepositoryQuery>(&request))
                return query->maximumRecords > 0 && query->maximumRecords <= limits.batchRecords &&
                       (!query->cursor || (query->cursor->head == expected && ValidKey(query->cursor->after)));
            const auto *transaction = std::get_if<SaveRepositoryTransaction>(&request);
            if (!transaction || !transaction->mutation.IsValid() || transaction->records.empty() ||
                transaction->records.size() > limits.batchRecords)
                return false;
            auto remaining = limits.payloadBytes;
            const SaveRepositoryKey *previous = nullptr;
            for (const auto &row : transaction->records) {
                if (!ValidKey(row.key) || !row.schema.IsValid() || row.bytes.empty() || row.bytes.size() > remaining ||
                    (previous && row.key <= *previous))
                    return false;
                remaining -= row.bytes.size();
                previous = &row.key;
            }
            return true;
        }

        /** @brief Bind canonical rows to their mutation and original authority, including writer handoff boundaries. */
        Sha256Digest BatchDigest(const SaveRepositoryHead &prior, const SaveRepositoryTransaction &transaction) noexcept {
            Sha256Builder hash;
            const auto &scope = prior.scope;
            for (const auto &id : {scope.product.Bytes(), scope.environment.Bytes(), scope.owner.Bytes(), scope.world.Bytes(),
                                   scope.partition.Bytes(), scope.timeline.Bytes(), transaction.mutation.Bytes()})
                (void)hash.Update(std::as_bytes(std::span{id}));
            std::array<std::byte, 16> version{};
            for (unsigned i = 0; i < 8; ++i) {
                version[i] = static_cast<std::byte>(prior.epoch >> (8 * i));
                version[i + 8] = static_cast<std::byte>(prior.revision >> (8 * i));
            }
            (void)hash.Update(version);
            for (const auto &row : transaction.records) {
                const auto size = static_cast<std::uint32_t>(row.bytes.size());
                std::array<std::byte, 9> fields{static_cast<std::byte>(row.key.kind)};
                for (unsigned i = 0; i < 4; ++i) {
                    fields[1 + i] = static_cast<std::byte>(row.schema.Value() >> (8 * i));
                    fields[5 + i] = static_cast<std::byte>(size >> (8 * i));
                }
                // The aggregate input ceiling is below the SHA-256 length limit and this builder is fresh.
                (void)hash.Update(fields);
                (void)hash.Update(std::as_bytes(std::span{row.key.id.Bytes()}));
                (void)hash.Update(row.bytes);
            }
            return hash.Finalize();
        }

        struct Receipt final {
            SaveRepositoryHead prior;
            Sha256Digest digest;

            Reply Published() const noexcept {
                auto head = prior;
                ++head.revision;
                return {Status::Published, Commit::Committed, head};
            }
        };

        struct Work final {
            SaveRepositoryTicket ticket;
            SaveRepositoryHead expected;
            SaveRepositoryRequest request;
            CancellationToken stop;
            std::optional<Reply> result;
        };

        /** @brief Single writer. Only the reference adapter performs work during AdvanceOne. */
        class ReferenceRepository final : public ISaveRepository {
        public:
            ReferenceRepository(SaveRepositoryScope scope, SaveRepositoryLimits limits) : limits_(limits), head_{scope, 1, 1} {
                queue_.reserve(limits.operations);
            }

            bool Recover(std::unique_ptr<RepositoryDetail::Journal> journal) {
                auto target = head_;
                if (!journal->Open(target, limits_) || !target.IsValid() || target.scope != head_.scope ||
                    target.revision - 1 > limits_.receipts)
                    return false;
                while (head_.revision < target.revision) {
                    auto prior = head_;
                    SaveRepositoryRequest request{SaveRepositoryTransaction{}};
                    auto &batch = std::get<SaveRepositoryTransaction>(request);
                    Sha256Digest digest;
                    if (!journal->Read(prior, batch, digest) || prior.scope != head_.scope || prior.revision != head_.revision ||
                        prior.epoch < head_.epoch || prior.epoch > target.epoch || !ValidRequest(request, prior, limits_) ||
                        receipts_.contains(batch.mutation) || BatchDigest(prior, batch) != digest)
                        return false;
                    head_ = prior;
                    if (Publish(batch, {}).status != Status::Published)
                        return false;
                }
                head_ = target;
                journal_ = std::move(journal);
                return true;
            }

            SaveRepositoryHealth Health() const noexcept override {
                return {journal_ ? SaveRepositoryCapability::Durable : SaveRepositoryCapability::Volatile,
                        !closed_,
                        head_,
                        queue_.size(),
                        receipts_.size(),
                        payloadBytes_};
            }

            Admission Submit(const SaveRepositoryHead &expected, const SaveRepositoryRequest &request, CancellationToken stop) override {
                if (closed_)
                    return Admission::Failure(MakeError(SaveErrors::LifecycleUnavailable));
                if (!expected.IsValid() || expected.scope != head_.scope || expected.epoch != head_.epoch)
                    return Admission::Failure(MakeError(SaveErrors::GenerationStale));
                if (!ValidRequest(request, expected, limits_))
                    return Admission::Failure(MakeError(SaveErrors::OperationInvalid));
                if (queue_.size() == limits_.operations || sequence_ == std::numeric_limits<std::uint64_t>::max())
                    return Admission::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
                try {
                    const SaveRepositoryTicket ticket{sequence_ + 1, issuer_};
                    queue_.push_back({ticket, expected, request, std::move(stop), {}});
                    sequence_ = ticket.sequence;
                    return Admission::Success(ticket);
                } catch (const std::bad_alloc &) {
                    return Admission::Failure(MakeError(SaveErrors::OperationAllocationFailed));
                }
            }

            bool AdvanceOne() noexcept override {
                const auto pending = std::ranges::find_if(queue_, [](const Work &job) {
                    return !job.result;
                });
                if (pending == queue_.end())
                    return false;
                try {
                    pending->result = Execute(*pending);
                } catch (const std::bad_alloc &) {
                    pending->result = Rejected(Status::AllocationFailed);
                }
                return true;
            }

            Result<Reply> Take(SaveRepositoryTicket ticket) override {
                const auto job = std::ranges::find(queue_, ticket, &Work::ticket);
                if (job == queue_.end())
                    return Result<Reply>::Failure(MakeError(SaveErrors::OperationInvalid));
                if (!job->result)
                    return Result<Reply>::Failure(MakeError(SaveErrors::OperationInProgress));
                auto reply = std::move(*job->result);
                queue_.erase(job);
                return Result<Reply>::Success(std::move(reply));
            }

            Result<SaveRepositoryHead> Fence(const SaveRepositoryHead &expected) override {
                using Fenced = Result<SaveRepositoryHead>;
                if (closed_ || head_.epoch == std::numeric_limits<std::uint64_t>::max())
                    return Fenced::Failure(MakeError(SaveErrors::LifecycleUnavailable));
                if (expected != head_)
                    return Fenced::Failure(MakeError(SaveErrors::GenerationStale));
                if (journal_ && !journal_->Fence(head_)) {
                    closed_ = true;
                    return Fenced::Failure(MakeError(SaveErrors::LifecycleUnavailable));
                }
                ++head_.epoch;
                return Fenced::Success(head_);
            }

            void Close() noexcept override {
                closed_ = true;
            }

        private:
            Reply Rejected(Status reason) const noexcept {
                return {reason, Commit::NotCommitted, head_};
            }

            Reply Execute(const Work &job) {
                if (job.expected.epoch != head_.epoch)
                    return Rejected(Status::StaleHead);
                const auto *write = std::get_if<SaveRepositoryTransaction>(&job.request);
                if (write) {
                    const auto prior = receipts_.find(write->mutation);
                    if (prior != receipts_.end()) {
                        const auto &receipt = prior->second;
                        if (job.expected != receipt.prior || BatchDigest(job.expected, *write) != receipt.digest)
                            return Rejected(Status::MutationMismatch);
                        return receipt.Published();
                    }
                }
                if (closed_ || job.stop.IsCancellationRequested())
                    return Rejected(Status::Cancelled);
                if (job.expected != head_)
                    return Rejected(Status::StaleHead);
                if (write)
                    return Publish(*write, job.stop);
                if (const auto *query = std::get_if<SaveRepositoryQuery>(&job.request))
                    return Page(*query);
                const auto receipt = receipts_.find(std::get<SaveRepositoryMutationId>(job.request));
                if (receipt == receipts_.end())
                    return {Status::UnknownMutation, Commit::Unknown, head_};
                return receipt->second.Published();
            }

            Reply Page(const SaveRepositoryQuery &query) const {
                Reply reply{Status::Page, Commit::NotCommitted, head_};
                auto it = query.cursor ? records_.upper_bound(query.cursor->after) : records_.begin();
                while (it != records_.end() && reply.records.size() < query.maximumRecords) {
                    reply.records.push_back(it->second);
                    ++it;
                }
                if (it != records_.end())
                    reply.next = SaveRepositoryCursor{head_, reply.records.back().key};
                return reply;
            }

            /** @brief Stage changed rows and the receipt before the no-fail publication step. */
            Reply Publish(const SaveRepositoryTransaction &write, const CancellationToken &stop) {
                if (receipts_.size() == limits_.receipts || head_.revision == std::numeric_limits<std::uint64_t>::max())
                    return Rejected(Status::Capacity);
                auto bytes = payloadBytes_;
                auto count = records_.size();
                for (const auto &row : write.records) {
                    const auto old = records_.find(row.key);
                    if (old != records_.end()) {
                        if (row.key.kind == SaveRepositoryKind::Checkpoint)
                            return Rejected(Status::MarkerExists);
                        bytes -= old->second.bytes.size();
                    } else if (++count > limits_.records) {
                        return Rejected(Status::Capacity);
                    }
                }
                decltype(records_) staged;
                for (const auto &row : write.records) {
                    if (row.bytes.size() > limits_.payloadBytes - bytes)
                        return Rejected(Status::Capacity);
                    bytes += row.bytes.size();
                    staged.emplace(row.key, row);
                }
                const Receipt receipt{head_, BatchDigest(head_, write)};
                if (stop.IsCancellationRequested())
                    return Rejected(Status::Cancelled);
                auto inserted = receipts_.emplace(write.mutation, receipt).first;
                if (journal_) {
                    using Outcome = RepositoryDetail::WriteOutcome;
                    const auto outcome = journal_->Append(head_, write, receipt.digest, stop);
                    if (outcome != Outcome::Committed) {
                        receipts_.erase(inserted);
                        if (outcome == Outcome::Capacity)
                            return Rejected(Status::Capacity);
                        if (outcome == Outcome::Cancelled)
                            return Rejected(Status::Cancelled);
                        // Reopen and reconcile before using the cache after any storage failure.
                        closed_ = true;
                        return {Status::StorageFailed, outcome == Outcome::Unknown ? Commit::Unknown : Commit::NotCommitted, head_};
                    }
                }
                // Identical allocators transfer new nodes without copying dormant payloads. Keys already
                // present remain in staged. Their replacements own all bytes and need only a no-throw swap.
                static_assert(std::is_nothrow_swappable_v<SaveRepositoryRecord>);
                records_.merge(staged);
                for (auto &[key, replacement] : staged)
                    std::swap(records_.find(key)->second, replacement);
                payloadBytes_ = bytes;
                ++head_.revision;
                return receipt.Published();
            }

            std::shared_ptr<const SaveRepositoryIssuer> issuer_{std::make_shared<SaveRepositoryIssuer>()};
            std::unique_ptr<RepositoryDetail::Journal> journal_;
            SaveRepositoryLimits limits_;
            SaveRepositoryHead head_;
            std::vector<Work> queue_;
            std::map<SaveRepositoryKey, SaveRepositoryRecord> records_;
            std::map<SaveRepositoryMutationId, Receipt> receipts_;
            std::uint64_t sequence_{};
            std::size_t payloadBytes_{};
            bool closed_{};
        };

        class NullRepository final : public ISaveRepository {
            SaveRepositoryHealth Health() const noexcept override {
                return {};
            }

            Admission Submit(const SaveRepositoryHead &, const SaveRepositoryRequest &, CancellationToken) override {
                return Admission::Failure(MakeError(SaveErrors::CompositionUnsupported));
            }

            bool AdvanceOne() noexcept override {
                return false;
            }

            Result<Reply> Take(SaveRepositoryTicket) override {
                return Result<Reply>::Failure(MakeError(SaveErrors::CompositionUnsupported));
            }

            Result<SaveRepositoryHead> Fence(const SaveRepositoryHead &) override {
                return Result<SaveRepositoryHead>::Failure(MakeError(SaveErrors::CompositionUnsupported));
            }

            void Close() noexcept override {}
        };
    }  // namespace

    /** @copydoc CreateNullSaveRepository */
    Result<std::unique_ptr<ISaveRepository>> CreateNullSaveRepository() {
        try {
            return OpenResult::Success(std::make_unique<NullRepository>());
        } catch (const std::bad_alloc &) {
            return OpenResult::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    Result<std::unique_ptr<ISaveRepository>> RepositoryDetail::Open(SaveRepositoryScope scope, SaveRepositoryLimits limits,
                                                                    std::unique_ptr<Journal> journal) {
        if (!scope.IsValid() || !ValidLimits(limits) || !journal)
            return OpenResult::Failure(MakeError(SaveErrors::CompositionInvalid));
        try {
            auto store = std::make_unique<ReferenceRepository>(scope, limits);
            if (!store->Recover(std::move(journal)))
                return OpenResult::Failure(MakeError(SaveErrors::CompositionInvalid));
            return OpenResult::Success(std::move(store));
        } catch (const std::bad_alloc &) {
            return OpenResult::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc CreateMemorySaveRepository */
    Result<std::unique_ptr<ISaveRepository>> CreateMemorySaveRepository(SaveRepositoryScope scope, SaveRepositoryLimits limits) {
        if (!scope.IsValid() || !ValidLimits(limits))
            return OpenResult::Failure(MakeError(SaveErrors::CompositionInvalid));
        try {
            return OpenResult::Success(std::make_unique<ReferenceRepository>(scope, limits));
        } catch (const std::bad_alloc &) {
            return OpenResult::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }
}  // namespace Horo::Runtime
