#include "Horo/VirtualTexture/PageProvider.h"

#include "Horo/Foundation/JobAdmission.h"
#include "Horo/Foundation/JobSystem.h"
#include "PageReadStatus.h"
#include "PublicationRead.h"
#include "TextureCompatibility.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <map>
#include <new>
#include <tuple>

namespace Horo::VirtualTexture {
    namespace PageReadErrors {
        const ErrorCodeDescriptor Closed{.domain = ErrorDomainId{"horo.vtx.provider"},
                                         .code = ErrorCode{"vtx.provider.closed"},
                                         .defaultSeverity = ErrorSeverity::Info,
                                         .summary = "The virtual texture provider or reservation is closed.",
                                         .remediationHint = "Request a page from a live generation.",
                                         .deprecatedBy = std::nullopt};
        const ErrorCodeDescriptor Missing{.domain = ErrorDomainId{"horo.vtx.provider"},
                                          .code = ErrorCode{"vtx.provider.missing"},
                                          .defaultSeverity = ErrorSeverity::Error,
                                          .summary = "The page or artifact is absent from the pinned generation.",
                                          .remediationHint = "Check the selected manifest and page coordinates.",
                                          .deprecatedBy = std::nullopt};
        const ErrorCodeDescriptor Unavailable{.domain = ErrorDomainId{"horo.vtx.provider"},
                                              .code = ErrorCode{"vtx.provider.unavailable"},
                                              .defaultSeverity = ErrorSeverity::Error,
                                              .summary = "The selected publication could not supply a texture artifact.",
                                              .remediationHint = "Check the provider failure and the installed package inventory.",
                                              .deprecatedBy = std::nullopt};
        const ErrorCodeDescriptor Busy{.domain = ErrorDomainId{"horo.vtx.provider"},
                                       .code = ErrorCode{"vtx.provider.busy"},
                                       .defaultSeverity = ErrorSeverity::Info,
                                       .summary = "Virtual texture read or scheduler capacity is exhausted.",
                                       .remediationHint = "Retry when read and scheduler capacity are available.",
                                       .retryable = true,
                                       .deprecatedBy = std::nullopt};
    }  // namespace PageReadErrors

