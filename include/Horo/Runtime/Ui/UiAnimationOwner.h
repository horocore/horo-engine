#pragma once

/** @file UiAnimationOwner.h
 * @brief Sole Runtime UI clock, animation and atomic computed-style/layout owner over a complete cooked generation.
 */
#include "Horo/Runtime/Ui/UiAnimationTracks.h"
#include "Horo/Runtime/Ui/UiHotReload.h"
#include "Horo/Runtime/Ui/UiLayoutInspector.h"
#include "Horo/Runtime/Ui/UiPointerInteraction.h"
#include "Horo/Runtime/Ui/UiVisualAccessibility.h"

namespace Horo::Runtime::Ui {
    class RuntimeUiService;

    namespace Detail {
        class UiAnimationPublisher;
    }

    /** @brief Inert authored style/layout input adopted only after exact retained-tree and registry admission. */
    struct UiAnimationElementDefinition final {
        UiElementId element;
        RuntimeStyleAssetId asset; /**< Optional authored namespace; absent uses the same registered-default/inline/policy cascade. */
        UiStyleClassReference typeClass;
        std::vector<UiStyleClassReference> classes;
        std::vector<UiStyleAssignment> inlineProperties;
        std::vector<UiStyleAssignment> policyProperties;
        UiLayoutStyle layout;
        UiLayoutIntrinsicSource intrinsic;
    };

    /** @brief Durable authored route-to-subtree association; only the actual stack transaction can issue a runtime gate.
     * @details Every track target must descend from the bound actual canvas root. Enter/exit definitions use ScreenTransition
     *          and their corresponding required lifecycle. The finite deadline belongs to this policy, not a caller completion flag.
     */
    struct UiAnimationRouteBinding final {
        UiRouteId route;
        UiElementId root;
        std::optional<UiAnimationId> enter;
        std::optional<UiAnimationId> exit;
        UiDuration maximumWait;
    };

    /** @brief Complete inert bounded canvas animation definition; no handle, source cursor or lifecycle proof is authored. */
    struct UiAnimationCanvasDefinition final {
        UiCanvasId canvas;
        UiStyleContentRevision content;
        UiStylePolicyRevision resolvedPolicy;
        std::vector<UiAnimationElementDefinition> elements;
        std::vector<UiAnimationLayoutBinding> layoutBindings;
        std::vector<UiAnimationDefinition> animations;
        std::vector<UiAnimationRouteBinding> routes;
        std::shared_ptr<const UiLayoutIntrinsicProvider>
            intrinsicProvider; /**< Explicit application-owned provider pin, never ambient discovery. */
    };

    inline constexpr std::uint32_t MaximumUiAnimationAttachments = 8;

    /** @brief Explicit immutable host classifications; extent comes from the ordinary resolved viewport. */
    struct UiAnimationPresentationEvidence final {
        UiPresentationEvidenceRevision revision;
        UiPresentationFormFactor formFactor{UiPresentationFormFactor::Unknown};
        UiPresentationViewRole viewRole{UiPresentationViewRole::Single};
        UiPresentationCapabilities available{UiPresentationCapabilities::None};
        [[nodiscard]] auto operator<=>(const UiAnimationPresentationEvidence &) const noexcept = default;
    };

    /** @brief Actual application viewport facts borrowed for one synchronous UI update; carries no clock or commitment authority. */
    struct UiAnimationViewport final {
        UiLayoutConstraints constraints;
        UiLogicalRect content;
        UiCanvasScaleFactor fontScale;
        UiLayoutIntrinsicRevision intrinsic;
        UiLayoutCanvasRevision canvas;
        UiLayoutPolicyRevision policy;
        std::optional<UiAnimationPresentationEvidence> presentation;
        UiLayoutInlineDirection inlineDirection{UiLayoutInlineDirection::LeftToRight}; /**< Physical placement direction for this view. */
        std::uint32_t minimumControlTargetDips{}; /**< View policy for control geometry; zero leaves legacy layout unchanged. */
        [[nodiscard]] auto operator<=>(const UiAnimationViewport &) const noexcept = default;
    };

    /** @brief Copied local navigation/interaction bounds; semantic focus remains with the existing sole graph. */
    struct UiAnimationFocusGeometry final {
        UiElementHandle element;
        UiLogicalRect bounds;
        bool routeEligible{};
    };

    /** @brief Immutable attachment-local derived geometry; semantic controls/focus/capture remain owned once. */
    struct UiAnimationAttachmentFrame final {
        UiPresentationAttachmentId attachment;
        UiRenderViewId view;
        UiPresentationProfileSelection selection;
        std::optional<UiLayoutSnapshot> layout;
        std::optional<UiLayoutClipSnapshot> clipping;
        std::span<const UiAnimationFocusGeometry> focusGeometry; /**< Copied projected bounds; requires the containing frame lease. */
    };

    /** @brief Borrowed geometry for one view, pinned by the containing animation frame lease. */
    struct UiAnimationViewGeometry final {
        const UiLayoutSnapshot &layout;
        const UiLayoutClipSnapshot *clipping{};
    };

    /** @brief Exact immutable evaluated timeline correlated to one atomic successful UI publication. */
    struct UiAnimationTimelineRecord final {
        UiAnimationTimelineId timeline;
        UiAnimationId animation;
        UiAnimationPlaybackSample playback;
    };

