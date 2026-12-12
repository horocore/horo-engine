#include "Horo/Audio/AudioMiddlewareVoiceBudget.h"

#include <algorithm>

namespace Horo::Audio {
    namespace {
        using Status = AudioMiddlewareVoiceStatus;
        using Phase = AudioMiddlewareVoicePhase;
        using Action = AudioVoiceAdmissionAction;
        using Reason = AudioVoiceAdmissionReason;
        using Decision = AudioMiddlewareVoiceDecision;

        /** @brief Require a fixed supported model and bounded adapter lane. */
        bool Valid(const AudioMiddlewareVoiceLimits &limits) noexcept {
            return limits.runtime.IsValid() && limits.model <= AudioMiddlewareModel::BackendReplacement &&
                   limits.instances && limits.instances <= MaximumMiddlewareInstances &&
                   limits.physical <= MaximumAudioVoiceSlots && limits.virtualVoices <= MaximumAudioVoiceSlots;
        }

        /** @brief Each slot is unique inside the immutable runtime and cannot wrap on retirement. */
        bool ValidInstance(const AudioMiddlewareVoiceLimits &limits, const AudioEventInstanceId instance) noexcept {
            return instance.IsValid() && instance.owner == limits.runtime && instance.slot <= limits.instances;
        }

        /** @brief Keep the existing ranking, constraint, cooldown and protected-victim policy authoritative. */
        Decision Evaluate(const AudioVoiceAdmissionRequest &request) {
            const auto result = EvaluateAudioVoiceAdmission(request);
            if (!result.HasValue())
                return {};
            const auto &decision = result.Value();
            if (decision.action == Action::Reject)
                return {Status::Rejected, decision};
            if (decision.action == Action::Replace)
                return {Status::StopRequired, decision};
            return {Status::NativeEligible, decision};
        }

        /** @brief Reject rather than subtract more tokens than remain in this budget. */
        Decision Exhausted(const Reason reason) noexcept {
            return {Status::Rejected, {Action::Reject, reason, {}}};
        }

        /** @brief Charge every child beyond the proxy. The normal admission evaluator charges the proxy itself. */
        Decision EvaluateEvent(AudioVoiceAdmissionRequest request, const AudioEventVoiceCost &cost) {
            const auto used = std::ranges::count(request.voices, true, &AudioVoiceAdmissionCandidate::physical);
            if (used > request.maximumPhysicalVoices)
                return Exhausted(Reason::OverCapacity);
            const bool shortfall = cost.physical > request.maximumPhysicalVoices - used;
            if (shortfall && request.mode == AudioConcurrencyMode::Virtualize) {
                if (!cost.supportsVirtualStart)
                    return Exhausted(Reason::PhysicalCapacity);
                if (cost.virtualVoices > request.maximumVirtualVoices)
                    return Exhausted(Reason::VirtualCapacity);
                request.maximumPhysicalVoices = static_cast<std::uint32_t>(used);
                request.maximumVirtualVoices -= cost.virtualVoices - 1;
            } else {
                if (cost.physical > request.maximumPhysicalVoices)
                    return Exhausted(Reason::PhysicalCapacity);
                if (cost.virtualVoices > request.maximumVirtualVoices)
                    return Exhausted(Reason::VirtualCapacity);
                request.maximumPhysicalVoices -= cost.physical - 1;
                request.maximumVirtualVoices -= cost.virtualVoices;
            }
            return Evaluate(request);
        }

        /** @brief Require a canonical zero-count release or a live observation with a legal phase. */
        bool ValidReport(const AudioMiddlewareVoiceReport &report) noexcept {
            if (!report.sequence || report.phase > Phase::Retired || report.priority > MaximumAudioPriority)
                return false;
            if (report.phase == Phase::Rejected || report.phase == Phase::Retired)
                return !report.physical && !report.virtualVoices;
            return report.phase != Phase::Virtualized || (!report.physical && report.virtualVoices);
        }

        /** @brief The adapter may reject an unaccepted post or retain tails until final retirement. */
        bool ValidTransition(const Phase previous, const AudioMiddlewareVoiceReport &report) noexcept {
            if (report.phase == Phase::Retired)
                return !report.physical && !report.virtualVoices;
            if (previous == Phase::Stolen || previous == Phase::Tail)
                return report.phase == Phase::Tail;
            return report.phase == Phase::Playing || report.phase == Phase::Virtualized ||
                   report.phase == Phase::Tail || report.phase == Phase::Stolen;
        }
    }  // namespace

    /** @copydoc AudioMiddlewareVoiceBudget::Usage */
    AudioMiddlewareVoiceUsage AudioMiddlewareVoiceBudget::Usage() const noexcept {
        AudioMiddlewareVoiceUsage usage;
        for (const auto &entry : entries_) {
            if (!entry.live)
                continue;
            ++usage.active;
            usage.reservedPhysical += entry.cost.physical;
            usage.reservedVirtual += entry.cost.virtualVoices;
            usage.reportedPhysical += entry.last.physical;
            usage.reportedVirtual += entry.last.virtualVoices;
            usage.blocked = usage.blocked || entry.violation;
        }
        return usage;
    }

