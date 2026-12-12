#include "AudioMiddlewareBanks.h"

#include <algorithm>
#include <exception>

namespace Horo::Audio::Internal {
    namespace {
        using Status = MiddlewareBankStatus;
        using Role = MiddlewareBankRole;
        using Pins = std::array<std::shared_ptr<const void>, MaximumMiddlewareBanks>;

        /** @brief Require an explicit adapter and target. No vendor or host defaults are inferred. */
        bool ValidProfile(const MiddlewareBankProfile &profile) noexcept {
            return profile.adapter.IsValid() && profile.adapterVersion && profile.sdkVersion && profile.bankFormat &&
                   profile.platform && profile.architecture && profile.licenseClass;
        }

        /** @brief Bound all tables before traversing borrowed manifest records. */
        Status CheckShape(const MiddlewareBankLoad &load) noexcept {
            if (load.banks.empty() || !load.projectRevision || load.manifest == MiddlewareDigest{} ||
                !load.registry.contentGeneration || load.registry.events.empty())
                return Status::Invalid;
            if (load.banks.size() > MaximumMiddlewareBanks || load.registry.events.size() > 64)
                return Status::Capacity;
            if (load.banks.size() != load.leases.size())
                return Status::NotReady;
            if (load.registry.events.size() != load.owners.size())
                return Status::InvalidRegistry;
            return Status::Loaded;
        }

        /** @brief Stable ID lookup on the bounded control path. */
        const CookedMiddlewareBank *Find(const MiddlewareBankLoad &load, const MiddlewareBankId id) noexcept {
            const auto found = std::ranges::find_if(load.banks, [&](const auto &bank) { return bank.identity.id == id; });
            return found == load.banks.end() ? nullptr : &*found;
        }

        /** @brief Check one exact artifact, including the independent approved host evidence. */
        Status CheckBank(const MiddlewareBankLoad &load, const MiddlewareBankProfile &profile, const CookedMiddlewareBank &bank) noexcept {
            const auto &id = bank.identity;
            if (!id.id.IsValid() || Find(load, id.id) != &bank || id.role > Role::StreamedMedia ||
                id.content == MiddlewareDigest{} || !id.residentBytes)
                return Status::Invalid;
            if (id.profile != profile || id.projectRevision != load.projectRevision || id.manifest != load.manifest ||
                (id.language.IsValid() && (id.role == Role::Initialization || id.language != load.language)))
                return Status::Incompatible;
            const auto receipt = std::ranges::find_if(load.leases, [&](const auto &lease) { return lease.identity.id == id.id; });
            if (receipt == load.leases.end() || !receipt->resident || !receipt->resident.use_count())
                return Status::NotReady;
            if (!receipt->approved || receipt->identity != id || receipt->contentGeneration != load.registry.contentGeneration)
                return Status::Incompatible;
            return Status::Loaded;
        }

        /** @brief Require one neutral root and unique dependency edges. Missing IDs and cycles fail during ordering. */
        bool ValidEdges(const MiddlewareBankLoad &load) noexcept {
            std::size_t roots{};
            for (const auto &bank : load.banks) {
                if (bank.identity.role == Role::Initialization)
                    ++roots;
                if ((bank.identity.role == Role::Initialization) != bank.dependencies.empty() ||
                    bank.dependencies.size() >= load.banks.size())
                    return false;
                for (std::size_t index = 0; index < bank.dependencies.size(); ++index) {
                    const auto previous = bank.dependencies.first(index);
                    if (std::ranges::find(previous, bank.dependencies[index]) != previous.end())
                        return false;
                }
            }
            return roots == 1;
        }

        /** @brief Pin dependencies before their consumers. The local array releases replaced leases in reverse order. */
        bool Pin(const MiddlewareBankLoad &load, Pins &pins) noexcept {
            std::array<MiddlewareBankId, MaximumMiddlewareBanks> ready{};
            std::size_t count{};
            while (count < load.banks.size()) {
                const auto before = count;
                for (const auto &bank : load.banks) {
                    const auto available = std::span{ready}.first(count);
                    const auto loaded = [&](const auto id) { return std::ranges::find(available, id) != available.end(); };
                    if (loaded(bank.identity.id) || !std::ranges::all_of(bank.dependencies, loaded))
                        continue;
                    const auto lease = std::ranges::find_if(load.leases, [&](const auto &item) {
                        return item.identity.id == bank.identity.id;
                    });
                    pins[count] = lease->resident;
                    ready[count++] = bank.identity.id;
                }
                if (count == before)
                    return false;
            }
            return true;
        }

        /** @brief Equal table sizes and unique owners ensure exact coverage of the validated bridge registry. */
        bool Covered(const MiddlewareBankLoad &load) noexcept {
            for (const auto &event : load.registry.events) {
                const auto row = std::ranges::find(load.owners, event.event, &MiddlewareEventBank::event);
                if (row == load.owners.end())
                    return false;
                const auto *owner = Find(load, row->bank);
                if (!owner || owner->identity.role != Role::Events)
                    return false;
            }
            return true;
        }

