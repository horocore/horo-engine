#include "../support/BenchmarkAllocationProbe.h"
#include "Horo/Runtime/Save/SaveRestoreTransaction.h"
#include "Horo/Runtime/Save/SaveWorldSnapshot.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Runtime;
    using Bytes = std::vector<std::byte>;
    using Clock = std::chrono::steady_clock;
    constexpr std::size_t PageBytes = 4096;
    constexpr std::size_t Samples = 9;

    template <class T> T Require(Result<T> value) {
        if (value.HasError())
            throw std::runtime_error(value.ErrorValue().code.Value());
        if constexpr (!std::is_void_v<T>)
            return std::move(value).Value();
    }

    struct Cost {
        std::uint64_t peakNs{};
        std::size_t peakAllocations{};

        /** @brief Include only owner-thread work, excluding fixture construction and detached preparation. */
        template <class F> void Measure(F &&work) {
            auto &probe = Tests::BenchmarkAllocationProbe::AllocationState();
            probe = {true, 0};
            const auto start = Clock::now();
            try {
                work();
            } catch (...) {
                probe.trackAllocations = false;
                throw;
            }
            const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
            probe.trackAllocations = false;
            peakNs = std::max(peakNs, static_cast<std::uint64_t>(duration.count()));
            peakAllocations = std::max(peakAllocations, probe.trackedAllocations);
        }
    };

    /** @brief Detached page decode followed by an allocation-free owner swap. */
    class World final : public IStagedRestoreParticipant {
        struct State final : ICanonicalRestorePreparedState {
            Bytes bytes;
        } staged_;

        StagedRestoreParticipantRequirement requirement_;
        std::shared_ptr<const IImmutableCanonicalPayload> pin_;
        Bytes &active_;

    public:
        World(StagedRestoreParticipantRequirement requirement, std::shared_ptr<const IImmutableCanonicalPayload> pin, Bytes &active)
            : requirement_(std::move(requirement)), pin_(std::move(pin)), active_(active) {}

        const StagedRestoreParticipantRequirement &Requirement() const noexcept override {
            return requirement_;
        }

        Result<void> Decode(const StagedRestoreContext &) override {
            staged_.bytes.reserve(pin_->ByteLength());
            for (std::size_t page = 0; page < pin_->SegmentCount(); ++page) {
                const auto bytes = pin_->Segment(page);
                staged_.bytes.insert(staged_.bytes.end(), bytes.begin(), bytes.end());
            }
            return Result<void>::Success();
        }

        Result<void> Validate(const StagedRestoreContext &) override {
            if (staged_.bytes.size() != pin_->ByteLength())
                throw std::runtime_error("incomplete page decode");
            return Result<void>::Success();
        }

        Result<void> Instantiate(const StagedRestoreContext &) override {
            return Result<void>::Success();
        }

        const ICanonicalRestorePreparedState *PreparedState() const noexcept override {
            return &staged_;
        }

        Result<void> ApplyState(const ICanonicalRestoreDependencyLookup &) override {
            return Result<void>::Success();
        }

        Result<void> FixupReferences(const ICanonicalRestoreDependencyLookup &) override {
            return Result<void>::Success();
        }

        void PublishPrepared() noexcept override {
            active_.swap(staged_.bytes);
        }

        void RollbackPrepared() noexcept override {
            staged_.bytes.clear();
        }
    };

    class Binding final : public ICanonicalStateAdapter {
        Result<CanonicalCaptureDisposition> Capture(const CanonicalCaptureContext &, ICanonicalCaptureSink &) const override {
            return Result<CanonicalCaptureDisposition>::Success(CanonicalCaptureDisposition::Omitted);
        }
    };

    struct Budgets {
        std::uint64_t capture = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t activation = std::numeric_limits<std::uint64_t>::max();
    };

    /** @brief Compare a complete byte copy with the exact-generation pin used by the world snapshot adapter. */
    bool Run(std::size_t pages, Budgets limits) {
        const auto size = pages * PageBytes;
        Bytes fixture(size);
        std::vector<SaveWorldPage> changes;
        for (std::size_t page = 0; page < pages; ++page) {
            auto bytes = std::span(fixture).subspan(page * PageBytes, PageBytes);
            std::ranges::fill(bytes, static_cast<std::byte>(page % 251));
            changes.push_back({page, bytes});
        }
        auto snapshot = Require(SaveWorldSnapshot::Create({pages, size, 3 * size, 1}));
        Require(snapshot.Publish({{1}, 1, 1}, changes));
        SaveIdentityDetail::Bytes id{};
        id.back() = 1;
        const auto owner = Require(SaveParticipantId::Parse("benchmark.world"));
        const auto version = Require(ParticipantSchemaVersion::Create(1));
        CanonicalStateParticipantRegistry registry;
        Require(registry.Register({.participant = owner,
                                   .schemaVersion = version,
                                   .scope = SaveParticipantScope::RuntimeScene,
                                   .roles = SaveParticipantRole::Restore,
                                   .required = true,
                                   .limits = {.maximumPayloadBytes = size, .maximumRecordCount = 1, .maximumNestingDepth = 1},
                                   .ownedRecords = {Require(SaveRecordId::FromBytes(id))}},
                                  std::make_shared<Binding>()));
        const auto participants = Require(registry.Snapshot());
        const RuntimeSaveCaptureProvenance source{Require(CapturedStateId::FromBytes(id)), {1}, 1, 1, participants.Generation()};
        Cost copy, capture, prepare, activation;
        for (std::size_t iteration = 1; iteration <= Samples; ++iteration) {
            Bytes baseline;
            copy.Measure([&] {
                baseline = fixture;
            });
            std::shared_ptr<const IImmutableCanonicalPayload> pin;
            capture.Measure([&] {
                pin = Require(snapshot.Pin(source));
            });
            Bytes active;
            std::vector<std::unique_ptr<IStagedRestoreParticipant>> staged;
            staged.push_back(std::make_unique<World>(StagedRestoreParticipantRequirement{owner, version}, std::move(pin), active));
            auto operation =
                Require(CreateSaveOperation({.operation = iteration, .kind = SaveOperationKind::Load, .maximumCompletionCallbacks = 1}));
            auto transaction = Require(StagedRestoreTransaction::Create({.operation = iteration,
                                                                         .registryGeneration = participants.Generation(),
                                                                         .sessionGeneration = 1,
                                                                         .sceneIncarnation = 1,
                                                                         .maximumParticipants = 1},
                                                                        std::move(operation), participants, std::move(staged)));
            prepare.Measure([&] {
                Require(transaction.Prepare());
            });
            activation.Measure([&] {
                Require(transaction.Activate({participants.Generation(), 1, 1}));
            });
            if (active != baseline)
                throw std::runtime_error("activated world differs from the original");
        }
        std::cout << "platform=" << SAVE_BENCH_PLATFORM << " config=" << SAVE_BENCH_CONFIG << " samples=" << Samples << " bytes=" << size
                  << " copy_peak_ns=" << copy.peakNs << " capture_peak_ns=" << capture.peakNs
                  << " capture_allocations=" << capture.peakAllocations << " prepare_peak_ns=" << prepare.peakNs
                  << " activation_peak_ns=" << activation.peakNs << " activation_allocations=" << activation.peakAllocations << '\n';
        if (copy.peakAllocations == 0)
            throw std::runtime_error("allocation probe did not observe the reference copy");
        const bool captureOk = capture.peakNs <= limits.capture && capture.peakAllocations <= 1;
        const bool activationOk = activation.peakNs <= limits.activation && activation.peakAllocations == 0;
        if (!captureOk)
            std::cerr << "capture budget exceeded\n";
        if (!activationOk)
            std::cerr << "activation budget exceeded\n";
        return captureOk && activationOk;
    }
}  // namespace

int main(int argc, char **argv) {
    Budgets budgets;
    for (int i = 1; i < argc; ++i) {
        std::string_view argument(argv[i]);
        constexpr std::string_view capture = "--max-capture-ns=";
        constexpr std::string_view activation = "--max-activation-ns=";
        const bool isCapture = argument.starts_with(capture);
        if (!isCapture && !argument.starts_with(activation))
            return 2;
        argument.remove_prefix((isCapture ? capture : activation).size());
        const auto end = argument.data() + argument.size();
        const auto parsed = std::from_chars(argument.data(), end, isCapture ? budgets.capture : budgets.activation);
        if (parsed.ec != std::errc{} || parsed.ptr != end)
            return 2;
    }
    try {
        bool ok = true;
        for (auto pages : {1U, 256U, 4096U})
            ok = Run(pages, budgets) && ok;
        return ok ? 0 : 1;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