    /** @copydoc AudioMiddlewareVoiceBudget::Project */
    AudioMiddlewareVoiceStatus AudioMiddlewareVoiceBudget::Project(AudioVoiceAdmissionRequest &request) const noexcept {
        if (!Valid(limits_) || request.runtime != limits_.runtime || request.maximumPhysicalVoices != limits_.physical ||
            request.maximumVirtualVoices != limits_.virtualVoices || request.voices.size() > MaximumAudioVoiceSlots)
            return Status::Invalid;
        if (Usage().blocked)
            return Status::BudgetViolation;
        if (limits_.model == AudioMiddlewareModel::BackendReplacement)
            return Status::Replacement;
        for (const auto &entry : entries_) {
            if (!entry.live)
                continue;
            const auto &cost = entry.cost;
            const auto proxy = std::ranges::find_if(request.voices, [&](const auto &v) { return v.snapshot.voice == cost.proxy; });
            if (proxy == request.voices.end() || proxy->priority != cost.priority)
                return Status::ProjectionMismatch;
            const bool virtualToken = !proxy->physical && !IsTerminalAudioVoiceState(proxy->snapshot.state);
            if ((proxy->physical && !cost.physical) || (virtualToken && (!cost.virtualVoices || entry.last.physical)))
                return Status::ProjectionMismatch;
            request.maximumPhysicalVoices -= cost.physical - static_cast<unsigned>(proxy->physical);
            request.maximumVirtualVoices -= cost.virtualVoices - static_cast<unsigned>(virtualToken);
        }
        return Status::NativeEligible;
    }

    /** @copydoc AudioMiddlewareVoiceBudget::EvaluateNative */
    AudioMiddlewareVoiceDecision AudioMiddlewareVoiceBudget::EvaluateNative(const AudioVoiceAdmissionRequest &request) const {
        auto adjusted = request;
        if (const auto status = Project(adjusted); status != Status::NativeEligible)
            return {status};
        return Evaluate(adjusted);
    }

    /** @copydoc AudioMiddlewareVoiceBudget::Reserve */
    AudioMiddlewareVoiceDecision AudioMiddlewareVoiceBudget::Reserve(const AudioVoiceAdmissionRequest &request,
                                                                     const AudioEventVoiceCost &cost) {
        auto adjusted = request;
        if (const auto status = Project(adjusted); status != Status::NativeEligible)
            return {status};
        if (!ValidInstance(limits_, cost.instance) || !cost.proxy.IsValid() || cost.proxy.owner != limits_.runtime ||
            cost.proxy.slot > MaximumAudioVoiceSlots || cost.priority > MaximumAudioPriority || !cost.physical ||
            cost.physical > MaximumAudioVoiceSlots || cost.virtualVoices > MaximumAudioVoiceSlots ||
            (cost.supportsVirtualStart && !cost.virtualVoices))
            return {};
        auto &entry = entries_[cost.instance.slot - 1];
        if (cost.instance.generation <= entry.cost.instance.generation)
            return {Status::Stale};
        if (entry.live || std::ranges::any_of(request.voices, [&](const auto &v) { return v.snapshot.voice.slot == cost.proxy.slot; }))
            return {Status::Occupied};
        auto decision = EvaluateEvent(adjusted, cost);
        if (decision.status != Status::NativeEligible)
            return decision;
        entry = {.cost = cost, .live = true};
        if (decision.admission.action == Action::AdmitVirtual) {
            entry.cost.physical = 0;
            decision.status = Status::ReservedVirtual;
        } else {
            decision.status = Status::Reserved;
        }
        return decision;
    }

    /** @copydoc AudioMiddlewareVoiceBudget::Reconcile */
    AudioMiddlewareVoiceStatus AudioMiddlewareVoiceBudget::Reconcile(const AudioMiddlewareVoiceReport &report) noexcept {
        if (!Valid(limits_) || !ValidInstance(limits_, report.instance) || !ValidReport(report))
            return Status::Invalid;
        auto &entry = entries_[report.instance.slot - 1];
        if (!entry.live)
            return OpenReplacement(entry, report);
        return Update(entry, report);
    }

    /** @copydoc AudioMiddlewareVoiceBudget::OpenReplacement */
    AudioMiddlewareVoiceStatus AudioMiddlewareVoiceBudget::OpenReplacement(Entry &entry,
                                                                           const AudioMiddlewareVoiceReport &report) noexcept {
        if (limits_.model != AudioMiddlewareModel::BackendReplacement || report.instance.generation <= entry.cost.instance.generation)
            return Status::Stale;
        if (report.phase != Phase::Admitted && report.phase != Phase::Rejected)
            return Status::Invalid;
        if (report.phase == Phase::Admitted && Usage().blocked)
            return Status::BudgetViolation;
        entry = {.cost = {report.instance, {}, report.priority}, .live = true};
        return Update(entry, report);
    }

    /** @copydoc AudioMiddlewareVoiceBudget::Update */
    AudioMiddlewareVoiceStatus AudioMiddlewareVoiceBudget::Update(Entry &entry, const AudioMiddlewareVoiceReport &report) noexcept {
        if (entry.cost.instance != report.instance || report.sequence <= entry.last.sequence)
            return Status::Stale;
        if (report.priority != entry.cost.priority)
            return Status::ProjectionMismatch;
        if (entry.last.sequence) {
            if (!ValidTransition(entry.last.phase, report))
                return Status::Invalid;
        } else if (report.phase != Phase::Admitted && report.phase != Phase::Rejected)
            return Status::Invalid;
        if (report.phase == Phase::Rejected || report.phase == Phase::Retired) {
            entry.live = false;
            return Status::Released;
        }
        const bool replacement = limits_.model == AudioMiddlewareModel::BackendReplacement;
        const auto usage = Usage();
        const auto physical = replacement ? limits_.physical - (usage.reportedPhysical - entry.last.physical) : entry.cost.physical;
        const auto virtualVoices = replacement ? limits_.virtualVoices - (usage.reportedVirtual - entry.last.virtualVoices)
                                               : entry.cost.virtualVoices;
        if (entry.violation || report.physical > physical || report.virtualVoices > virtualVoices) {
            entry.violation = true;
            entry.last.sequence = report.sequence;
            return Status::BudgetViolation;
        }
        entry.last = report;
        return Status::Reported;
    }
}  // namespace Horo::Audio
