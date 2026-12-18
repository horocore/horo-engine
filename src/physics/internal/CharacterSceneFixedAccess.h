#pragma once

/** @file CharacterSceneFixedAccess.h
 * @brief Non-installed Character fixed-tick transaction for the Scene owner.
 */
#include "CharacterBodyPush.h"
#include "Horo/Physics/CharacterWorld.h"

#include <utility>
#include <vector>

namespace Horo::Character {
    struct CharacterStateSource;
    struct CanonicalCharacterStateV1;
}  // namespace Horo::Character

namespace Horo::Character::Detail {
    /** @brief Matches one attempt within the exact borrowed Character owner. */
    struct CharacterSceneTickAttempt final {
        std::uint64_t tick{};    /**< Next local simulation tick of this Character world. */
        std::uint64_t attempt{}; /**< Attempt from the owning scheduler, including retries. */

        [[nodiscard]] constexpr auto operator<=>(const CharacterSceneTickAttempt &) const noexcept = default;
    };

    /** @brief Animation intent for one exact scene-bound controller. */
    struct CharacterSceneRootMotion final {
        CharacterControllerHandle controller;
        CharacterRootMotionIntent intent;
    };

    /** @brief Host-owned, same-generation movement history. Storage is reserved before the first tick. */
    class CharacterMovementJournal final {
        friend class CharacterSceneFixedAccess;

        struct Frame final {
            CharacterWorldDescriptor owner;
            std::uint64_t tick{};
            Duration delta;
            std::size_t offset{};
            std::size_t count{};
        };

        CharacterMovementJournal(std::uint32_t frames, std::uint32_t commands) : frameLimit_(frames), commandLimit_(commands) {
            frames_.reserve(frames);
            commands_.resize(commands);
        }

        /** @brief Exact authored spawn recipe for the optional fixed-view replay profile. */
        struct Spawn final {
            CharacterControllerHandle source;
            CharacterControllerDescriptor descriptor;
            Math::Vec3 position;
            Math::Quaternion heading;
        };

        CharacterWorldDescriptor initial_;
        std::vector<Spawn> roster_;
        const std::uint32_t frameLimit_;
        const std::uint32_t commandLimit_;
        std::vector<Frame> frames_;
        std::vector<CharacterMovementRequest> commands_;

    public:
        CharacterMovementJournal(const CharacterMovementJournal &) = delete;
        CharacterMovementJournal &operator=(const CharacterMovementJournal &) = delete;

        /** @brief Number of complete frames, including explicit empty ticks. */
        [[nodiscard]] std::size_t Size() const noexcept {
            return frames_.size();
        }
    };

    /** @brief Detached replay observations keyed to the original roster. No state installation authority. */
    struct CharacterReplayEndpoint final {
        CharacterControllerHandle source;
        Math::Vec3 position;
        Math::Quaternion heading;
        Math::Vec3 velocity;
        CharacterStance stance{};
        bool grounded{};
    };

    /** @brief Scene-authored ordering key bound to one exact controller generation for this attempt. */
    struct CharacterPeerBinding final {
        std::uint64_t stableId{};
        CharacterControllerHandle controller;
    };

    /** @brief Synchronous input from the paired Scene Physics owner. */
    struct CharacterSceneFixedInput final {
        Duration delta;
        CharacterPhysicsQueryContext query;
        std::span<const Physics::PhysicsKinematicTargetCommand> platformTargets;
        std::span<const CharacterSceneRootMotion>
            rootMotion;                                   /**< Strictly sorted by controller, with one entry per receiving controller. */
        std::optional<CharacterTeleportRequest> teleport; /**< Exclusive placement for one controller in this attempt. */
        CancellationToken teleportLifetime;               /**< A revoked source cannot publish its staged placement. */
        bool skipUnavailableTeleport{};              /**< Keep the tick when placement is obstructed or another motion source owns it. */
        const CharacterMovementJournal *history{};   /**< When present, replaces live movement input for this attempt only. */
        std::span<const CharacterPeerBinding> peers; /**< Optional full roster for the planar peer profile, including stationary members. */
    };

    /** @brief Immutable, process-local continuation with private generation and producer fences. */
    class CharacterCheckpoint;
    struct CharacterRestoreInput;

    /** @brief Maps source handles to a fresh generation in ascending source slot order. */
    struct RestoredCharacterWorld final {
        std::unique_ptr<CharacterWorld> world;
        std::vector<std::pair<CharacterControllerHandle, CharacterControllerHandle>> controllers;
    };

