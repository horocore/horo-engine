#include "Horo/Network/ReplicationWorldBudget.h"

#include <algorithm>
#include <array>
#include <new>
#include <numeric>
#include <utility>
#include <vector>

namespace Horo::Network {
    namespace {
        struct Lane final {
            ReplicationWorkDemand ReplicationPeerDemand::*demand;
            std::uint64_t ReplicationWorkLimits::*limit;
        };

        constexpr std::array Lanes{Lane{&ReplicationPeerDemand::interestMicros, &ReplicationWorkLimits::interestMicros},
                                   Lane{&ReplicationPeerDemand::captureMicros, &ReplicationWorkLimits::captureMicros},
                                   Lane{&ReplicationPeerDemand::schedulingMicros, &ReplicationWorkLimits::schedulingMicros},
                                   Lane{&ReplicationPeerDemand::capturedObjects, &ReplicationWorkLimits::capturedObjects}};

        struct Peer final {
            ReplicationPeerDemand demand;
            ReplicationWorkLimits credit;
            ReplicationWorkLimits issued;

            [[nodiscard]] NetworkPeerId Recipient() const noexcept {
                return demand.cut.recipient;
            }
        };

        /** @brief Find the greatest integer equal share, redistributing idle peers' unused portions.
         * All iterations are bounded by the profile ceiling's bit width. Only the current tick is funded.
         */
        std::uint64_t FairLevel(std::span<const Peer> peers, Lane lane, std::uint64_t cap) noexcept {
            std::uint64_t low{};
            auto high = cap;
            while (low < high) {
                const auto level = low + (high - low + 1) / 2;
                std::uint64_t total{};
                for (const auto &peer : peers) {
                    total += std::min(level, (peer.demand.*lane.demand).requested);
                    if (total > cap)
                        break;
                }
                if (total <= cap)
                    low = level;
                else
                    high = level - 1;
            }
            return low;
        }

        /** @brief Accrue capped credit and rotate indivisible residual units through canonical recipient order. */
        NetworkPeerId Fund(std::span<Peer> peers, Lane lane, std::uint64_t cap, std::size_t start) noexcept {
            const auto level = FairLevel(peers, lane, cap);
            auto remaining = cap;
            for (auto &peer : peers) {
                const auto requested = (peer.demand.*lane.demand).requested;
                const auto base = std::min(level, requested);
                remaining -= base;
                auto &credit = peer.credit.*lane.limit;
                credit = std::min({requested, cap, credit + base});
            }
            NetworkPeerId last;
            for (std::size_t offset = 0; remaining && offset < peers.size(); ++offset) {
                auto &peer = peers[(start + offset) % peers.size()];
                if ((peer.demand.*lane.demand).requested <= level)
                    continue;
                auto &credit = peer.credit.*lane.limit;
                credit = std::min(credit + 1, std::min(cap, (peer.demand.*lane.demand).requested));
                last = peer.Recipient();
                --remaining;
            }
            return last;
        }

        /** @brief Highest unpaid credit first. A large indivisible request can wait for credit without overspending this tick. */
        std::uint64_t Issue(std::span<Peer> peers, std::span<std::size_t> order, Lane lane, std::uint64_t cap, NetworkPeerId &cursor) {
            // Resume after the last funded identity. Idle peers and membership changes must not skew indivisible units.
            const auto next = std::ranges::upper_bound(peers, cursor, {}, &Peer::Recipient);
            const auto start = static_cast<std::size_t>(next - peers.begin()) % peers.size();
            cursor = Fund(peers, lane, cap, start);
            std::iota(order.begin(), order.end(), std::size_t{});
            std::ranges::sort(order, [&](std::size_t left, std::size_t right) {
                const auto a = peers[left].credit.*lane.limit;
                const auto b = peers[right].credit.*lane.limit;
                if (a != b)
                    return a > b;
                return (left + peers.size() - start) % peers.size() < (right + peers.size() - start) % peers.size();
            });
            auto remaining = cap;
            for (const auto index : order) {
                auto &peer = peers[index];
                auto &credit = peer.credit.*lane.limit;
                const auto charge = std::min(remaining, credit);
                if (charge < (peer.demand.*lane.demand).minimum)
                    continue;
                if (charge && !cursor.IsValid())
                    cursor = peer.Recipient();
                peer.issued.*lane.limit = charge;
                remaining -= charge;
                credit -= charge;
            }
            return cap - remaining;
        }
    }  // namespace

    /** @brief Two preallocated buffers preserve the last valid cut while validating the next cohort. */
    struct ReplicationWorldBudget::Impl final {
        InterestQuery scope;
        NetworkProjectSettingsFingerprint settings;
        ReplicationWorkLimits caps;
        std::vector<Peer> current;
        std::vector<Peer> scratch;
        std::vector<std::size_t> order;
        std::size_t count{};
        std::array<NetworkPeerId, Lanes.size()> cursors{};