    /** @brief Actual required-route progression, independent from caller-authored animation metadata. */
    enum class UiAnimationRoutePhase : std::uint8_t {
        Waiting,
        Exiting,
        Entering,
        Completed,
        Cancelled,
        Rejected
    };

    /** @brief Copied actual stack operation and child-scope progress from one aggregate publication. */
    struct UiAnimationRouteRecord final {
        UiRouteOperationId operation;
        UiAnimationRoutePhase phase{UiAnimationRoutePhase::Waiting};
        UiRouteInstanceId scope;
        UiElementHandle root;
        UiAnimationCancellation cancellation{UiAnimationCancellation::None};
        std::optional<UiRouteOperationResult> terminal;
    };

    /** @brief Copied immutable actual control source and logical state from one aggregate publication. */
    struct UiAnimationControlRecord final {
        UiElementId element;
        UiActionSource source;
        UiControlState state;
        std::optional<UiAsyncActionSnapshot> asyncAction; /**< Copied operation identity/progress/error; never execution ownership. */
    };

    class UiAnimationOwner;
    class UiFeedbackQueue;

    /** @brief Call-duration production pointer composition; actual tree, controls and capture owners never escape. */
    struct UiAnimationPointerInput final {
        UiRenderViewId view;
        UiPointerInteraction &interaction;
        UiEventDispatcher &dispatcher;
        const UiHitTestSnapshot &hitTesting;
        const UiResolvedScreenCanvas &canvasSpace;
        std::span<const UiPointerSample> samples;
        std::uint64_t milliseconds{};
        std::uint64_t &nextSequence;
        std::span<UiControlDefaultAction> defaults; /**< At least 65 output slots; caller retains an applied prefix on failure. */
        std::uint32_t &writtenDefaults;             /**< Set before return, including an error after earlier admitted defaults. */
        std::optional<UiAccessibleGesture> accessible;
        UiFeedbackQueue *feedback{}; /**< Optional same-presentation semantic sink. Cue admission never changes input outcomes. */
    };

    /** @brief Synchronous pointer admission at the actual canvas owner or its privately owning runtime participant.
     * @details This borrows no mutable tree/control storage and issues no publication capability. The application
     *          selects its existing owner at composition. All calls occur on that owner's thread, outside frame preparation.
     */
    class UiPointerInteractionHost {
    public:
        virtual ~UiPointerInteractionHost() = default;
        /** @brief Routes bounded input through the actual receipt-fenced aggregate.
         * @param input Call-duration input and caller-owned output prefix. @param routeHandler Synchronous application observer.
         * @return Applied prefix or typed lifecycle, lineage, capacity or route failure.
         */
        [[nodiscard]] virtual Result<UiPointerInteractionResult> PumpPointers(const UiAnimationPointerInput &input,
                                                                              UiEventHandler &routeHandler) = 0;
        /** @brief Neutralizes held gestures and their actual aggregate control state without dispatching callbacks.
         * @param interaction Exact owned recognizer. @param nextSequence Shared increasing event sequence.
         * @return Cleanup or typed admission failure; stopped aggregates still clear local contacts.
         */
        [[nodiscard]] virtual Result<void> CancelPointers(UiPointerInteraction &interaction, std::uint64_t &nextSequence) = 0;
        /** @brief Observes actual receipt-fenced input eligibility. @param view Composed view. @return Eligibility. */
        [[nodiscard]] virtual bool InputEligible(UiRenderViewId view) const noexcept = 0;
        /** @brief Checks the complete pointer generation against the actual currently presented aggregate.
         * @param source Exact recognizer owner and presented lineage, borrowed until return.
         * @return Whether the current owner can admit this generation; no input is consumed or state changed.
         */
        [[nodiscard]] virtual bool PointerInputEligible(const UiPointerCaptureContext &source) const noexcept = 0;
    };