    /** @brief Splits the existing command solver from its publication for scheduler-owned composition. */
    class CharacterSceneFixedAccess final {
    public:
        /** @brief Project only committed controllers into a fresh portable cut, without retaining local replay state.
         * @param world Active Character owner. @param physics Paired idle solver.
         * @param roster Full stable mapping. @param output Empty bounded destination with the expected header.
         * @return Success or typed owner, support or roster failure. Discard the destination on failure.
         */
        [[nodiscard]] static Result<void> ProjectPortable(CharacterWorld &world, Physics::PhysicsWorld &physics,
                                                          std::span<const CharacterStateSource> roster, CanonicalCharacterStateV1 &output);

        /** @brief Rebuild the complete Character population after Physics staging and before aggregate publication.
         * @param candidate Private prepared world with the complete newly created roster, consumed on every path.
         * @param physics Paired reconstructed Physics owner. @param input Exact record and verified destination bindings.
         * @return Detached prepared world to activate at the aggregate fence, or no candidate.
         */
        [[nodiscard]] static Result<std::unique_ptr<CharacterWorld>> PreparePortableRestore(std::unique_ptr<CharacterWorld> candidate,
                                                                                            Physics::PhysicsWorld &physics,
                                                                                            const CharacterRestoreInput &input);

        /** @brief Capture the complete resident roster and queued movement at a fixed Physics publication.
         * @param world Active, spawned Character owner at a committed tick.
         * @param physics Paired idle solver. The caller must fence both owners during capture.
         * @param lifetime Cancellation sampled before retention.
         * @return Immutable continuation within the history budget, or a typed rejection.
         */
        [[nodiscard]] static Result<std::shared_ptr<const CharacterCheckpoint>> CaptureCheckpoint(CharacterWorld &world,
                                                                                                  Physics::PhysicsWorld &physics,
                                                                                                  const CancellationToken &lifetime = {});

        /** @brief Rebuild a detached candidate against the same live Physics publication.
         * @param source Original owner, still active with the same roster.
         * @param physics Exact solver from capture.
         * @param checkpoint Complete in-process state. Retired command sources remain revoked.
         * @param lifetime Cancellation sampled before returning ownership.
         * @return All remapped controllers and the private world, or an error without altering either live owner.
         */
        [[nodiscard]] static Result<RestoredCharacterWorld> RestoreCheckpoint(const CharacterWorld &source, Physics::PhysicsWorld &physics,
                                                                              const CharacterCheckpoint &checkpoint,
                                                                              const CancellationToken &lifetime = {});

        /** @brief Applies the Character portion of a joined origin shift with no tick or query in flight.
         * @param world Active world with every controller spawned.
         * @param expected Exact pre-shift owner, origin, filter and Physics publication.
         * @param publication Exact completed Character tick before the host's exclusive safe point.
         * @param delta New origin minus old origin in meters, shared with the paired Physics participant.
         * @param origin New origin generation.
         * @param revision New paired Physics snapshot revision for subsequent queries.
         * @return Success for the complete roster or a typed rejection before any mutation.
         * @pre The host fences readers and producers and supplies a matching translated Physics view.
         */
        [[nodiscard]] static Result<void> Rebase(CharacterWorld &world, CharacterWorldDescriptor expected,
                                                 CharacterPublishedTick publication, Math::Vec3 delta, std::uint64_t origin,
                                                 std::uint64_t revision);

        /** @brief Continue a retained checkpoint through a bounded prefix of movement-only frames.
         * @param source Active original owner at or beyond the requested tick.
         * @param physics Unchanged solver publication used at capture.
         * @param checkpoint Complete in-process capture with an empty input queue.
         * @param history Continuous movement journal beginning on the next tick.
         * @param through Last included absolute tick.
         * @param lifetime Checked between commands and at the final ownership transfer.
         * @return Detached continuation or a typed rejection without changing either source owner.
         */
        [[nodiscard]] static Result<RestoredCharacterWorld> ReplayFromCheckpoint(
            const CharacterWorld &source, Physics::PhysicsWorld &physics, const CharacterCheckpoint &checkpoint,
            const CharacterMovementJournal &history, std::uint64_t through, const CancellationToken &lifetime = {});

        /** @brief Reserve a movement journal with a replayable authored spawn recipe on a fixed Physics view.
         * @param world Active, fully spawned owner before tick one.
         * @param frames Maximum recorded ticks. @param commands Total retained commands.
         * @return Journal including the original roster, or a typed lifecycle, profile or budget rejection.
         */
        [[nodiscard]] static Result<std::unique_ptr<CharacterMovementJournal>> PrepareSpawnReplay(const CharacterWorld &world,
                                                                                                  std::uint32_t frames,
                                                                                                  std::uint32_t commands);