        Impl(const NetworkProjectSettings &policy, InterestQuery world, std::size_t capacity)
            : scope(world), settings(policy.Fingerprint()), current(capacity), scratch(capacity), order(capacity) {
            const auto &profile = policy.Profile();
            caps = {profile.maxGlobalInterestWorkPerTick.value, profile.maxGlobalCaptureWorkPerTick.value,
                    profile.maxGlobalSchedulingWorkPerTick.value, profile.maxCapturedObjectsPerTick.value};
        }

        /** @brief Validate the full cohort before touching published grants, previous credit or rotation. */
        const ErrorCodeDescriptor *Stage(std::span<const ReplicationPeerDemand> demands) {
            if (demands.empty())
                return &NetworkErrors::TransportBudgetInvalid;
            auto expected = scope;
            expected.tick = demands.front().cut.tick;
            if (count && expected.tick <= scope.tick)
                return &NetworkErrors::ReplicationWorldStale;
            auto peers = std::span{scratch}.first(demands.size());
            for (std::size_t i = 0; i < demands.size(); ++i) {
                const auto &demand = demands[i];
                expected.recipient = demand.cut.recipient;
                if (expected != demand.cut || !expected.recipient.IsValid())
                    return &NetworkErrors::ReplicationWorldStale;
                for (const auto lane : Lanes) {
                    const auto work = demand.*lane.demand;
                    if (work.minimum > work.requested || work.minimum > caps.*lane.limit)
                        return &NetworkErrors::TransportBudgetInvalid;
                }
                peers[i] = {demand, {}, {}};
            }
            std::ranges::sort(peers, {}, &Peer::Recipient);
            std::size_t previous{};
            for (std::size_t i = 0; i < peers.size(); ++i) {
                const auto id = peers[i].Recipient();
                if (i && id == peers[i - 1].Recipient())
                    return &NetworkErrors::TransportBudgetInvalid;
                while (previous < count && current[previous].Recipient() < id)
                    ++previous;
                if (previous < count && current[previous].Recipient() == id)
                    peers[i].credit = current[previous].credit;
            }
            return nullptr;
        }
    };

    /** @copydoc ReplicationWorldBudget::Create */
    Result<ReplicationWorldBudget> ReplicationWorldBudget::Create(const NetworkProjectSettings &settings, NetworkSessionGeneration session,
                                                                  ReplicationAuthorityEpoch authority, std::uint64_t generation,
                                                                  std::size_t capacity) {
        using Outcome = Result<ReplicationWorldBudget>;
        if (!session.IsValid() || !authority.IsValid() || !generation || !capacity ||
            capacity > settings.Profile().maxActiveConnections.value)
            return Outcome::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        try {
            const InterestQuery scope{session, authority, {}, generation, 0};
            return Outcome::Success(ReplicationWorldBudget(std::make_unique<Impl>(settings, scope, capacity)));
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(NetworkErrors::TransportBudgetCapacityExceeded));
        }
    }

    ReplicationWorldBudget::ReplicationWorldBudget(std::unique_ptr<Impl> state) noexcept : state_(std::move(state)) {}

    ReplicationWorldBudget::ReplicationWorldBudget(ReplicationWorldBudget &&) noexcept = default;
    ReplicationWorldBudget::~ReplicationWorldBudget() = default;

    /** @copydoc ReplicationWorldBudget::Reserve */
    Result<ReplicationWorkLimits> ReplicationWorldBudget::Reserve(std::span<const ReplicationPeerDemand> demands,
                                                                  std::span<ReplicationWorkShare> output) {
        using Outcome = Result<ReplicationWorkLimits>;
        if (!state_)
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        auto &state = *state_;
        if (demands.size() > state.scratch.size() || demands.size() > output.size())
            return Outcome::Failure(MakeError(NetworkErrors::TransportBudgetCapacityExceeded));
        if (const auto *failure = state.Stage(demands))
            return Outcome::Failure(MakeError(*failure));
        const auto peers = std::span{state.scratch}.first(demands.size());
        ReplicationWorkLimits used;
        for (std::size_t i = 0; i < Lanes.size(); ++i) {
            const auto lane = Lanes[i];
            used.*lane.limit = Issue(peers, std::span{state.order}.first(peers.size()), lane, state.caps.*lane.limit, state.cursors[i]);
        }
        for (std::size_t i = 0; i < peers.size(); ++i) {
            output[i].cut_ = peers[i].demand.cut;
            output[i].limits_ = peers[i].issued;
            output[i].settings_ = state.settings;
        }
        state.count = peers.size();
        state.scope.tick = peers.front().demand.cut.tick;
        state.scratch.swap(state.current);
        return Outcome::Success(used);
    }
}  // namespace Horo::Network