    /**
     * @brief Immutable whole-frame pin; extraction and multiple views never advance a clock or emit another terminal outcome.
     * @details The actual owner retains every preallocated frame slot through explicit retirement/drain. Borrowed spans and
     *          snapshots live as long as this lease. A stale lease remains readable but cannot admit new input or publication.
     */
    class UiAnimationFrameLease final {
    public:
        /** @brief Constructs an empty observation pin without allocation. */
        UiAnimationFrameLease() noexcept = default;
        /** @brief Releases this observation pin; the application retains the actual owner until explicit quiescent drain. */
        ~UiAnimationFrameLease();
        /** @brief Copies the exact immutable frame pin without allocation. @param other Retained frame. */
        UiAnimationFrameLease(const UiAnimationFrameLease &) noexcept;
        /** @brief Replaces this observation pin. @param other Retained frame. @return This pin. */
        UiAnimationFrameLease &operator=(const UiAnimationFrameLease &) noexcept;
        /** @brief Transfers the pin and leaves the source empty. @param other Retained frame. */
        UiAnimationFrameLease(UiAnimationFrameLease &&) noexcept;
        /** @brief Transfers the pin and leaves the source empty. @param other Retained frame. @return This pin. */
        UiAnimationFrameLease &operator=(UiAnimationFrameLease &&) noexcept;
        /** @brief Reports whether this pin contains an immutable frame. @return Whether getters are admitted. */
        [[nodiscard]] bool IsValid() const noexcept;
        /** @brief Borrows copied six-domain evidence. @return Immutable clocks. @pre IsValid(). */
        [[nodiscard]] const UiClockSnapshot &Clocks() const noexcept;
        /** @brief Borrows exact computed style for this frame. @return Immutable style snapshot. @pre IsValid(). */
        [[nodiscard]] const UiComputedStyleSnapshot &Styles() const noexcept;
        /** @brief Borrows exact geometry for this frame. @return Immutable layout snapshot. @pre IsValid(). */
        [[nodiscard]] const UiLayoutSnapshot &Layout() const noexcept;
        /** @brief Borrows copied control sources and logical values from this exact publication. @return Immutable records. */
        [[nodiscard]] std::span<const UiAnimationControlRecord> Controls() const noexcept;
        /** @brief Borrows optional clipping and scroll geometry from this exact layout publication. @return Projection or null. */
        [[nodiscard]] const UiLayoutClipSnapshot *Clipping() const noexcept;
        /** @brief Borrows actual primary responsive selection from this committed frame. @return Selection or null for legacy composition.
         */
        [[nodiscard]] const UiPresentationProfileSelection *PresentationSelection() const noexcept;
        /** @brief Borrows secondary attachment geometry sharing the exact primary interaction issuer. @return Immutable derived frames. */
        [[nodiscard]] std::span<const UiAnimationAttachmentFrame> Attachments() const noexcept;
        /** @brief Resolves the geometry of the exact view in this immutable frame.
         * @param view Issued view identity, including its generation.
         * @return Matching primary or attachment geometry, or absence for an invalid or unpublished view.
         * @details The returned geometry must not outlive this lease.
         */
        [[nodiscard]] std::optional<UiAnimationViewGeometry> FindViewGeometry(UiRenderViewId view) const noexcept;
        /** @brief Borrows actual bounded route-stack state copied at this publication. @return Immutable route instances. */
        [[nodiscard]] std::span<const UiRouteInstance> Routes() const noexcept;
        /** @brief Returns the last admitted route operation's exact copied progress, without completion authority. */
        /** @pre IsValid(). */
        [[nodiscard]] const std::optional<UiAnimationRouteRecord> &RouteOperation() const noexcept;
        /** @brief Borrows bounded evaluated timelines. @return Immutable records. @pre IsValid(). */
        [[nodiscard]] std::span<const UiAnimationTimelineRecord> Timelines() const noexcept;
        /** @brief Borrows once-published crossings. @return Immutable events; reading them never emits another event. @pre IsValid(). */
        [[nodiscard]] std::span<const UiAnimationMarkerCrossing> Markers() const noexcept;

    private:
        struct Storage;
        friend class UiAnimationOwner;
        friend class UiRenderExtractor;
        /** @brief Proves exact retained canonical tree issuance without exposing source mutation authority. */
        [[nodiscard]] bool MatchesSourceTree(const UiElementTree &tree) const noexcept;
        explicit UiAnimationFrameLease(std::shared_ptr<const Storage> storage) noexcept;
        std::shared_ptr<const Storage> storage_;
    };

    /** @brief Explicit reload policy; no cursor preservation is inferred from equal authored IDs. */
    enum class UiAnimationReloadPolicy : std::uint8_t {
        Cancel,
        Restart
    };

    /** @brief Borrowed synchronous reload admission; owns no runtime publication authority. */
    struct UiAnimationReloadAdmission final {
        UiAnimationReloadPolicy policy{UiAnimationReloadPolicy::Cancel};
        UiStructuralCommitPoint point;
    };

    /** @brief Complete trusted load-time preparation shared by service and actual host animation composition.
     * @details Move-only owned replacement resources; allocator is borrowed only for the synchronous reload call.
     * Construct with the real source issuer. No native module receives this privileged host preparation. */
    struct UiAnimationReloadPreparation final {
        UiReloadGeneration generation;
        UiElementSlotAllocator &allocator;
        RuntimeStyleRegistry registry;
        UiStyleResolver styles;
        UiAnimationCanvasDefinition definition;
        UiAnimationReloadAdmission admission;
    };

    /** @brief Copied reconciliation and terminal counts from one successful real asset publication. */
    struct UiAnimationReloadResult final {
        UiReloadReconciliation state;
        std::uint32_t cancelledTimelines{};
        std::vector<UiAnimationTimelineRecord> terminal; /**< Load-time copied exactly-once Reload outcomes for closed instances. */
        std::uint32_t restartedTimelines{};
    };

    /**
     * @brief Privately composes the real cooked-generation, style, layout, focus, input and route owners under one publication.
     * @details All methods except immutable lease observation are serialized on the application-owned UI thread. Construction
     *          and explicit drain are load-time operations. Update preparation uses preallocated inactive storage, performs all
     *          fallible work and never changes last-good state. Publication invokes no external callback or I/O, allocates and
     *          frees no frame storage, and advances source cursors only once. No mutable canvas or publisher escapes.
     */
    /** @note Pointer dispatch holds synchronous borrows of this object. Moving or destroying it inside a routed
     *        callback violates the quiescent-lifetime precondition and terminates before invalidating those borrows.
     *        Shutdown remains permitted during callbacks and closes all admission without destroying the borrowed owner.
     */
    class UiAnimationOwner final : public UiPointerInteractionHost {
        struct Storage;

    public:
        /** @brief Move-only exact-source candidate; destruction/Abandon releases its reservation without publication. */
        class Prepared final {
        public:
            ~Prepared();
            Prepared(Prepared &&) noexcept;
            Prepared &operator=(Prepared &&) noexcept;
            Prepared(const Prepared &) = delete;
            Prepared &operator=(const Prepared &) = delete;
            /** @brief Cancels once without consuming source duration or timeline commands. */
            void Abandon() noexcept;