        /** @brief Translate the bridge's transactional publication outcome without changing the active leases. */
        Status Activation(const MiddlewareEventStatus result) noexcept {
            switch (result) {
                case MiddlewareEventStatus::Activated:
                    return Status::Loaded;
                case MiddlewareEventStatus::NotReady:
                    return Status::NotReady;
                case MiddlewareEventStatus::Busy:
                    return Status::Busy;
                case MiddlewareEventStatus::Stale:
                    return Status::Stale;
                default:
                    return Status::InvalidRegistry;
            }
        }
    }  // namespace

    /** @copydoc AudioMiddlewareBanks::AudioMiddlewareBanks */
    AudioMiddlewareBanks::AudioMiddlewareBanks(AudioMiddlewareVoiceBudget &budget, MiddlewareBankAdapter &adapter,
                                               const MiddlewareBankProfile profile, const std::uint64_t maximumBytes) noexcept
        : budget_(budget), adapter_(adapter), bridge_(budget, adapter), profile_(profile), maximumBytes_(maximumBytes) {}

    /** @copydoc AudioMiddlewareBanks::~AudioMiddlewareBanks */
    AudioMiddlewareBanks::~AudioMiddlewareBanks() {
        if (!Idle())
            std::terminate();  // A live adapter may still reference pinned code or media.
    }

    /** @copydoc AudioMiddlewareBanks::Idle */
    bool AudioMiddlewareBanks::Idle() const noexcept {
        return !residentBytes_ || (!budget_.Usage().active && adapter_.Quiescent(generation_));
    }

    /** @copydoc AudioMiddlewareBanks::Load */
    MiddlewareBankStatus AudioMiddlewareBanks::Load(const MiddlewareBankLoad &candidate) noexcept {
        if (!ValidProfile(profile_))
            return Status::Invalid;
        if (const auto result = CheckShape(candidate); result != Status::Loaded)
            return result;
        if (candidate.registry.contentGeneration <= generation_)
            return Status::Stale;
        if (draining_ || !Idle())
            return Status::Busy;
        auto remaining = maximumBytes_ - residentBytes_;
        for (const auto &bank : candidate.banks) {
            if (const auto result = CheckBank(candidate, profile_, bank); result != Status::Loaded)
                return result;
            if (bank.identity.residentBytes > remaining)
                return Status::Capacity;
            remaining -= bank.identity.residentBytes;
        }
        Pins pins;
        if (!ValidEdges(candidate) || !Pin(candidate, pins))
            return Status::MissingDependency;
        if (!Covered(candidate))
            return Status::InvalidRegistry;
        if (const auto status = Activation(bridge_.Activate(candidate.registry)); status != Status::Loaded)
            return status;
        // No fallible work after registry publication. Caller views may expire immediately.
        leases_.swap(pins);
        generation_ = candidate.registry.contentGeneration;
        residentBytes_ = maximumBytes_ - residentBytes_ - remaining;
        return Status::Loaded;
    }

    /** @copydoc AudioMiddlewareBanks::Rebind */
    MiddlewareBankStatus AudioMiddlewareBanks::Rebind(const MiddlewareBridgeConfig &registry) noexcept {
        if (!residentBytes_ || registry.contentGeneration != generation_)
            return Status::Stale;
        if (draining_ || !Idle())
            return Status::Busy;
        return Activation(bridge_.Activate(registry));
    }

    /** @copydoc AudioMiddlewareBanks::Unload */
    MiddlewareBankStatus AudioMiddlewareBanks::Unload(const std::uint64_t generation) noexcept {
        if (generation != generation_)
            return Status::Stale;
        if (!residentBytes_)
            return Status::Unloaded;
        draining_ = true;
        if (!Idle())
            return Status::Busy;
        for (auto it = leases_.rbegin(); it != leases_.rend(); ++it)
            it->reset();
        residentBytes_ = 0;
        draining_ = false;
        return Status::Unloaded;
    }

    /** @copydoc AudioMiddlewareBanks::Submit */
    MiddlewareEventOutcome AudioMiddlewareBanks::Submit(const AudioFrontendFrame &frame, const std::uint64_t now,
                                                         const AudioVoiceAdmissionRequest *admission) {
        const bool retirement = frame.operation == AudioFrontendOperation::Stop || frame.operation == AudioFrontendOperation::Cancel;
        if (!residentBytes_ || (draining_ && !retirement))
            return {.status = MiddlewareEventStatus::NotReady, .requestId = frame.requestId};
        return bridge_.Submit(frame, now, admission);
    }

    /** @copydoc AudioMiddlewareBanks::Observe */
    MiddlewareEventOutcome AudioMiddlewareBanks::Observe(const AudioMiddlewareVoiceReport &report, const std::uint64_t sampleFrame,
                                                         const bool failed) noexcept {
        return bridge_.Observe(report, sampleFrame, failed);
    }
}  // namespace Horo::Audio::Internal