        /** @brief Rerun a recorded prefix from authored spawn without changing either owner.
         * @param world Live source. @param physics Unchanged paired query publication.
         * @param history Complete movement frames beginning at tick one.
         * @param through Last included tick. @param lifetime Checked between spawn and tick operations.
         * @return All terminal observations in source slot order or a typed error with no partial output.
         */
        [[nodiscard]] static Result<std::vector<CharacterReplayEndpoint>> ReplayFromSpawn(const CharacterWorld &world,
                                                                                          Physics::PhysicsWorld &physics,
                                                                                          const CharacterMovementJournal &history,
                                                                                          std::uint64_t through,
                                                                                          const CancellationToken &lifetime = {});

        /** @brief Reserves a finite coordinator-owned journal within the world's command capacity.
         * @param world Active owner. @param frames Maximum ticks. @param commands Total movement records.
         * @return Empty journal or a typed capacity or lifecycle failure.
         */
        [[nodiscard]] static Result<std::unique_ptr<CharacterMovementJournal>> PrepareJournal(const CharacterWorld &world,
                                                                                              std::uint32_t frames, std::uint32_t commands);

        /** @brief Copies one complete host-provided movement frame before staging it.
         * @param world Exact active owner. @param history Destination retained by the coordinator.
         * @param tick Next local tick. @param delta Fixed quantum. @param commands All sequences, including replacements.
         * @return Success or a typed error without advancing the journal or modifying the world.
         */
        [[nodiscard]] static Result<void> Record(const CharacterWorld &world, CharacterMovementJournal &history, std::uint64_t tick,
                                                 Duration delta, std::span<const CharacterMovementRequest> commands);

        /** @brief Freezes the exact queue and resolves movement without publishing. The world owns one live candidate.
         * @param world Exact paired Character owner. @param attempt The scheduler's current attempt for the local tick.
         * @param input Fixed quantum and paired Physics evidence borrowed for this call.
         * @return Success or a typed failure. A failure releases the tick fence and preserves queued intents.
         */
        [[nodiscard]] static Result<void> Stage(CharacterWorld &world, CharacterSceneTickAttempt attempt,
                                                const CharacterSceneFixedInput &input);

        /** @brief Copies one staged root-motion result for Animation's same-attempt feedback.
         * @param world Exact paired owner. @param attempt Current staged attempt. @param controller Exact resident identity.
         * @return Copied feedback, empty if no root motion was solved, or a typed stale/lifecycle error.
         */
        [[nodiscard]] static Result<std::optional<CharacterRootMotionFeedback>> ReadRootMotion(const CharacterWorld &world,
                                                                                               CharacterSceneTickAttempt attempt,
                                                                                               CharacterControllerHandle controller);

        /** @brief Borrows one exact attempt's solved movement on the Character owner lane, or null if it had no result.
         * @pre The borrow ends before Commit, Abort or any other Character owner mutation.
         */
        [[nodiscard]] static Result<const CharacterMovementResult *> ReadMovement(const CharacterWorld &world,
                                                                                  CharacterSceneTickAttempt attempt,
                                                                                  CharacterControllerHandle controller);

        /** @brief Advances the paired Physics world once and publishes this exact attempt with one-way dynamic interaction.
         * @param world Staged owner. @param attempt Exact live attempt. @param physics Paired solver at its captured query revision.
         * @param profile Immutable push limits. @param lifetime Checked at the host commitment fence.
         * @return Success consumes the attempt. Admission failure leaves it staged for abort, with no impulse applied.
         * @pre Exclusive scheduler commitment, without staged platform targets, deferred structural edits or injected solver work.
         */
        [[nodiscard]] static Result<void> CommitOneWayPush(CharacterWorld &world, CharacterSceneTickAttempt attempt,
                                                           Physics::PhysicsWorld &physics, const CharacterPushProfile &profile,
                                                           const CancellationToken &lifetime = {});

        /** @brief Publishes the preflighted candidate after the scheduler commitment fence.
         * @param world Exact active paired owner. @param attempt Current staged attempt. A mismatched caller breaks the commit invariant.
         */
        static void Commit(CharacterWorld &world, CharacterSceneTickAttempt attempt) noexcept;

        /** @brief Releases the exact matching candidate and retains queued intents for retry.
         * @param world Exact paired owner. @param attempt Attempt being aborted. A stale abort leaves the current attempt alone.
         */
        static void Abort(CharacterWorld &world, CharacterSceneTickAttempt attempt) noexcept;
    };
}  // namespace Horo::Character::Detail