        private:
            friend class UiAnimationOwner;
            Prepared(std::shared_ptr<UiAnimationOwner::Storage> owner, std::uint32_t slot, std::uint64_t sourceRevision) noexcept;
            std::shared_ptr<UiAnimationOwner::Storage> owner_;
            std::uint32_t slot_{};
            std::uint64_t sourceRevision_{};
            bool admitted_{};
        };

        /**
         * @brief Consumes the complete verified closure and its unique actual canvas owners.
         * @param initial Privately prepared cooked generation; initial publication revalidates canonical topology/provenance.
         * @param allocator Same sole allocator that issued its canvas tree; clock/timeline ranges are burned before later validation.
         * @param registry Unique actual immutable style registry.
         * @param styles Unique computed-style owner for the same document/instance/canvas.
         * @param definition Owned inert authored bindings/tracks; all stable IDs bind to actual owners before adoption.
         * @param limits Finite frame/instance/crossing/command limits allocated at construction.
         * @return Complete active owner or typed source, policy, capacity or generation-exhaustion failure.
         * @pre Initial canvas owners admit no external mutation; exactly one active allocator exists for its ownership generation.
         * @post Failed creation does not reuse a burned namespace. No descriptor creates host or route authority.
         */
        [[nodiscard]] static Result<UiAnimationOwner> Create(UiReloadGeneration initial, UiElementSlotAllocator &allocator,
                                                             RuntimeStyleRegistry registry, UiStyleResolver styles,
                                                             UiAnimationCanvasDefinition definition, UiAnimationLimits limits = {});
        /** @brief Attaches derived animation to the exact sole service-owned authored publisher.
         * @param service Explicit host-owned service; shared state is pinned, never the wrapper address.
         * @param instance Exact admitted semantic source. @param allocator Actual source tree issuer.
         * @param registry Owned style schema. @param styles Owned canonical style resolver.
         * @param definition Complete trusted animation policy. @param limits Finite derived inventories.
         * @return Unique derived owner or typed source/thread/identity/capacity failure preserving service admission.
         * @details One exclusive source reservation is retained through reload and retirement. Detach never shuts down
         * or collects the service publisher. The trusted host uses the coordinated service reload overload. */
        [[nodiscard]] static Result<UiAnimationOwner> Create(const RuntimeUiService &service, RuntimeUiInstanceId instance,
                                                             UiElementSlotAllocator &allocator, RuntimeStyleRegistry registry,
                                                             UiStyleResolver styles, UiAnimationCanvasDefinition definition,
                                                             UiAnimationLimits limits = {});
        /** @brief Reconciles a complete replacement through the existing sole asset publisher at a structural safe point.
         * @param replacement Detached verified new cooked closure and actual owners. @param allocator Its actual tree issuer.
         * @param registry New owned style registry. @param styles New unique style resolver. @param definition Inert authored bindings.
         * @param admission Explicit cancellation/restart policy and application structural commit boundary, borrowed until return.
         * @param cancellation Load ancestry.
         * @return Copied real reconciliation or typed failure preserving old publication and cursors.
         * @pre Owner-thread load-time operation outside dispatch and any prepared candidate; no required gate is pending.
         * @post Old raw source/clock/timeline/attachment handles cannot admit commands. Old frames and copied inspection leases stay
         * readable; successful reload clears attachment and inspection admission. Hosts explicitly reattach and configure the
         * new generation, and new input waits for a receipt. Failed/cancelled reload preserves all existing admission.
         */
        [[nodiscard]] Result<UiAnimationReloadResult> Reload(UiReloadGeneration replacement, UiElementSlotAllocator &allocator,
                                                             RuntimeStyleRegistry registry, UiStyleResolver styles,
                                                             UiAnimationCanvasDefinition definition,
                                                             const UiAnimationReloadAdmission &admission,
                                                             const CancellationToken &cancellation = {});
        ~UiAnimationOwner();
        UiAnimationOwner(UiAnimationOwner &&) noexcept;
        UiAnimationOwner &operator=(UiAnimationOwner &&) noexcept;
        UiAnimationOwner(const UiAnimationOwner &) = delete;
        UiAnimationOwner &operator=(const UiAnimationOwner &) = delete;

        /** @brief Starts one admitted nonblocking authored animation at the next cutoff.
         * @param animation Actual registered stable definition.
         * @return Fresh non-reused timeline incarnation or typed admission/capacity failure.
         * @pre Called on the creating owner thread, outside an admitted frame candidate.
         * @note Required route animation starts only through the real route-gate composition. Active overlapping property
         *       tracks reject rather than choosing an implicit winner. Terminal slots may recycle with a strictly fresh generation;
         *       old frame records remain readable and the old raw timeline handle cannot admit commands.
         */
        [[nodiscard]] Result<UiAnimationTimelineId> Start(UiAnimationId animation);
        /** @brief Admits one monotonic immutable accessibility policy before the next derived update.
         * @param policy Flags from the exact same host configuration revision.
         * @return Success, typed malformed/stale/conflicting revision, or owner lifecycle failure. No snapshot changes until publication.
         */
        [[nodiscard]] Result<void> SetVisualAccessibility(const UiVisualPresentationPolicy &policy);
        /** @brief Queues exactly one typed cancellation for a live timeline.
         * @param timeline Actual current owner-issued incarnation.
         * @param reason Explicit terminal cancellation correlation.
         * @return Success or typed stale/lifecycle/command-capacity failure.
         * @pre Called on the creating owner thread, outside an admitted frame candidate. Repeated identical pending cancellation
         *       coalesces without another command; a different pending reason rejects rather than silently replacing correlation.
         */
        [[nodiscard]] Result<void> Cancel(UiAnimationTimelineId timeline, UiAnimationCancellation reason);
        /** @brief Queues real route navigation at the next aggregate cutoff; required motion is issued only by its actual stack
         * reservation.
         * @param request Typed catalog route and optional observed guard.
         * @return Stack-issued operation identity or typed capacity, conflict, source or lifecycle failure.
         * @note No required binding means completion at the next cutoff without an animation wait. Competing navigation is rejected busy.
         */
        [[nodiscard]] Result<UiRouteOperationId> Navigate(const UiRouteOperationRequest &request);
        /** @brief Cancels one exact pending route reservation at the next successful cutoff.
         * @param operation Actual operation returned by Navigate. @param reason Explicit typed cancellation.
         * @return Admission or typed stale/lifecycle/budget failure; a caller cannot publish completion.
         */
        [[nodiscard]] Result<void> CancelNavigation(UiRouteOperationId operation, UiAnimationCancellation reason);

