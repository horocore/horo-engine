#pragma once

/** @file PhysicsWorld.h
 * @brief Explicit canonical/null Physics runtime ownership and detached world
 * lifecycle.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Physics/PhysicsBodyDescriptor.h"
#include "Horo/Physics/PhysicsCapabilities.h"
#include "Horo/Physics/PhysicsConstraintDescriptor.h"
#include "Horo/Physics/PhysicsDebugSnapshot.h"
#include "Horo/Physics/PhysicsDiagnostics.h"
#include "Horo/Physics/PhysicsIdentity.h"
#include "Horo/Physics/PhysicsQuery.h"
#include "Horo/Physics/PhysicsQueryEventCapability.h"
#include "Horo/Physics/PhysicsShapeDescriptor.h"
#include "Horo/Physics/PhysicsStateSnapshot.h"
#include "Horo/Physics/PhysicsTickPipeline.h"
#include "Horo/Physics/PhysicsWorldSettings.h"
#include "Horo/Physics/PhysicsWorldSimulationBinding.h"
#include "Horo/Physics/SurfaceMaterial.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Horo {
    class JobSystem;
}

namespace Horo::Character::Detail {
    class CharacterSceneFixedAccess;
    struct CharacterPushFrame;
    class CharacterScenePlacement;
}  // namespace Horo::Character::Detail

namespace Horo::Physics {
    class PhysicsSceneActivationParticipant;

    /** @brief Signed hinge coordinate speed in radians per second and symmetric motor torque cap in newton metres. */
    struct PhysicsHingeVelocityDrive final {
        float targetRadiansPerSecond{};
        float maximumTorqueNewtonMeters{};
    };

    /** @brief Signed slider coordinate speed in metres per second and symmetric motor force cap in newtons. */
    struct PhysicsSliderVelocityDrive final {
        float targetMetersPerSecond{};
        float maximumForceNewtons{};
    };

    /** @brief Runtime velocity control in the same signed coordinate as ReadSceneJointState. */
    using PhysicsJointVelocityDrive = std::variant<PhysicsHingeVelocityDrive, PhysicsSliderVelocityDrive>;

    /** @brief Owned authored collider projection; native compound path ordinals are
     * never authored identity. */
    struct PhysicsSceneColliderBinding final {
        PhysicsPose localPose;
        std::optional<PhysicsShapeSubresourceId> subshape;
        std::vector<PhysicsQueryMaterial> materials;
        std::optional<PhysicsSurfaceEvidence> surface;
        std::uint64_t collider{}; /**< Stable authored slot within the exact owning
                                     body, not a native child index. */
    };

    /** @brief Explicit scene simulation profile and owned collider metadata
     * resolved against the world's schema.
     * @details The profile selects its one project layer. Missing profiles never
     * substitute the authoring default; all contributors of the initial scene
     * compound require this exact profile.
     */
    struct PhysicsSceneCollisionBinding final {
        CollisionProfileId profile;
        std::vector<PhysicsSceneColliderBinding> colliders;
    };

    namespace Detail {
        class PhysicsStaticTileExecution;
        struct CanonicalRetirementSink;
        class PhysicsWorldStateRestartAccess;
    }  // namespace Detail

    /** @brief Explicit process composition; headless hosts use Canonical when
     * simulation is required. */
    enum class PhysicsRuntimeMode : std::uint8_t {
        Canonical = 0,
        Null = 1
    };

    /** @brief Observable owner lifecycle; Failed is transient and never returned as
     * a usable runtime. */
    enum class PhysicsRuntimeState : std::uint8_t {
        Ready,
        Failed,
        Stopped
    };

    /** @brief World lifecycle including unpublished candidate, active and terminal
     * states. */
    enum class PhysicsWorldState : std::uint8_t {
        Preparing,
        PreparedSolver,
        PreparedNull,
        ActiveSolver,
        ActiveNull,
        Failed,
        Destroyed
    };

    /** @brief Last owner-driven or fatal lifecycle boundary applied to a world. */
    enum class PhysicsWorldLifecycleCause : std::uint8_t {
        None,
        Reset,
        SceneUnload,
        FatalSolverError,
        ProcessShutdown
    };

    class PhysicsWorld;
    class PhysicsSceneBodyPreparation;
    class PhysicsSceneActivationCandidate;
    struct PhysicsWorldContainmentTestAccess;

    /**
     * @brief One immutable analytic child shape bound to a body-local pose while a
     * scene candidate is staged.
     *
     * The handle is borrowed from the receiving unpublished world. The span passed
     * to compound-shape admission remains caller-owned for the duration of the
     * call; no native pointer or storage is retained.
     */
    struct PhysicsSceneShapeInstance final {
        ShapeHandle shape;
        PhysicsPose localPose;
    };

    /** @brief Initial moving-body activity; static bodies always remain static. */
    enum class PhysicsInitialBodyActivity : std::uint8_t {
        Awake,
        Sleeping
    };

    /** @brief Copied owner-thread scene-body counts; query fixtures are excluded.
     */
    struct PhysicsActivationObservation final {
        PhysicsWorldId world;         /**< Exact world generation observed; no lifetime is retained. */
        std::uint32_t staticBodies{}; /**< Bodies outside the solver activation/sleep
                                         lifecycle. */
        std::uint32_t awakeMovingBodies{};
        std::uint32_t sleepingMovingBodies{};
        std::optional<std::uint32_t> islands; /**< Absent: island observations are unsupported, never an
                                                 available zero. */
    };

    /** @brief Complete body request for scene activation, including the uniform
     * sensor policy admitted by the native body. */
    struct PhysicsSceneBodyDescriptor final {
        PhysicsBodyDescriptor body;
        bool sensor{};
        PhysicsInitialBodyActivity initialActivity{PhysicsInitialBodyActivity::Awake};
        /**< Moving bodies start awake by default. Sleeping requires zero velocities
         * and world sleeping enabled. */
        std::uint64_t sceneEntity{};                           /**< Stable authored scene object identity, or
                                                                  zero for direct world admission. */
        std::optional<PhysicsSceneCollisionBinding> collision; /**< Absent bindings stay closed; positive CCD requires one. */
    };

    /** @brief One collider shape owned by a detached group; compounds reference
     * earlier shape entries only. */
    struct PhysicsSceneGroupShape final {
        struct Child final {
            std::uint32_t shape{}; /**< Earlier entry in the same group, never a native handle. */
            PhysicsPose localPose;
        };

        std::variant<PhysicsShapeDescriptor, std::vector<Child>> geometry;
    };

    /** @brief Detached body policy with a group-local shape reference resolved
     * during preparation. */
    struct PhysicsSceneGroupBody final {
        PhysicsSceneBodyDescriptor descriptor;
        std::uint32_t shape{}; /**< Entry in the group's shape array;
                                  descriptor.body.shape is replaced. */
    };

    /** @brief Owner-lane detached native body group, cancelled automatically if
     * never published.
     * @details Destruction, validation and publication stay on the Physics owner
     * lane, between joined fixed steps. World shutdown invalidates retained
     * preparations and aborts their native storage before deleting the solver.
     * Reserved handles are not active body bindings until publication.
     */
    class PhysicsSceneBodyPreparation final {
        friend class Detail::PhysicsStaticTileExecution;
        struct Impl;

    public:
        /** @brief Checked construction authority held only by the owning Physics
         * world. */
        class ConstructionKey final {
            friend class Detail::PhysicsStaticTileExecution;
            friend class PhysicsWorld;
            ConstructionKey() = default;
        };

        /** @brief Constructs checked detached state. @param key Factory authority.
         * @param impl Owned preparation state. */
        PhysicsSceneBodyPreparation(ConstructionKey key, std::unique_ptr<Impl> impl) noexcept;
        ~PhysicsSceneBodyPreparation();
        PhysicsSceneBodyPreparation(const PhysicsSceneBodyPreparation &) = delete;
        PhysicsSceneBodyPreparation &operator=(const PhysicsSceneBodyPreparation &) = delete;
        /** @brief Returns reserved handles in descriptor order; no active-world
         * ownership is transferred. */
        [[nodiscard]] std::span<const BodyHandle> Handles() const noexcept;
        /** @brief Returns reserved group shape identities in input order, unpublished
         * until aggregate commit. */
        [[nodiscard]] std::span<const ShapeHandle> Shapes() const noexcept;
        /** @brief Returns reserved constraint identities in the order successfully
         * prepared. */
        [[nodiscard]] std::span<const ConstraintHandle> Constraints() const noexcept;
        /** @brief Prepares retirement without mutating active native storage.
         * @param bodies Exact resident bodies to retire, including their attached
         * constraints and owned root shapes.
         * @param shapes Exact collider shapes whose Scene owners are being removed.
         * @param constraints Exact constraints whose Scene owners are being removed.
         * @return Success or typed failure; abort preserves every resident resource.
         * @details Call once before PrepareConstraints. Retirement publishes before
         * additions at the same no-fail fence.
         */
        [[nodiscard]] Result<void> PrepareRetirement(std::span<const BodyHandle> bodies, std::span<const ShapeHandle> shapes,
                                                     std::span<const ConstraintHandle> constraints) const;
        /** @brief Returns the complete retirement closure, including constraints
         * attached to retiring bodies. */
        [[nodiscard]] std::span<const ConstraintHandle> RetiredConstraints() const noexcept;
        /** @brief Prepares constraints referencing reserved group bodies or resident
         * world bodies.
         * @param descriptors Complete world-scoped typed anchor/policy requests.
         * @return Success or failure leaving every staged constraint unpublished;
         * destruction rolls back the group.
         * @details Call once, on the owner lane before final validation. No fixed
         * step or public binding observes the private native capacity preparation.
         * Constraint teardown precedes detached body teardown.
         */
        [[nodiscard]] Result<void> PrepareConstraints(std::span<const PhysicsConstraintDescriptor> descriptors) const;
        /** @brief Rechecks exact world, lifecycle and publication revision after
         * every Scene owner has prepared.
         * @return Success or stale/affinity/lifecycle failure before any new body is
         * exposed.
         */
        [[nodiscard]] Result<void> ValidatePublication() const;
        /** @brief Publishes the validated prepared group at Scene's final drained
         * commit fence.
         * @pre ValidatePublication succeeded and no owner state changed since that
         * check.
         * @details No allocation, project callback or failure is permitted at this
         * step.
         */
        void Publish() noexcept;

    private:
        friend class PhysicsWorld;
        std::unique_ptr<Impl> impl_;
    };

    /** @brief One completed input frame in canonical Physics command order, including empty ticks. */
    struct PhysicsResimulationFrame final {
        std::uint64_t tick{};
        std::span<const PhysicsStructuralCommand> commands;
    };

    /** @brief Immutable same-topology history borrowed only during preparation. */
    struct PhysicsResimulationRequest final {
        static constexpr std::uint32_t MaximumTicks = 256;
        std::uint64_t sceneGeneration{};
        Duration fixedDelta{};
        std::uint32_t tickBudget{};
        std::span<const PhysicsResimulationFrame> frames;
    };

    /** @brief Compatibility of the actual bound solver and installed collision configuration. */
    struct PhysicsReplayConfiguration final {
        Sha256Digest build;
        Sha256Digest solver;
        Sha256Digest platform;
        Sha256Digest filters;
        Sha256Digest surfaces;
        PhysicsWorldSettingsIdentity settings;
        PhysicsStateFpControl floatingPoint;

        /** @brief Hashes the complete, fixed-order configuration without native handles or process generations. */
        [[nodiscard]] Sha256Digest Fingerprint() const noexcept;
    };

    /** @brief Owner-thread reconciliation of retained policy against current native
     * body evidence. */
    struct PhysicsBodyReconciliation final {
        PhysicsBodyDescriptor policy;                                /**< Last applied intent; pose and velocities
                                                                        are not live values. */
        PhysicsBodyState state;                                      /**< Current solver pose, velocity and activity. */
        PhysicsMotionType observedMotion{PhysicsMotionType::Static}; /**< Native motion mode translated to Horo. */
        ShapeHandle observedShape;                                   /**< Resident Horo shape matching the native shape
                                                                        object. */
        std::optional<float> observedMassKilograms;                  /**< Native dynamic mass when
                                                                        translation is unlocked. */
        Math::Vec3 observedBoundsExtent;                             /**< Native broadphase AABB full extents in
                                                                        world units. */
        PhysicsDefaultMotionQuality observedMotionQuality{PhysicsDefaultMotionQuality::Discrete}; /**< Native effective linear CCD
                                                                                                     mode. */
    };

    /**
     * @brief Process-composition owner for canonical native registration or
     * explicit Null behavior.
     *
     * A headless/dedicated host selects Canonical when it requires simulation; Null
     * is an explicit Physics-omitted composition and never an automatic fallback.
     * The runtime and all worlds are owner-thread objects. Worlds retain an
     * internal runtime lease so premature runtime destruction closes admission
     * immediately but cannot tear native globals out from under a surviving world.
     * Expected preparation failures roll back; native heap exhaustion is
     * process-fatal because Jolt cannot unwind allocation failure through its
     * no-exception frames.
     */
    class PhysicsRuntime final {
    public:
        /** @brief Starts the selected process Physics composition transactionally.
         * @param mode Canonical solver or explicit Null/omitted behavior.
         * @param solverJobs Optional injected scheduler that must outlive this
         * runtime and all retained worlds.
         * @return Ready runtime or a typed error after complete partial-startup
         * rollback.
         * @pre Calls are serialized by the process composition root; no foreign Jolt
         * owner is active.
         */
        [[nodiscard]] static Result<std::unique_ptr<PhysicsRuntime>> Create(PhysicsRuntimeMode mode, JobSystem *solverJobs = nullptr);
        /** @brief Closes runtime admission; surviving world leases retain required
         * native globals until retirement. */
        ~PhysicsRuntime();
        PhysicsRuntime(const PhysicsRuntime &) = delete;
        PhysicsRuntime &operator=(const PhysicsRuntime &) = delete;

        /** @brief Creates an unpublished isolated world candidate from one validated
         * snapshot.
         * @param settings Immutable settings copied into the candidate.
         * @param simulation Captured immutable project schema and generation,
         * retained by the candidate; absent means closed filters.
         * @return Prepared candidate or a typed error after releasing every acquired
         * world resource.
         * @post No public world identity, body handle, event or command admission is
         * published.
         */
        [[nodiscard]] Result<std::unique_ptr<PhysicsWorld>> PrepareWorld(const PhysicsWorldSettings &settings,
                                                                         const PhysicsWorldSimulationBinding &simulation = {});

        /** @brief Binds immutable actual build/platform artifacts before creating any
         * world.
         * @param binding Real process artifact/code ownership. @return Success or
         * typed affinity/state/invalid identity error.
         * @details One-time cold operation. Missing binding leaves state
         * capture/restore unavailable; it grants no determinism tier.
         */
        [[nodiscard]] Result<void> BindStateSnapshotBuild(const PhysicsStateBuildBinding &binding, const PhysicsStateRuntimeBudget &budget);

        /** @brief Closes runtime admission and returns its existing strong owner for
         * observable bounded retirement.
         * @return No-allocation owner handle or typed affinity failure. Keep it until
         * actual Drained when captures outlive worlds.
         */
        [[nodiscard]] Result<PhysicsRuntimeRetirement> BeginRetirement();

        /** @brief Closes candidate admission and releases native registration after
         * all retained worlds retire; safe repeatedly. */
        void Shutdown() noexcept;
        /** @brief Returns the selected explicit composition. @return Canonical or
         * Null. */
        [[nodiscard]] PhysicsRuntimeMode Mode() const noexcept;
        /** @brief Returns the current owner lifecycle state. @return Ready or Stopped
         * for a successfully created runtime. */
        [[nodiscard]] PhysicsRuntimeState State() const noexcept;
        /** @brief Reports composition availability without inferring it from
         * GUI/headless state.
         * @return Omitted for Null, Available for ready Canonical, Unavailable after
         * Canonical shutdown.
         */
        [[nodiscard]] PhysicsAvailability Availability() const noexcept;
        /** @brief Reports current implemented support; Null reports every known
         * feature Unsupported.
         * @param capability Known Horo feature to inspect.
         * @return WorldCreation, rigid bodies, body mutation, immutable analytic
         * shapes, constraints and immediate queries are available only while
         * Canonical is ready; snapshot, origin-rebasing and other future features
         * remain unsupported.
         */
        [[nodiscard]] PhysicsCapabilitySupport Capability(PhysicsCapability capability) const noexcept;

        /** @brief Issues one never-reused process-runtime world identity for explicit
         * host activation.
         * @return Fresh non-zero identity or typed affinity, unavailable or
         * exhaustion failure.
         * @pre Called on the runtime owner thread before publishing a world
         * candidate.
         * @details Consumes the identity even when later candidate preparation fails.
         */
        [[nodiscard]] Result<PhysicsWorldId> IssueWorldIdentity();

    private:
        friend class PhysicsWorld;
        friend class PhysicsSceneActivationParticipant;
        friend class PhysicsStateRestoreCandidate;
        friend class PhysicsRuntimeRetirement;
        friend struct Detail::PhysicsWorldSnapshotState;
        struct Impl;

        /** @brief Retains the successfully prepared process owner. @param impl Owned
         * shared runtime state. */
        explicit PhysicsRuntime(std::shared_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

        std::shared_ptr<Impl> impl_;
    };

    /** @brief One isolated prepared or active world; owns native state and an
     * immutable settings snapshot. */
    class PhysicsWorld final {
    public:
        /** @brief Releases per-world resources before the retained process-runtime
         * lease. */
        ~PhysicsWorld();
        PhysicsWorld(const PhysicsWorld &) = delete;
        PhysicsWorld &operator=(const PhysicsWorld &) = delete;

        /** @brief Binds the host-issued identity and opens this candidate's
         * lifecycle.
         * @param identity Non-zero process-unique world generation assigned at
         * aggregate activation.
         * @return Success or a typed affinity/state/invalid/duplicate-active identity
         * error; successful binding allocates nothing.
         * @post A successful candidate becomes ActiveSolver or ActiveNull exactly
         * once. The host remains responsible for never reusing a historical
         * process-local generation.
         */
        [[nodiscard]] Result<void> Activate(PhysicsWorldId identity);
        /** @brief Retires active state and rebuilds the unpublished candidate from
         * its immutable settings.
         * @return Success in PreparedSolver/PreparedNull, or a typed
         * affinity/state/reinitialization error.
         * @post A successful reset clears identity, commands, publication and
         * statistics and requires a new Activate call. Calling Reset again while
         * already prepared is a no-op.
         */
        [[nodiscard]] Result<void> Reset();
        /** @brief Closes scene admission and releases all per-world resources on the
         * owner thread.
         * @return Success after complete retirement, including repeated scene-unload
         * calls, or a typed affinity error.
         */
        [[nodiscard]] Result<void> UnloadScene();
        /** @brief Closes admission for process teardown and releases all per-world
         * resources; safe repeatedly. */
        void Shutdown() noexcept;
        /** @brief Reads lifecycle state. @return Current prepared, active or
         * destroyed state. */
        [[nodiscard]] PhysicsWorldState State() const noexcept;
        /** @brief Reads the retained process-local generation. @return Bound
         * identity, or invalid before activation. */
        [[nodiscard]] PhysicsWorldId Identity() const noexcept;
        /** @brief Reads immutable world policy. @return Borrowed snapshot valid for
         * this object's lifetime, including after shutdown. */
        [[nodiscard]] const PhysicsWorldSettings &Settings() const noexcept;
        /** @brief Borrow the exact immutable semantic policy retained by this world,
         * including after shutdown. */
        [[nodiscard]] const PhysicsSurfaceWorldBinding &SurfaceBinding() const noexcept;
        /** @brief Return this world's admitted catalogue/default/mapping policy
         * identity without live project lookup. */
        [[nodiscard]] const Sha256Digest &SurfaceFingerprint() const noexcept;

        /** @brief Cold prepares complete bounded immutable snapshot slots and real
         * resident identity bindings.
         * @param configuration Explicit content/slot/byte policy. @return Actual
         * retained payload bytes or typed failure.
         * @details Owner thread after joined ticks; failed replacement preserves the
         * prior configured storage and all captures.
         */
        [[nodiscard]] Result<std::size_t> ConfigureStateSnapshots(const PhysicsStateCaptureConfiguration &configuration);
        /** @brief Captures one complete published tick into an unleased cold slot
         * without heap growth.
         * @return Immutable Physics-owned state or typed
         * busy/capacity/affinity/lifecycle failure.
         * @details Requires no pending commands, query batch, native body preparation
         * or solver work.
         */
        [[nodiscard]] Result<PhysicsStateSnapshotLease> CaptureState() const;
        /** @brief Fully validates canonical state bytes into an unleased slot without
         * touching live native state.
         * @param bytes Complete shared Physics wire format. @return Immutable
         * admitted values or original typed failure.
         */
        [[nodiscard]] Result<PhysicsStateSnapshotLease> DecodeStateSnapshot(std::span<const std::byte> bytes) const;
        /** @brief Prepares one full private native/Horo restore transaction; failure
         * preserves the complete live world.
         * @param snapshot Physics-owned immutable values. @param cancellation
         * Retained cooperative admission gate.
         * @return Unpublished candidate, never a second world identity.
         */
        [[nodiscard]] Result<PhysicsStateRestoreCandidate> PrepareStateRestore(PhysicsStateSnapshotLease snapshot,
                                                                               const CancellationToken &cancellation = {});

        /** @brief Rewinds an unpublished solver and replays bounded velocity and wake commands using normal fixed ticks.
         * @param snapshot Exact retained-topology checkpoint preceding the first frame.
         * @param request Contiguous history with explicit scene generation, configured quantum and nonzero tick budget.
         * @param cancellation Checked before replay, between frames and at the final publication fence.
         * @return One restore candidate for the last completed frame or a typed error with no intermediate publication.
         * @pre Joined owner thread with configured state capture. Inputs remain immutable until return.
         * @post The live world is unchanged until the caller validates and publishes the candidate.
         */
        [[nodiscard]] Result<PhysicsStateRestoreCandidate> PrepareStateResimulation(PhysicsStateSnapshotLease snapshot,
                                                                                    const PhysicsResimulationRequest &request,
                                                                                    const CancellationToken &cancellation = {});

        /** @brief Reads the most recent explicit lifecycle cause. @return None before
         * the first reset, failure or retirement. */
        [[nodiscard]] PhysicsWorldLifecycleCause LifecycleCause() const noexcept;
        /** @brief Reads the first terminal failure through teardown until explicit
         * reset. @return Typed terminal error, if any. */
        [[nodiscard]] const std::optional<Error> &LastFailure() const noexcept;
        /** @brief Reads the latest bounded input-boundary or solver diagnostic
         * retained by this world.
         * @return Owned inert evidence, or empty before a solver finding and after
         * reset/non-fatal retirement.
         * @note A diagnostic is evidence only. LastFailure and State remain
         * control-flow authority.
         */
        [[nodiscard]] const std::optional<PhysicsDiagnosticRecord> &LastDiagnostic() const noexcept;
        /** @brief Defers one structural intent to its semantic fixed-tick safe point.
         * @param command Owned command envelope copied into bounded world storage.
         * @return Admission status, or a typed malformed/state/affinity error.
         * Rejected work remains caller-owned. Destruction may consume the reserved
         * final slot; if completely full it returns DestructionRetryRequired and is
         * never silently dropped. Commands carry their exact future tick and are
         * canonically sorted at that tick; admission or worker completion order has
         * no semantic authority. A Change/Body command may own a PhysicsBodyMutation.
         * It is validated against the resident body on admission between ticks,
         * applied before the native step, and revalidated at that safe point. A
         * Change/World command may instead own complete effective CCD policy; it
         * retains exact world identity, wakes/reconciles affected CCD bodies and does
         * not mutate initial settings.
         */
        [[nodiscard]] Result<PhysicsCommandAdmission> QueueStructuralCommand(const PhysicsStructuralCommand &command);
        /** @brief Reads the last applied policy for a resident scene body on the
         * owner thread.
         * @param body Exact current world-scoped body handle.
         * @return Owned descriptor reflecting completed body mutations, or a typed
         * lifecycle/handle error. The pose and velocities in this policy are creation
         * intent, not a live solver-state snapshot.
         */
        [[nodiscard]] Result<PhysicsBodyDescriptor> ReadSceneBodyPolicy(BodyHandle body) const;
        /** @brief Reconciles one exact resident body against owner-thread native
         * solver state.
         * @param body Exact current world-scoped body handle.
         * @return Owned policy and observed state, or a typed lifecycle, handle or
         * native-consistency error.
         * @pre Owner thread, active canonical world, outside a fixed step. This is
         * not a cross-thread snapshot.
         */
        [[nodiscard]] Result<PhysicsBodyReconciliation> ReadSceneBodyReconciliation(BodyHandle body) const;

        /** @brief Maximum number of poses staged on the owner stack for one atomic read. */
        static constexpr std::size_t MaximumDynamicBodyReadback = 128;

        /**
         * @brief Copies one complete set of solver-authoritative body states after a fixed tick.
         * @param expected Completed tick and publication revision from PublishedTick() on this world.
         * @param bodies One to MaximumDynamicBodyReadback distinct resident dynamic handles in caller order.
         * @param output Caller storage for at least bodies.size() states. The unused tail is untouched.
         * @return Success, or a typed lifecycle, affinity, capacity, stale publication, handle or authority error.
         * @pre Owner thread after a joined tick, before any body topology edit or pending scene preparation.
         * @post Failure leaves output unchanged. Successful copies outlive the world and retain no native storage.
         * @details Static and kinematic poses remain host-authoritative. The caller owns scene and skeleton
         * binding, joint mapping and blend policy. This read neither transfers authority nor writes Animation storage.
         */
        [[nodiscard]] Result<void> ReadDynamicBodyStates(const PhysicsPublishedTick &expected, std::span<const BodyHandle> bodies,
                                                         std::span<PhysicsBodyState> output) const;

        /**
         * @brief Copies current scene-body activation counts without exposing solver
         * islands or retaining resources.
         * @return Owned world identity and counts, or a typed
         * lifecycle/affinity/capability/native-consistency error.
         * @pre Owner thread, active canonical world, outside a fixed step. Counts
         * reflect current state, not a tick snapshot.
         * @post No activity changes. Island membership, stable island IDs and island
         * counts are unsupported. Work is bounded by resident scene bodies and
         * performs no successful-path allocation.
         */
        [[nodiscard]] Result<PhysicsActivationObservation> ReadSceneActivation() const;

        /** @brief Copy effective CCD policy independently of immutable initial
         * settings.
         * @return Current policy/revision or typed affinity, lifecycle or
         * absent-solver failure.
         * @pre Owner thread between joined fixed ticks; no native state is borrowed.
         * @post A retained copy is inert after later commands, reset or shutdown.
         */
        [[nodiscard]] Result<PhysicsContinuousCollisionObservation> ReadContinuousCollision() const;

        /**
         * @brief Admits one explicit analytic query fixture on the owner thread.
         * @param fixture Complete geometry, pose and stable query-filter evidence.
         * @return Generation-safe body and shape identities, or a typed admission
         * error.
         * @pre Active canonical world, outside a fixed-step execution.
         * @post The returned identities remain valid until DestroyQueryFixture,
         * reset, unload or shutdown.
         */
        [[nodiscard]] Result<PhysicsQueryFixture> CreateQueryFixture(const PhysicsQueryFixtureDescriptor &fixture) const;
        /**
         * @brief Retires one exact query fixture on the owner thread.
         * @param fixture Body and shape identities returned by CreateQueryFixture.
         * @return Success or a typed malformed, foreign-world, stale or lifecycle
         * error.
         */
        [[nodiscard]] Result<void> DestroyQueryFixture(const PhysicsQueryFixture &fixture) const;
        /**
         * @brief Stages one validated analytic shape in the active scene candidate.
         * @param descriptor Scale-free analytic geometry in canonical SI units.
         * @return World-scoped shape identity or a typed validation/capacity/native
         * error.
         * @pre Active canonical world, owner-thread scene preparation, and no
         * fixed-step execution.
         * @post The shape is private to this world generation and is destroyed by
         * reset, unload or shutdown.
         */
        [[nodiscard]] Result<ShapeHandle> CreateSceneShape(const PhysicsShapeDescriptor &descriptor) const;
        /**
         * @brief Stages one immutable compound shape from already admitted child
         * shapes.
         * @param instances Caller-owned child shape identities and body-local poses.
         * @return World-scoped compound shape identity or a typed
         * validation/capacity/native error.
         * @pre Every child belongs to this active world generation and the span
         * remains valid for the call.
         * @post No identity escapes until the enclosing scene activation candidate
         * succeeds.
         */
        [[nodiscard]] Result<ShapeHandle> CreateSceneCompoundShape(std::span<const PhysicsSceneShapeInstance> instances) const;
        /**
         * @brief Stages one native body against an already admitted scene shape.
         * @param descriptor Body policy, initial pose, shape identity and sensor
         * policy.
         * @return World-scoped body identity or a typed validation/capacity/native
         * error.
         * @pre Active canonical world, owner-thread scene preparation, and no
         * fixed-step execution.
         * @post Partial native state remains owned by this world and is released on
         * any later activation failure.
         */
        [[nodiscard]] Result<BodyHandle> CreateSceneBody(const PhysicsSceneBodyDescriptor &descriptor) const;
        /** @brief Prepares up to 256 real native bodies without adding them to the
         * active solver.
         * @param descriptors Complete descriptors referencing this world's already
         * admitted immutable shapes.
         * @return Detached owner-lane preparation or typed rejection preserving
         * resident bodies and query publication.
         * @details Only one unpublished group is admitted per world. Stepping and
         * direct body admission remain closed until publication or rollback. Scene
         * owns final catalog/cancellation fencing.
         */
        [[nodiscard]] Result<std::unique_ptr<PhysicsSceneBodyPreparation>> PrepareSceneBodies(
            std::span<const PhysicsSceneBodyDescriptor> descriptors) const;
        /** @brief Prepares owned analytic/compound shapes and native bodies as one
         * rollback-safe group.
         * @param shapes Ordered shape DAG, bounded to 1024 entries; compounds
         * reference earlier entries.
         * @param bodies Up to 256 body policies referencing those shapes.
         * @return Detached preparation owning all new shapes/bodies or a typed error
         * refunding native capacity.
         * @details Rollback does not rewind handle identities. Preparation never
         * removes resident resources. Empty shape/body spans support constraint-only
         * or retirement-only transactions; PrepareRetirement explicitly stages any
         * resident removal for the enclosing aggregate publication fence.
         */
        [[nodiscard]] Result<std::unique_ptr<PhysicsSceneBodyPreparation>> PrepareSceneGroup(
            std::span<const PhysicsSceneGroupShape> shapes, std::span<const PhysicsSceneGroupBody> bodies) const;
        /**
         * @brief Creates one runtime constraint after its
         * body endpoints are resident.
         * @param descriptor World-scoped body anchors and typed constraint policy.
         * @return World-scoped constraint identity or a typed
         * validation/capacity/native error.
         * @pre Active canonical world, owner-thread scene preparation, and every body
         * endpoint is resident.
         * @post Constraint ownership remains private to this world until aggregate
         * publication.
         */
        [[nodiscard]] Result<ConstraintHandle> CreateSceneConstraint(const PhysicsConstraintDescriptor &descriptor) const;
        /**
         * @brief Removes one exact resident joint before retiring either endpoint
         * body.
         * @param constraint Generation-scoped identity returned by
         * CreateSceneConstraint.
         * @return Success or typed affinity, lifecycle, foreign-world or stale-handle
         * error.
         * @pre Active canonical world on its owner thread, outside a fixed tick.
         * @post Native solver ownership and collision policy are removed; repeated
         * destruction is stale.
         */
        [[nodiscard]] Result<void> DestroySceneConstraint(ConstraintHandle constraint) const;
        /**
         * @brief Reads the current signed coordinate of one resident hinge or slider
         * joint.
         * @param constraint Exact generation-scoped joint identity.
         * @return Angle in radians or displacement in meters; typed lifecycle,
         * affinity, stale-handle or OperationUnsupported error for a fixed/distance
         * joint.
         * @pre Active canonical world on its owner thread, outside a fixed tick. This
         * copy retains no joint lease.
         */
        [[nodiscard]] Result<PhysicsJointState> ReadSceneJointState(ConstraintHandle constraint) const;

        /**
         * @brief Sets or disables a persistent velocity drive on an exact resident hinge or slider.
         * @param constraint World-scoped joint handle. @param drive Matching target and positive effort cap, or empty to disable.
         * @return Success or a typed lifecycle, identity, descriptor, unsupported joint or snapshot profile error.
         * @pre Owner thread between joined ticks with no pending scene group.
         * @details Targets obey the canonical angular or linear speed bound. Caps obey the corresponding torque or force bound.
         * A zero target brakes. Changes wake dynamic endpoints. Existing joint limits remain active. Rejection preserves the drive.
         */
        [[nodiscard]] Result<void> ConfigureJointVelocityDrive(ConstraintHandle constraint, std::optional<PhysicsJointVelocityDrive> drive);

        /** @brief Maximum simultaneous monitored fixed joints and worst-case events in a world. */
        static constexpr std::size_t MaximumBreakableJoints = 256;

        /** @brief Arms, replaces or clears an owner-lane runtime fixed-joint break policy between joined steps.
         * @param constraint Exact resident fixed joint. @param limits Positive force and/or torque thresholds, or empty to disarm.
         * @return Success, or a typed lifecycle, identity, descriptor, capacity or unsupported-profile failure.
         * @details A reaction strictly above either limit emits one event and retires the joint after solving.
         * State-bound worlds cannot encode runtime break policies. Arming reserves the full bounded event storage.
         */
        [[nodiscard]] Result<void> ConfigureJointBreak(ConstraintHandle constraint, std::optional<PhysicsJointBreakLimits> limits);

        /** @brief Copies the most recent joined tick's break batch in ascending handle order, without consuming it.
         * @param expected Current PublishedTick() on this world. @param output Caller storage for the complete batch.
         * @return Number written or typed stale-publication, lifecycle, affinity or capacity error. Failure writes nothing.
         */
        [[nodiscard]] Result<std::size_t> ReadJointBreakEvents(const PhysicsPublishedTick &expected,
                                                               std::span<PhysicsJointBreakEvent> output) const;
        /**
         * @brief Executes one immediate query against the current owner-thread
         * broadphase.
         * @param descriptor Exact world/scene query request.
         * @param hits Caller-owned bounded hit storage; no world or native lifetime
         * is retained.
         * @return Bounded result metadata, including explicit caller-storage
         * truncation.
         * @pre Active canonical world, outside a fixed-step execution, and
         * owner-thread affinity.
         */
        [[nodiscard]] Result<PhysicsQueryResult> Query(const PhysicsQueryDescriptor &descriptor, std::span<PhysicsQueryHit> hits) const;
        /** @brief Issues one revocable access identity for an active canonical world.
         * @return Independent capability state or typed unavailable, lifecycle,
         * affinity or capacity error.
         * @note The caller chooses who receives this capability; Physics applies no
         * module policy.
         */
        [[nodiscard]] Result<PhysicsQueryEventCapability> IssueQueryEventCapability();
        /** @brief Issues the same Physics capability with an additional host-owned
         * revocation fence.
         * @param revocation Token revoked before client/module/scene teardown;
         * Physics applies no permission policy.
         * @return Exact world capability, or a typed revoked, unavailable, affinity
         * or capacity error.
         * @note Retained copies observe cancellation before borrowing the world. The
         * token retains no world.
         */
        [[nodiscard]] Result<PhysicsQueryEventCapability> IssueQueryEventCapability(const CancellationToken &revocation);
        /** @brief Revokes every copy of one issued capability before its client or
         * world retires.
         * @param capability Capability issued by this exact world.
         * @return Success, or a typed foreign/stale identity or owner-thread error.
         */
        [[nodiscard]] Result<void> RevokeQueryEventCapability(const PhysicsQueryEventCapability &capability) const;
        /** @brief Executes at most one admitted query batch at an explicit
         * owner-thread safe point.
         * @return Success, or a typed affinity or lifecycle error. Per-batch failures
         * publish to its handle.
         * @pre Outside fixed-tick execution. No solver state is accessed from another
         * thread.
         */
        [[nodiscard]] Result<void> ProcessQueryBatch();
        /** @brief Executes one exact host-issued fixed tick and publishes its results
         * atomically.
         * @param input One-based next tick, exact immutable world delta and optional
         * synchronous observer.
         * @return Success or typed
         * affinity/lifecycle/sequence/delta/job/native-capacity error without partial
         * publication.
         * @pre Active canonical world on its owner thread; reentrant stepping is
         * rejected. Every admitted solver job is joined before native integration or
         * publication. A child failure makes the world Failed exactly once; deadline
         * expiry triggers cooperative cancellation and drains all accepted work.
         */
        [[nodiscard]] Result<void> AdvanceFixedTick(const PhysicsFixedTickInput &input);
        /** @brief Reads one coherent copy of the last atomically completed tick
         * marker from any thread.
         * @return Zero revision before the first completed tick.
         * @pre The caller keeps this PhysicsWorld alive for the complete call; the
         * snapshot lock does not extend object lifetime.
         */
        [[nodiscard]] PhysicsPublishedTick PublishedTick() const noexcept;
        /**
         * @brief Copies optional backend-neutral debug evidence for the current
         * completed tick.
         * @param budget Explicit bounded category filters and payload limits.
         * @return Independent immutable snapshot or a typed affinity, lifecycle,
         * stale, or malformed error.
         * @pre Active canonical world, owner thread, after successful
         * AdvanceFixedTick and before the next tick or mutation. Physics projects
         * only currently observable categories.
         * @post No world or native storage is retained by the returned snapshot.
         */
        [[nodiscard]] Result<std::shared_ptr<const PhysicsDebugSnapshot>> CaptureDebugSnapshot(const PhysicsDebugBudget &budget) const;
        /** @brief Reads the exact verified solver identity and current installed collision data for replay.
         * @return Configuration or a typed affinity, capability or floating-point mismatch failure.
         * @pre Active canonical world at a quiescent owner-thread boundary.
         */
        [[nodiscard]] Result<PhysicsReplayConfiguration> ReadReplayConfiguration() const;
        /** @brief Reads allocation-free cumulative pipeline metrics. @return
         * Owner-thread value snapshot. */
        [[nodiscard]] PhysicsTickStatistics TickStatistics() const noexcept;

    private:
        friend struct PhysicsWorldContainmentTestAccess;
        friend class Detail::PhysicsStaticTileExecution;
        friend class Character::Detail::CharacterSceneFixedAccess;

        /** @brief Runs the ordinary joined step with optional preflighted Character input on the owner lane. */
        [[nodiscard]] Result<void> AdvanceInternal(const PhysicsFixedTickInput &input, const Character::Detail::CharacterPushFrame *push);

        friend class Character::Detail::CharacterScenePlacement;
        friend class PhysicsSceneActivationCandidate;
        friend class PhysicsSceneBodyPreparation;
        friend class PhysicsRuntime;
        friend class PhysicsQueryEventCapability;
        friend class PhysicsStateRestoreCandidate;
        friend class PhysicsRuntimeRetirement;
        friend struct Detail::PhysicsWorldSnapshotState;
        struct Impl;
        friend struct Detail::CanonicalRetirementSink;
        friend class Detail::PhysicsWorldStateRestartAccess;

        /** @brief Borrowed typed owner-thread receiver; Physics never owns or deletes
         * the target. */
        class QuarantineSink {
        public:
            /** @brief Retires one authored body and its collider bindings after native
             * removal. */
            virtual void Retire(BodyHandle body) noexcept = 0;
            /** @brief Retires one authored constraint binding after native removal. */
            virtual void Retire(ConstraintHandle constraint) noexcept = 0;

        protected:
            QuarantineSink() = default;
            QuarantineSink(const QuarantineSink &) = delete;
            QuarantineSink &operator=(const QuarantineSink &) = delete;
            ~QuarantineSink() = default;
        };

        /** @brief Checks the owner lane and fixed-step fence independently of world state, including shutdown after failure. */
        [[nodiscard]] bool IsIdleOnOwnerThread() const noexcept;

        /** @brief Binds aggregate scene tables to native quarantine retirement on the
         * owner thread. */
        void SetQuarantineSink(QuarantineSink &sink) const noexcept;
        /** @brief Injects deterministic corruption through the private native test
         * seam. */
        [[nodiscard]] bool InjectNonFiniteBodyForTesting(BodyHandle body, float value, std::uint8_t component,
                                                         bool postStep) const noexcept;
        /** @brief Takes one prepared world's ownership. @param impl Owned isolated
         * world state. */
        explicit PhysicsWorld(std::unique_ptr<Impl> impl) noexcept;
        std::unique_ptr<Impl> impl_;
    };
}  // namespace Horo::Physics