    /** @copydoc Detail::ReadPublication */
    Result<std::vector<std::uint8_t>> Detail::ReadPublication(const Assets::IAssetProvider &provider, const Assets::AssetId id,
                                                              const CancellationToken &stop) {
        using Return = Result<std::vector<std::uint8_t>>;
        if (stop.IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));
        try {
            auto bytes = provider.Load(id, stop);
            if (bytes.HasError()) {
                const auto &reason = stop.IsCancellationRequested() ? ExtractionCancelled : PageReadErrors::Unavailable;
                return Return::Failure(WrapError(reason, std::move(bytes).ErrorValue()));
            }
            if (stop.IsCancellationRequested())
                return Return::Failure(MakeError(ExtractionCancelled));
            return bytes;
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        } catch (...) {
            return Return::Failure(MakeError(stop.IsCancellationRequested() ? ExtractionCancelled : PageReadErrors::Unavailable));
        }
    }

    struct PageProvider::State final {
        PageGenerationLease generation;
        PageProviderLimits limits;
        std::size_t envelopeBytes{};
        std::map<Assets::AssetId, const PageArtifact *> artifacts;
        std::atomic<std::size_t> outstanding{};
        std::atomic<std::uint64_t> busyRejections{};
        std::atomic<bool> closed{};

        /** @brief Compare detached sampling and storage fields against this opening after checking ownership and slot compatibility. */
        bool MatchesDescriptorMetadata(const TextureDescriptor &descriptor, TextureTier admitted) const {
            return descriptor.tier == admitted && descriptor.image == generation->image &&
                   descriptor.codec == generation->encoding.Codec() && descriptor.pageBytes == generation->encoding.PageBytes() &&
                   descriptor.limits == limits;
        }

        /** @brief Validates a request without charging a slot. The caller pins state while using the returned range. */
        static Result<const PageRange *> Lookup(const std::shared_ptr<State> &state, const PageReadRequest &request,
                                                const CancellationToken &cancellation = {}) {
            using Return = Result<const PageRange *>;
            if (!state || state->closed.load())
                return Return::Failure(MakeError(PageReadErrors::Closed));
            if (cancellation.IsCancellationRequested())
                return Return::Failure(MakeError(ExtractionCancelled));
            const auto &image = *state->generation;
            if (!request.operation || !request.generation.SharesOwner(state))
                return Return::Failure(MakeError(ImportErrors::Stale, "Check the operation ID and live provider identity."));
            if (image.encoding.PageBytes() > request.maximumResultBytes)
                return Return::Failure(MakeError(ImportErrors::Capacity));
            const auto order = [](PageCoordinate page) {
                return std::tuple{page.mip, page.y, page.x};
            };
            const auto found = std::ranges::lower_bound(image.pages, order(request.page), {}, [&](const PageRange &range) {
                return order(range.coordinate);
            });
            if (found == image.pages.end() || found->coordinate != request.page)
                return Return::Failure(MakeError(PageReadErrors::Missing));
            return Return::Success(&*found);
        }

        /** @brief Nonblocking shared admission for page reservations and complete artifact loads. */
        bool Acquire() noexcept {
            auto active = outstanding.load();
            while (active < limits.maximumOutstanding) {
                if (outstanding.compare_exchange_weak(active, active + 1))
                    return true;
            }
            busyRejections.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
    };

    struct PageReadHandle::Reservation final {
        std::shared_ptr<PageProvider::State> owner;
        PageReadRequest request;
        CancellationToken cancellation;
        const PageRange *range{};

        explicit Reservation(std::shared_ptr<PageProvider::State> state = {}) noexcept : owner(std::move(state)) {}

        Reservation(const Reservation &) = delete;
        Reservation &operator=(const Reservation &) = delete;

        ~Reservation() {
            if (owner)
                --owner->outstanding;
        }
    };

    /** @copydoc PageReadHandle::PageReadHandle */
    PageReadHandle::PageReadHandle(std::unique_ptr<Reservation> reservation) noexcept : reservation_(std::move(reservation)) {}

    /** @copydoc PageReadHandle::PageReadHandle */
    PageReadHandle::PageReadHandle(PageReadHandle &&) noexcept = default;
    /** @copydoc PageReadHandle::operator= */
    PageReadHandle &PageReadHandle::operator=(PageReadHandle &&) noexcept = default;
    /** @copydoc PageReadHandle::~PageReadHandle */
    PageReadHandle::~PageReadHandle() = default;

    /** @copydoc PageReadHandle::Complete */
    Result<PageReadResult> PageReadHandle::Complete() {
        const auto read = std::move(reservation_);
        return Decode(read.get());
    }

    /** @copydoc PageReadHandle::Decode */
    Result<PageReadResult> PageReadHandle::Decode(const Reservation *read) {
        using Return = Result<PageReadResult>;
        if (!read || read->owner->closed.load())
            return Return::Failure(MakeError(PageReadErrors::Closed));
        if (read->cancellation.IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));
        const auto &generation = *read->owner->generation;
        const auto &range = *read->range;
        const auto &pack = generation.packs[range.pack];
        if (pack.payloadBytes > pack.envelope.size() || range.offset > pack.payloadBytes ||
            range.receipt.storedBytes > pack.payloadBytes - range.offset)
            return Return::Failure(MakeError(PageIntegrityFailed));
        const auto payload = std::as_bytes(std::span{pack.envelope}).last(pack.payloadBytes);
        const auto bytes = payload.subspan(range.offset, range.receipt.storedBytes);
        try {
            PageReadResult result{read->request, generation.encoding.PageBytes()};
            if (auto decoded = generation.encoding.Decode(range.receipt, bytes, result.bytes); decoded.HasError())
                return Return::Failure(decoded.ErrorValue());
            if (read->owner->closed.load())
                return Return::Failure(MakeError(PageReadErrors::Closed));
            if (read->cancellation.IsCancellationRequested())
                return Return::Failure(MakeError(ExtractionCancelled));
            return Return::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    struct PageReadJob::Operation final {
        // First member is destroyed last, after output, job handle and provider slot.
        struct RetirementSignal final {
            std::shared_ptr<std::atomic<bool>> retired = std::make_shared<std::atomic<bool>>(false);

            ~RetirementSignal() {
                retired->store(true, std::memory_order_release);
            }
        } signal;

        PageReadHandle read;
        JobHandle job;
        std::optional<PageReadResult> output;

        explicit Operation(PageReadHandle handle) : read(std::move(handle)) {}
    };

    /** @copydoc PageReadJob::operator= */
    PageReadJob &PageReadJob::operator=(PageReadJob &&other) noexcept {
        if (this != &other) {
            Cancel();
            operation_ = std::move(other.operation_);
        }
        return *this;
    }

    /** @copydoc PageReadJob::~PageReadJob */
    PageReadJob::~PageReadJob() {
        Cancel();
    }

    /** @copydoc PageReadJob::Retirement */
    std::optional<PageReadRetirement> PageReadJob::Retirement() const noexcept {
        if (!operation_)
            return std::nullopt;
        return PageReadRetirement{operation_->signal.retired};
    }

    /** @copydoc PageReadJob::Snapshot */
    std::optional<JobSnapshot> PageReadJob::Snapshot() const {
        return operation_ ? operation_->job.Snapshot() : std::nullopt;
    }

    /** @copydoc PageReadJob::Cancel */
    void PageReadJob::Cancel() noexcept {
        auto operation = std::move(operation_);
        if (!operation)
            return;
        try {
            (void)operation->job.RequestCancel();
        } catch (const std::bad_alloc &) {
            // The scheduler may allocate its diagnostic. Dropping ownership still revokes the worker's weak reference.
        }
    }

    /** @copydoc PageReadJob::Poll */
    Result<std::optional<PageReadResult>> PageReadJob::Poll(const PageProvider &active, const PageReadRequest &expected) {
        using Return = Result<std::optional<PageReadResult>>;
        if (!operation_)
            return Return::Failure(MakeError(PageReadErrors::Closed));
        const auto &read = *operation_->read.reservation_;
        if (read.cancellation.IsCancellationRequested()) {
            Cancel();
            return Return::Failure(MakeError(ExtractionCancelled));
        }
        const auto identity = active.Identity();
        if (expected != read.request || identity != read.request.generation) {
            Cancel();
            return Return::Failure(MakeError(identity == PageGenerationId{} ? PageReadErrors::Closed : ImportErrors::Stale));
        }
        auto ready = Detail::PageDecodeReady(Snapshot());
        if (ready.HasError()) {
            operation_.reset();
            return Return::Failure(std::move(ready).ErrorValue());
        }
        if (!ready.Value())
            return Return::Success(std::nullopt);

        // Only a terminal scheduler snapshot synchronizes access to the worker's output.
        const auto operation = std::move(operation_);
        if (!operation->output || !active.Matches(expected, *operation->output))
            return Return::Failure(MakeError(ImportErrors::Stale));
        return Return::Success(std::move(operation->output));
    }

    /** @copydoc PageProvider::ReadAsync */
    Result<PageReadJob> PageProvider::ReadAsync(const JobSystem &jobs, PageReadRequest request, CancellationToken cancellation) const {
        using Return = Result<PageReadJob>;
        auto read = BeginRead(request, cancellation);
        if (read.HasError())
            return Return::Failure(read.ErrorValue());
        try {
            auto operation = std::make_shared<PageReadJob::Operation>(std::move(read).Value());
            JobDescriptor descriptor;
            descriptor.parentCancellation = std::move(cancellation);
            descriptor.priority = JobPriority::Background;
            auto job = jobs.SubmitContext(descriptor, [weak = std::weak_ptr{operation}](const JobExecutionContext &context) {
                const auto work = weak.lock();
                if (!work || context.Cancellation().IsCancellationRequested())
                    return JobCancelled();
                if (auto progress = context.UpdateProgress("page.decode", 0.0F); progress.HasError())
                    return progress;
                auto decoded = PageReadHandle::Decode(work->read.reservation_.get());
                if (context.Cancellation().IsCancellationRequested())
                    return JobCancelled();
                if (decoded.HasError())
                    return Result<void>::Failure(decoded.ErrorValue());
                work->output.emplace(std::move(decoded).Value());
                return context.UpdateProgress("page.decode", 1.0F);
            });
            if (job.HasError()) {
                auto error = std::move(job).ErrorValue();
                if (IsJobAdmissionPressure(error))
                    return Return::Failure(WrapError(PageReadErrors::Busy, std::move(error)));
                return Return::Failure(std::move(error));
            }
            operation->job = std::move(job).Value();
            return Return::Success(PageReadJob(std::move(operation)));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProvider::PageProvider */
    PageProvider::PageProvider(std::shared_ptr<State> state) noexcept : state_(std::move(state)) {}

    /** @copydoc PageProvider::~PageProvider */
    PageProvider::~PageProvider() {
        Shutdown();
    }

    /** @copydoc PageProvider::Create */
    Result<std::shared_ptr<PageProvider>> PageProvider::Create(const Assets::IAssetProvider &published, PageGenerationLease generation,
                                                               const PageProviderLimits limits, const CancellationToken &cancellation) {
        const auto stop = cancellation;  // Host callbacks may rebind the caller's token.
        return Admit(std::move(generation), limits, stop, &published);
    }

    /** @copydoc PageProvider::Admit */
    Result<std::shared_ptr<PageProvider>> PageProvider::Admit(PageGenerationLease generation, const PageProviderLimits limits,
                                                              const CancellationToken &cancellation,
                                                              const Assets::IAssetProvider *compare) {
        using Return = Result<std::shared_ptr<PageProvider>>;
        if (!generation || !limits.maximumOutstanding || !limits.maximumAssetBytes ||
            generation->encoding.PageBytes() > limits.maximumPageBytes)
            return Return::Failure(MakeError(ImportErrors::Capacity, "Supply a generation and positive provider budgets."));
        try {
            auto state = std::make_shared<State>();
            state->limits = limits;
            state->generation = std::move(generation);
            const auto &packs = state->generation->packs;
            for (std::size_t index = 0; index <= packs.size(); ++index) {
                if (cancellation.IsCancellationRequested())
                    return Return::Failure(MakeError(ExtractionCancelled));
                const auto &artifact = index ? packs[index - 1] : state->generation->manifest;
                if (compare) {
                    const auto selected = Detail::ReadPublication(*compare, artifact.id, cancellation);
                    if (selected.HasError())
                        return Return::Failure(selected.ErrorValue());
                    if (selected.Value() != artifact.envelope)
                        return Return::Failure(
                            MakeError(ImportErrors::Stale, "The selected publication differs from the requested texture."));
                }
                if (artifact.envelope.size() > std::numeric_limits<std::size_t>::max() - state->envelopeBytes)
                    return Return::Failure(MakeError(ImportErrors::Capacity));
                state->envelopeBytes += artifact.envelope.size();
                if (!state->artifacts.emplace(artifact.id, &artifact).second)
                    return Return::Failure(MakeError(PageIntegrityFailed));
            }
            if (cancellation.IsCancellationRequested())
                return Return::Failure(MakeError(ExtractionCancelled));
            return Return::Success(std::shared_ptr<PageProvider>(new PageProvider(std::move(state))));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProvider::RetainedEnvelopeBytes */
    std::size_t PageProvider::RetainedEnvelopeBytes() const noexcept {
        const auto state = AcquireState();
        return state ? state->envelopeBytes : 0;
    }

    /** @copydoc PageProvider::ReadPressure */
    std::optional<PageReadPressure> PageProvider::ReadPressure() const noexcept {
        const auto state = AcquireState();
        if (!state || state->closed.load())
            return std::nullopt;
        return PageReadPressure{state->envelopeBytes, state->limits.maximumOutstanding, state->outstanding.load(std::memory_order_relaxed),
                                state->busyRejections.load(std::memory_order_relaxed)};
    }

    /** @copydoc PageProvider::Identity */
    PageGenerationId PageProvider::Identity() const noexcept {
        const auto state = AcquireState();
        if (!state || state->closed.load())
            return {};
        const auto &manifest = state->generation->manifest;
        return {manifest.id, manifest.digest, state};
    }

    /** @copydoc PageProvider::Matches */
    bool PageProvider::Matches(const PageReadRequest &expected, const PageReadResult &result) const noexcept {
        const auto state = AcquireState();
        if (!state || !expected.operation || expected != result.Request())
            return false;
        return expected.generation.SharesOwner(state) && result.bytes.size() == state->generation->encoding.PageBytes() &&
               result.bytes.size() <= expected.maximumResultBytes && !state->closed.load();
    }

    /** @copydoc PageProvider::Describe */
    Result<TextureDescriptor> PageProvider::Describe(const TextureReference &reference, const TextureTier admitted) const {
        using Return = Result<TextureDescriptor>;
        const auto state = AcquireState();
        if (!state || state->closed.load())
            return Return::Failure(MakeError(PageReadErrors::Closed));
        const auto &generation = *state->generation;
        try {
            if (auto match = Detail::MatchTextureReference(reference, generation.image, admitted); match.HasError())
                return Return::Failure(match.ErrorValue());
            const PageGenerationId id{generation.manifest.id, generation.manifest.digest, state};
            TextureDescriptor descriptor{generation.image, id,           generation.encoding.Codec(), generation.encoding.PageBytes(),
                                         admitted,         state->limits};
            if (state->closed.load())
                return Return::Failure(MakeError(PageReadErrors::Closed));
            return Return::Success(std::move(descriptor));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProvider::ValidateDescriptor */
    Result<void> PageProvider::ValidateDescriptor(const TextureDescriptor &descriptor, const TextureReference &reference,
                                                  const TextureTier admitted) const {
        const auto state = AcquireState();
        if (!state || state->closed.load())
            return Result<void>::Failure(MakeError(PageReadErrors::Closed));
        const auto &generation = *state->generation;
        try {
            if (!descriptor.generation.SharesOwner(state))
                return Result<void>::Failure(MakeError(ImportErrors::Stale, "Prepare the binding with the active provider."));
            if (auto match = Detail::MatchTextureReference(reference, generation.image, admitted); match.HasError())
                return match;
            if (!state->MatchesDescriptorMetadata(descriptor, admitted))
                return Result<void>::Failure(MakeError(ImportErrors::Stale, "Refresh the descriptor for the current tier and limits."));
            if (state->closed.load())
                return Result<void>::Failure(MakeError(PageReadErrors::Closed));
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProvider::ValidateRead */
    Result<void> PageProvider::ValidateRead(const PageReadRequest &request) const {
        const auto state = AcquireState();
        auto range = State::Lookup(state, request);
        if (range.HasError())
            return Result<void>::Failure(std::move(range).ErrorValue());
        return Result<void>::Success();
    }

    /** @copydoc PageProvider::BeginRead */
    Result<PageReadHandle> PageProvider::BeginRead(PageReadRequest request, CancellationToken cancellation) const {
        using Return = Result<PageReadHandle>;
        const auto state = AcquireState();
        auto range = State::Lookup(state, request, cancellation);
        if (range.HasError())
            return Return::Failure(std::move(range).ErrorValue());
        try {
            auto reservation = std::make_unique<PageReadHandle::Reservation>();
            if (!state->Acquire())
                return Return::Failure(MakeError(PageReadErrors::Busy));
            reservation->owner = state;
            reservation->request = request;
            reservation->range = range.Value();
            reservation->cancellation = std::move(cancellation);
            if (state->closed.load())
                return Return::Failure(MakeError(PageReadErrors::Closed));
            return Return::Success(PageReadHandle(std::move(reservation)));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProvider::Exists */
    Result<bool> PageProvider::Exists(const Assets::AssetId id, const CancellationToken &cancellation) const {
        const auto state = AcquireState();
        if (!state || state->closed.load())
            return Result<bool>::Failure(MakeError(PageReadErrors::Closed));
        if (cancellation.IsCancellationRequested())
            return Result<bool>::Failure(MakeError(ExtractionCancelled));
        return Result<bool>::Success(state->artifacts.contains(id));
    }

    /** @copydoc PageProvider::Load */
    Result<std::vector<std::uint8_t>> PageProvider::Load(const Assets::AssetId id, const CancellationToken &cancellation) const {
        using Return = Result<std::vector<std::uint8_t>>;
        const auto state = AcquireState();
        if (!state || state->closed.load())
            return Return::Failure(MakeError(PageReadErrors::Closed));
        if (cancellation.IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));
        const auto found = state->artifacts.find(id);
        if (found == state->artifacts.end())
            return Return::Failure(MakeError(PageReadErrors::Missing));
        const auto &bytes = found->second->envelope;
        if (bytes.size() > state->limits.maximumAssetBytes)
            return Return::Failure(MakeError(ImportErrors::Capacity));
        if (!state->Acquire())
            return Return::Failure(MakeError(PageReadErrors::Busy));
        const PageReadHandle::Reservation slot{state};
        try {
            constexpr std::size_t chunkBytes = 64 * 1024;
            std::vector<std::uint8_t> result;
            result.reserve(bytes.size());
            while (result.size() < bytes.size()) {
                if (state->closed.load())
                    return Return::Failure(MakeError(PageReadErrors::Closed));
                if (cancellation.IsCancellationRequested())
                    return Return::Failure(MakeError(ExtractionCancelled));
                const auto chunk = std::span{bytes}.subspan(result.size()).first(std::min(chunkBytes, bytes.size() - result.size()));
                result.insert(result.end(), chunk.begin(), chunk.end());
            }
            if (state->closed.load())
                return Return::Failure(MakeError(PageReadErrors::Closed));
            if (cancellation.IsCancellationRequested())
                return Return::Failure(MakeError(ExtractionCancelled));
            return Return::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProvider::AcquireState */
    std::shared_ptr<PageProvider::State> PageProvider::AcquireState() const noexcept {
        const std::lock_guard lock{stateMutex_};
        return state_;
    }

    /** @copydoc PageProvider::Shutdown */
    void PageProvider::Shutdown() noexcept {
        // Release the generation outside the lock, including any external storage owners.
        std::shared_ptr<State> retiring;
        {
            const std::lock_guard lock{stateMutex_};
            if (!state_)
                return;
            state_->closed.store(true);
            retiring = std::move(state_);
        }
    }
}  // namespace Horo::VirtualTexture