        /** @brief Pins the current immutable complete frame without advancing state.
         * @return Exact frame lease or typed lifecycle/no-publication failure.
         */
        [[nodiscard]] Result<UiAnimationFrameLease> Acquire() const;
        /** @brief Returns the issued primary attachment incarnation. @return Exact current primary or invalid after shutdown. */
        [[nodiscard]] UiPresentationAttachmentId PrimaryAttachment() const noexcept;
        /** @brief Admits an additional view with private derived caches at a load-time owner boundary.
         * @param view Exact independently presented view. @param viewport Resolved local safe content and typed host evidence.
         * @return Fresh attachment, or typed failure without changing existing publication. No semantic owner is cloned.
         */
        [[nodiscard]] Result<UiPresentationAttachmentId> Attach(UiRenderViewId view, UiAnimationViewport viewport);
        /** @brief Coalesces a complete newer attachment viewport/evidence at the next cutoff.
         * @param attachment Exact issued secondary incarnation. @param viewport Complete new local facts.
         * @return Admission or typed lifecycle/stale/foreign/capacity failure preserving prior facts.
         */
        [[nodiscard]] Result<void> UpdateAttachment(UiPresentationAttachmentId attachment, UiAnimationViewport viewport);
        /** @brief Retires one exact secondary incarnation and closes its input fence immediately.
         * @param attachment Issued incarnation. @return Admission or typed stale/lifecycle failure.
         */
        [[nodiscard]] Result<void> Detach(UiPresentationAttachmentId attachment);
        /** @brief Preallocates optional independent copied inspection for one current attachment.
         * @param attachment Issued primary/secondary. @param limits Bounded observer storage. @param enabled Initial capture choice.
         * @return Observer admission; capture failures never change ordinary publication.
         */
        [[nodiscard]] Result<void> ConfigureInspection(UiPresentationAttachmentId attachment, UiLayoutInspectorLimits limits, bool enabled);
        /** @brief Borrows the latest independent copied inspection. @return Empty when never captured/configured. */
        [[nodiscard]] std::optional<UiLayoutInspectionSnapshot> Inspect() const noexcept;
        /** @brief Checks this owner's current actual frame identity.
         * @param frame Retained immutable pin.
         * @return Whether new extraction/input may use that exact publication.
         */
        [[nodiscard]] bool IsCurrent(const UiAnimationFrameLease &frame) const noexcept;
        /** @brief Routes one normalized input only against the successfully presented exact current control source.
         * @param view Actual composed view. @param input Copied normalized edge.
         * @return Actual control transition or typed stale/lifecycle/budget failure; no control owner escapes.
         */
        [[nodiscard]] Result<UiControlEventResult> HandleControl(UiRenderViewId view, const UiControlInput &input);
        /** @brief Applies a routed text default to an actual receipt-fenced control under the owner's command budget.
         * @param view Successfully presented view. @param source Exact current control source.
         * @param sequence Increasing input sequence shared with HandleControl. @param command Owned normalized edit.
         * @return Edit/clipboard value or typed admission, source, lifecycle or validation failure.
         * @pre The input route has admitted this UI-local default; platform clipboard I/O stays outside this call.
         */
        [[nodiscard]] Result<UiTextEditResult> EditControlText(UiRenderViewId view, const UiActionSource &source, std::uint64_t sequence,
                                                               const UiTextEditCommand &command);
        /** @brief Admits pointer capture only against the exact successfully presented current frame.
         * @param request Normalized pointer and copied typed route evidence.
         * @return Actual move-only capture lease or typed stale/lifecycle/capacity failure.
         * @note Geometry/eligibility publication cancels obsolete interaction captures atomically; paint-only publication preserves them.
         */
        [[nodiscard]] Result<UiPointerCaptureToken> CapturePointer(const UiPointerCaptureRequest &request);
        /** @brief Routes real presented pointer gestures and resolves actual control defaults in the sole aggregate owner.
         * @param input Exact presented hit-test pin, admitted input and preallocated output, borrowed until return.
         * @param routeHandler Synchronous capture/target/bubble and semantic gesture-default observer; no mutable control escapes.
         * @return Recognized/consumed counts and actual copied control-default count, or typed bounded owner/route failure.
         * @note Cancel cleanup is not preventable. Ordinary activation is applied only after all routed prevention decisions.
         */
        [[nodiscard]] Result<UiPointerInteractionResult> PumpPointers(const UiAnimationPointerInput &input,
                                                                      UiEventHandler &routeHandler) override;
        /** @brief Cancels this interaction's actual transient controls and leases before suspension, reload or context loss.
         * @param interaction Same-generation transient gesture owner. @param nextSequence Shared owner event counter.
         * @return Cleanup or typed lifecycle/capacity failure; replaced generations are never mutated.
         */
        [[nodiscard]] Result<void> CancelPointers(UiPointerInteraction &interaction, std::uint64_t &nextSequence) override;
        /** @brief Resolves the default decision of an already admitted input without consuming another command slot.
         * @param view Presented view. @param source Exact admitted current control source.
         * @return Actual emitted default action or empty; pending decisions must resolve before frame source replacement.
         */
        [[nodiscard]] Result<std::optional<UiControlDefaultAction>> ApplyControlDefault(UiRenderViewId view, const UiActionSource &source);
        /** @brief Suppresses an admitted pending default after route prevention.
         * @param view Presented view. @param source Exact admitted control. @return Resolution or typed stale/lifecycle failure.
         */
        [[nodiscard]] Result<void> SuppressControlDefault(UiRenderViewId view, const UiActionSource &source);
        /** @brief Applies real renderer receipt evidence to the exact current frame's existing presentation tracker.
         * @param receipt Typed view/canvas/interaction/snapshot outcome from the application renderer boundary.
         * @return Whether presented input eligibility advanced, or typed stale/lifecycle failure.
         * @pre Owner-thread call outside an admitted frame candidate. Older frame receipts cannot reopen newer input admission.
         */
        [[nodiscard]] Result<bool> ApplyPresentation(const UiPresentationReceipt &receipt);
        /** @brief Checks the existing current-interaction receipt gate without advancing any clock.
         * @param view Actual composed render view. @return Whether that view presented the current exact frame successfully.
         * @note Publication retains previous presentation evidence but closes current-input admission until its matching receipt.
         */
        [[nodiscard]] bool InputEligible(UiRenderViewId view) const noexcept override;
        /** @copydoc UiPointerInteractionHost::PointerInputEligible */
        [[nodiscard]] bool PointerInputEligible(const UiPointerCaptureContext &source) const noexcept override;
        /** @brief Stops commands/source admission and cancels pending required gates without reclaiming retained frame storage. */
        void Shutdown() noexcept;
        /** @brief Drains actual deferred routers/binding reservations at owner quiescence.
         * @return Number reclaimed or typed busy/lifecycle failure.
         * @pre Explicit load-time operation, never inside frame publication or extraction.
         */
        [[nodiscard]] Result<std::size_t> DrainRetired();
        /** @brief Checks all prepared candidates and external frame/generation leases drained after shutdown.
         * @return Whether the application may release its retained owner outside frame work.
         */
        [[nodiscard]] bool CanReclaim() const noexcept;

    private:
        friend class UiPointerControlRoute;
        friend class Horo::Runtime::UiAnimationRuntimeParticipant;
        /** @brief Prepares the exact private source's initial derived presentation without issuing a runtime frame or consuming time.
         * @param viewport Explicit host output policy. @return Immutable baseline or typed lifecycle/source failure.
         * @pre No prior frame, commands, route gate or timeline; only the composing participant can call this load-time operation.
         */
        [[nodiscard]] Result<UiAnimationFrameLease> PrepareSourcePresentation(const UiAnimationViewport &viewport);
        /** @brief Private real-adapter preparation; every clock fact is copied from an unforgeable stack-borrowed host read. */
        [[nodiscard]] Result<Prepared> Prepare(const UiAnimationHostRead &read, const UiAnimationViewport &viewport);
        /** @brief Revalidates all source/candidate owners before callback-free whole-frame publication. */
        [[nodiscard]] Result<void> Commit(Prepared &prepared);
        /** @brief Evaluates six closed inactive clock samples; success never consumes an application or host source cursor. */
        [[nodiscard]] static Result<void> PrepareClocks(const Storage &storage, const UiAnimationHostRead &read,
                                                        UiClockSnapshot &candidate);
        /** @brief Actual application composition admits the enabled domain capability once before commands or publication. */
        [[nodiscard]] Result<void> BindClocks(const std::array<bool, UiTimeDomainCount> &enabled);
        /** @brief Borrows actual issued source identity only for the composing friend participant after clock admission. */
        [[nodiscard]] UiAnimationHostSourceId SourceBinding() const noexcept;
        /** @brief Copies the owner's admitted initial domain identities for its actual application-issued controller. */
        [[nodiscard]] UiClockSnapshot ClockBindings() const noexcept;
        /** @brief Copies terminal reload outcomes before publication, with no allocation after commit. */
        [[nodiscard]] static Result<UiAnimationReloadResult> PrepareReloadOutcomes(const Storage &source);
        /** @brief Re-admits surviving active nonblocking definitions without carrying their old cursor or incarnation. */
        [[nodiscard]] static Result<std::uint32_t> RestartReloadTimelines(const Storage &source, Storage &replacement);
        /** @brief Builds all inactive bounded animation resources against a reconciled real replacement. */
        [[nodiscard]] static Result<std::shared_ptr<Storage>> PrepareReloadStorage(Storage &source, UiReloadGeneration &replacement,
                                                                                   UiElementSlotAllocator &allocator,
                                                                                   RuntimeStyleRegistry registry, UiStyleResolver styles,
                                                                                   UiAnimationCanvasDefinition definition,
                                                                                   UiAnimationReloadPolicy policy);
        /** @brief Qualifies immutable owner-thread identity, candidate exclusion and bounded next-cutoff command capacity. */
        [[nodiscard]] static Result<void> AdmitCommand(const Storage &storage);
        /** @brief Admits bounded actual exit/enter stages and reserves their real timeline/child-clock incarnations. */
        [[nodiscard]] static Result<void> AdmitRouteStages(Storage &storage);
        /** @brief Appends one actual catalog-bound lifecycle stage without issuing a caller-visible completion. */
        [[nodiscard]] static Result<void> AppendRouteStage(Storage &storage, UiRouteId route, UiRouteInstanceId scope, bool entering);
        /** @brief Rejects overlap with actual active nonterminal definitions before reserving route slots. */
        [[nodiscard]] static Result<void> CheckRouteConflicts(const Storage &storage, const UiAnimationDefinition &definition);
        /** @brief Reserves preallocated timeline slots and burned child identities before navigation admission. */
        [[nodiscard]] static Result<void> ReserveRouteStages(Storage &storage);
        /** @brief Retires prior required and overlapping terminal slots only after every new route reservation is qualified. */
        static void RetireRouteTimelines(Storage &storage) noexcept;
        /** @brief Projects only the actual current gate's child time from admitted unscaled presentation evidence. */
        [[nodiscard]] static Result<void> PrepareRouteClock(Storage &storage);
        /** @brief Qualifies candidate terminal/stage/cancellation outcomes before preparing all presentation owners. */
        [[nodiscard]] static Result<void> PrepareRouteProgress(Storage &storage);
        /** @brief Revalidates the actual transaction and private completed-candidate proof before publication. */
        [[nodiscard]] static Result<void> CanPublishRoute(const Storage &storage);
        /** @brief Publishes only a prevalidated route result and progression, with no external callback or reclamation. */
        static void PublishRouteValidated(Storage &storage) noexcept;
        /** @brief Closes every gate and required timeline without replay or borrowed callbacks. */
        static void CancelRouteValidated(Storage &storage, UiAnimationCancellation reason) noexcept;
        /** @brief Checks actual route-root eligibility for normalized input using the real stack and admitted binding. */
        [[nodiscard]] static bool RouteTargetEligible(const Storage &storage, UiElementHandle target);
        /** @brief Borrows only an immutable retained candidate/current generation; never obtains a mutable publisher pin. */
        [[nodiscard]] static const UiReloadCanvas *ReadCanvas(const Storage &storage) noexcept;
        /** @brief Qualifies the prepared prospective route root without publishing its stack transaction. */
        [[nodiscard]] static bool PreparedRouteTargetEligible(const Storage &storage, UiElementHandle target);
        /** @brief Samples admitted timeline candidates and groups typed values in preallocated element storage. */
        [[nodiscard]] static Result<void> PrepareTimelines(Storage &storage);
        /** @brief Advances one inactive incarnation from its bound domain without consuming the published cursor. */
        [[nodiscard]] static Result<void> PrepareTimeline(Storage &storage, std::uint32_t index);
        /** @brief Evaluates one active candidate cursor, preserving initial-sample, seek, deadline and terminal fences. */
        [[nodiscard]] static Result<void> EvaluateTimelineCursor(Storage &storage, std::uint32_t index);
        /** @brief Copies clipped and scroll-translated focus geometry into preallocated scratch. @return Projection admission. */
        [[nodiscard]] static Result<void> PrepareFocusGeometry(Storage &storage);
        /** @brief Keeps policy revisions monotonic and requires newer evidence for changes to each view's target floor. */
        [[nodiscard]] static bool AdmitsViewportReplacement(const UiAnimationViewport &current, const UiAnimationViewport &next) noexcept;
        /** @brief Validates and selects primary attachment inputs before computed property projection. */
        [[nodiscard]] static Result<void> PrepareProfiles(Storage &storage, const UiAnimationViewport &viewport);
        /** @brief Allocates every cache before adopting the presentation tracker and exact attachment. */
        [[nodiscard]] static Result<UiPresentationAttachmentId> AdoptAttachment(Storage &storage, std::size_t index,
                                                                                UiPresentationAttachmentId id, UiRenderViewId view,
                                                                                UiAnimationViewport viewport);
        /** @brief Rebuilds an attachment base and applies computed bindings in their established precedence. */
        [[nodiscard]] static Result<UiPresentationProfileSelection> PrepareAttachmentStyles(Storage &storage, std::size_t index);
        /** @brief Prepares every additional derived attachment against the actual primary reservation. */
        [[nodiscard]] static Result<void> PrepareAttachments(Storage &storage);
        /** @brief Checks that a secondary view has actually published this exact admitted attachment incarnation. */
        [[nodiscard]] static bool AttachmentInputEligible(const Storage &storage, UiRenderViewId view) noexcept;
        /** @brief Projects bounded local focus/navigation geometry without creating a semantic focus owner. */
        [[nodiscard]] static Result<void> ProjectAttachmentFocus(Storage &storage, const UiLayoutSnapshot &layout,
                                                                 const UiLayoutClipSnapshot *clipping,
                                                                 std::span<UiAnimationFocusGeometry> output);
        /** @brief Publishes already-validated attachment reservations and metadata into the inactive preallocated frame. */
        static void PublishAttachments(Storage &storage) noexcept;
        /** @brief Publishes already-validated focus/control/action/capture replacements under one semantic interaction. */
        static void PublishSemanticInteraction(Storage &storage, UiReloadCanvas &canvas, const UiLayoutSnapshot &layout) noexcept;
        /** @brief Binds durable alternatives to the actual admitted canvas without changing semantic authority. */
        [[nodiscard]] static Result<void> InitializeProfiles(Storage &storage, UiReloadGeneration &generation);
        /** @brief Copies optional committed evidence after ordinary publication, without affecting it. */
        static void CaptureInspection(Storage &storage) noexcept;
        /** @brief Prepares actual style, layout, clipping and focus owners without publishing any generation. */
        [[nodiscard]] static Result<void> PreparePresentation(Storage &storage, const UiAnimationViewport &viewport);
        /** @brief Stages dependent clipping, focus, attachments and control identities after the primary layout candidate. */
        [[nodiscard]] static Result<void> PrepareDerivedPresentation(Storage &storage);
        /** @brief Adds the active view floor to actual admitted value controls after responsive style resolution. */
        static void ApplyControlTargetPolicy(Storage &storage, std::uint32_t minimumDips);
        /** @brief Prepares the exact view's scroll and clipping without mutating any admitted focus/scroll state. */
        [[nodiscard]] static Result<UiLayoutClipEngine::PreparedUpdate> PrepareClipping(Storage &storage, UiLayoutClipEngine &engine,
                                                                                        const UiLayoutSnapshot &layout);
        /** @brief Resolves exact route-incarnation or canvas operation ownership for one retained control. */
        [[nodiscard]] static UiActionRouter *ControlActionOwner(Storage &storage, UiElementHandle element);
        /** @brief Checks bounded actual retained-tree lineage against an authored route root. */
        [[nodiscard]] static bool WithinRouteRoot(const UiElementTree &tree, UiElementHandle target, UiElementId root);
        /** @brief Stages real control operation projection before computing visual style, without mutating active state. */
        [[nodiscard]] static Result<void> PrepareControlProjections(Storage &storage);
        /** @brief Reads visual participation from the actual owned focus/control state, never an authored visual-state DTO. */
        [[nodiscard]] static Result<void> PrepareVisualState(Storage &storage);
        /** @brief Borrows a real current control only inside a receipt-fenced owner command. @return Control or typed failure. */
        [[nodiscard]] static Result<UiControlStateMachine *> PresentedControl(Storage &storage, UiRenderViewId view,
                                                                              const UiActionSource &source);
        /** @brief Prepares real copied control identities for the candidate interaction without changing active descriptors. */
        [[nodiscard]] static Result<void> PrepareControlSources(Storage &storage);
        /** @brief Revalidates copied control state and exact replacement owner before aggregate publication. */
        [[nodiscard]] static Result<void> CanPublishControlSources(const Storage &storage);
        /** @brief Releases every private source reservation once while the real canvas generation remains pinned. */
        static void AbandonControlSources(Storage &storage) noexcept;
        /** @brief Checks exact source and all owner reservations immediately before the no-fail publication boundary. */
        [[nodiscard]] static Result<void> CanPublish(const Storage &storage);
        /** @brief Binds immutable authored data and validates the actual style owner without publishing an initial frame. */
        [[nodiscard]] static Result<void> InitializeBindings(Storage &storage, UiReloadGeneration &generation);
        /** @brief Preallocates all actual control and action replacement owners before frame work. */
        [[nodiscard]] static Result<void> ReserveInteractionSources(UiReloadCanvas &canvas);
        friend class RuntimeUiService;
        /** @brief Shares complete admission while preserving the standalone issuer range already burned before publisher creation. */
        [[nodiscard]] static Result<UiAnimationOwner> CreateFromPublisher(Detail::UiAnimationPublisher publisher,
                                                                          UiElementSlotAllocator &allocator, RuntimeStyleRegistry registry,
                                                                          UiStyleResolver styles, UiAnimationCanvasDefinition definition,
                                                                          UiAnimationLimits limits,
                                                                          std::optional<UiElementSlotRange> reserved = {});
        explicit UiAnimationOwner(std::shared_ptr<Storage> storage) noexcept;

        /** @brief Const-propagating sole owner; only mutable commands may retain a candidate publisher pin. */
        class OwnedState final {
        public:
            [[nodiscard]] const Storage *operator->() const noexcept {
                return pin_.get();
            }

            [[nodiscard]] Storage *operator->() noexcept {
                return pin_.get();
            }

            [[nodiscard]] const Storage &operator*() const noexcept {
                return *pin_;
            }

            [[nodiscard]] Storage &operator*() noexcept {
                return *pin_;
            }

            [[nodiscard]] explicit operator bool() const noexcept {
                return static_cast<bool>(pin_);
            }

            [[nodiscard]] long UseCount() const noexcept {
                return pin_.use_count();
            }

            [[nodiscard]] std::shared_ptr<Storage> &PublisherPin() noexcept {
                return pin_;
            }

        private:
            std::shared_ptr<Storage> pin_;
        };

        static_assert(std::is_same_v<decltype(std::declval<const OwnedState &>().operator->()), const Storage *>);
        static_assert(!std::is_invocable_v<decltype(&OwnedState::PublisherPin), const OwnedState &>);
        OwnedState storage_;
    };
}  // namespace Horo::Runtime::Ui
