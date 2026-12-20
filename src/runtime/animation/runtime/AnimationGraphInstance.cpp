#include "AnimationGraphInstanceInternal.h"
#include "AnimationGraphSceneCommitAccess.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <exception>
#include <limits>
#include <new>

namespace Horo::Animation {
    namespace {
        /** @brief Selects the registered diagnostic without constructing an owning
         * error on the hot path. */
        const ErrorCodeDescriptor &FailureDescriptor(const GraphInstanceFailure failure) noexcept {
            using enum GraphInstanceFailure;
            switch (failure) {
                case Cancelled:
                    return AnimationErrors::GraphOperationCancelled;
                case AdmissionRejected:
                    return AnimationErrors::GraphAdmissionRejected;
                case TypeMismatch:
                    return AnimationErrors::GraphTypeMismatch;
                case LimitExceeded:
                    return AnimationErrors::GraphLimitExceeded;
                case BindingMismatch:
                    return AnimationErrors::GraphBindingMismatch;
                case HandleMalformed:
                    return AnimationErrors::HandleMalformed;
                case HandleStale:
                    return AnimationErrors::HandleStale;
                case ThreadViolation:
                    return AnimationErrors::PoseThreadViolation;
                case TickStale:
                    return AnimationErrors::PoseFrameStale;
                case StateInvalid:
                    return AnimationErrors::GraphMalformed;
                case None:
                case Malformed:
                case ClipFailure:
                    return AnimationErrors::GraphMalformed;
            }
            return AnimationErrors::GraphMalformed;
        }

        /** @brief Checks immutable track storage against the instance's admitted
         * sampling limits. */
        GraphInstanceFailure AdmitClipTracks(const AnimationClipAsset &clip, const AnimationClipLimits &limits) noexcept {
            using enum GraphInstanceFailure;
            if (clip.Data().tracks.size() > limits.maximumTracks || clip.Data().events.size() > limits.maximumEvents ||
                clip.Data().eventSchemas.size() > limits.maximumEventSchemas)
                return LimitExceeded;
            std::uint64_t keys = 0;
            for (const auto &track : clip.Data().tracks) {
                if (track.keys.size() > limits.maximumKeysPerTrack)
                    return LimitExceeded;
                keys += track.keys.size();
            }
            return keys > limits.maximumTotalKeys ? LimitExceeded : None;
        }

        /** @brief Proves exactly one exact immutable publication exists for each
         * compiled clip binding. */
        GraphInstanceFailure AdmitClipBindings(const GraphInstanceAssets &assets, const AnimationClipLimits &limits) noexcept {
            using enum GraphInstanceFailure;
            for (const auto &expected : assets.program->ClipBindings()) {
                std::size_t matches = 0;
                for (const auto &clip : assets.clips) {
                    if (!clip)
                        return BindingMismatch;
                    if (clip->Data().descriptor.id != expected.id)
                        continue;
                    if (clip->Data().descriptor != expected)
                        return BindingMismatch;
                    if (const auto failure = AdmitClipTracks(*clip, limits); failure != None)
                        return failure;
                    ++matches;
                }
                if (matches != 1)
                    return BindingMismatch;
            }
            return None;
        }

        /** @brief Charges the actual pinned clip's pose and key-search work for
         * ordinary and tree players. */
        std::uint64_t ClipJointCost(const GraphInstanceAssets &assets, const std::uint32_t binding) noexcept {
            const auto &descriptor = assets.program->ClipBindings()[binding];
            const auto clip = std::ranges::find_if(assets.clips, [&](const auto &value) {
                return value->Data().descriptor == descriptor;
            });
            auto cost = (descriptor.kind == AnimationClipKind::Additive ? 6ULL : 3ULL) * assets.program->SkeletonBinding().joints;
            for (const auto &track : (*clip)->Data().tracks)
                cost += 1 + std::bit_width(track.keys.size());
            return cost;
        }

        /** @brief Charges one prepared writer's complete pose and binary-search work,
         * including state control phases. */
        std::uint64_t OccurrenceJointCost(const GraphInstanceAssets &assets, const GraphInstructionOccurrence &occurrence) noexcept {
            const auto &instruction = assets.program->Definitions()[occurrence.definitionIndex].instructions[occurrence.instructionIndex];
            std::uint64_t cost = 0;
            if (std::holds_alternative<GraphBlendNode>(instruction.payload))
                cost = 3ULL * assets.program->SkeletonBinding().joints;
            if (occurrence.phase == GraphOccurrencePhase::StateBegin)
                cost = 4ULL * assets.program->SkeletonBinding().joints;
            if (occurrence.phase == GraphOccurrencePhase::StateEnd)
                cost = 8ULL * assets.program->SkeletonBinding().joints;
            if (occurrence.clipBindingIndex.has_value())
                cost = ClipJointCost(assets, *occurrence.clipBindingIndex);
            for (const auto &sample : occurrence.blendSamples)
                cost += ClipJointCost(assets, sample.clip) + 3ULL * assets.program->SkeletonBinding().joints;
            return cost;
        }

        /** @brief Charges complete per-tick pose/key-search work after exact clip
         * bindings have been admitted. */
        GraphInstanceFailure AdmitClipWork(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) noexcept {
            using enum GraphInstanceFailure;
            std::uint64_t operations = Detail::ActionJointOperations(assets);
            for (const auto &curve : assets.curves)
                operations += 1 + std::bit_width(curve->Keys().size());
            if (operations > context.maximumJointOperations)
                return LimitExceeded;
            for (const auto &occurrence : assets.program->Occurrences()) {
                const auto cost = OccurrenceJointCost(assets, occurrence);
                if (cost > context.maximumJointOperations || operations > context.maximumJointOperations - cost)
                    return LimitExceeded;
                operations += cost;
            }
            return None;
        }

        /** @brief Validates sampling policy against fixed engine bounds before
         * inspecting clip contents. */
        bool ValidClipLimits(const AnimationClipLimits &limits) noexcept {
            return limits.maximumTracks > 0 && limits.maximumTracks <= AnimationClipHardLimits::Tracks && limits.maximumKeysPerTrack > 0 &&
                   limits.maximumKeysPerTrack <= AnimationClipHardLimits::KeysPerTrack && limits.maximumTotalKeys > 0 &&
                   limits.maximumTotalKeys <= AnimationClipHardLimits::TotalKeys &&
                   limits.maximumBoundaryCrossings <= AnimationClipHardLimits::BoundaryCrossings &&
                   limits.maximumEvents <= AnimationClipHardLimits::Events &&
                   limits.maximumEventSchemas <= AnimationClipHardLimits::EventSchemas;
        }

        /** @brief Admits unique float curve bindings and their bounded binary-search
         * work before allocation. */
        GraphInstanceFailure AdmitCurves(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) noexcept {
            using enum GraphInstanceFailure;
            const auto declarations = assets.program->Parameters();
            if (assets.curves.size() > declarations.size())
                return LimitExceeded;
            std::uint64_t work = 0;
            for (std::size_t index = 0; index < assets.curves.size(); ++index) {
                const auto &curve = assets.curves[index];
                if (!curve)
                    return BindingMismatch;
                // Moving a prepared value can retain its binding while retiring its key
                // storage.
                if (curve->Keys().empty())
                    return Malformed;
                const auto found = std::ranges::lower_bound(declarations, curve->Parameter(), {}, &GraphParameter::id);
                if (found == declarations.end() || found->id != curve->Parameter())
                    return BindingMismatch;
                if (found->type != GraphValueType::Float)
                    return TypeMismatch;
                for (std::size_t earlier = 0; earlier < index; ++earlier)
                    if (assets.curves[earlier]->Parameter() == curve->Parameter())
                        return Malformed;
                work += 1 + std::bit_width(curve->Keys().size());
            }
            return work > context.maximumJointOperations ? LimitExceeded : None;
        }

        /** @brief Load-time checked byte accumulator; a failed charge never wraps or
         * admits an oversized workspace. */
        struct StorageBudget final {
            std::uint64_t maximum;
            std::uint64_t bytes{sizeof(Detail::GraphInstanceState)};

            bool operator()(const std::uint64_t count, const std::uint64_t stride) noexcept {
                if (count > (std::numeric_limits<std::uint64_t>::max() - bytes) / stride)
                    return false;
                bytes += count * stride;
                return bytes <= maximum;
            }
        };

        /** @brief Charges fixed tree/group scratch and complete double-buffered member
         * observations before allocation. */
        bool AdmitBlendStorage(const GraphMemoryRequirements &memory, StorageBudget &charge) noexcept {
            return charge(memory.blendTrees, sizeof(Detail::GraphBlendTreeWork) + sizeof(Detail::GraphSyncGroupWork)) &&
                   charge(memory.blendMembers,
                          sizeof(Detail::GraphBlendMemberWork) + 2ULL * sizeof(GraphBlendMemberObservation) + 2ULL * sizeof(std::uint32_t));
        }

        /** @brief Charges the existing pose/player/parameter and immutable-publication
         * categories in their original order. */
        bool AdmitBaseStorage(const GraphInstanceAssets &assets, StorageBudget &charge, const GraphActionLimits &actions) noexcept {
            if (const auto &memory = assets.program->Memory();
                !charge(memory.poseTransforms + 2ULL * assets.program->SkeletonBinding().joints, sizeof(Math::Transform)) ||
                !charge(memory.poseTransforms, sizeof(std::uint8_t)) ||
                !charge(memory.clipPlayers, 2ULL * sizeof(Detail::GraphPlayerState)) ||
                !charge(memory.parameters, 4ULL * sizeof(GraphParameterValue) + sizeof(std::optional<GraphParameterValue>)) ||
                !charge(assets.clips.size(), sizeof(std::shared_ptr<const AnimationClipAsset>)) ||
                !charge(assets.curves.size(), sizeof(std::shared_ptr<const AnimationParameterCurve>) + sizeof(std::size_t)))
                return false;
            return AdmitBlendStorage(assets.program->Memory(), charge) && charge(Detail::ActionStorageBytes(*assets.program, actions), 1);
        }

        /** @brief Charges notify values and the existing base workspace as one checked admission category. */
        bool AdmitPreparedStorage(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context,
                                  StorageBudget &charge) noexcept {
            return charge(Detail::ClipNotifyStorageBytes(assets, context), 1) &&
                   charge(Detail::RootMotionStorageBytes(*assets.program, context), 1) && AdmitBaseStorage(assets, charge, context.actions);
        }

        /** @brief Resolves one immutable state declaration for both storage and
         * control-work admission. */
        const GraphStateMachineNode &MachineDefinition(const AnimationGraphProgram &program,
                                                       const GraphStateMachineBinding &binding) noexcept {
            const auto &occurrence = program.Occurrences()[binding.beginOccurrence];
            return std::get<GraphStateMachineNode>(
                program.Definitions()[occurrence.definitionIndex].instructions[occurrence.instructionIndex].payload);
        }

        /** @brief Charges every retained workspace and both transaction/publication
         * buffers without overflow. */
        GraphInstanceFailure AdmitStorage(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) noexcept {
            using enum GraphInstanceFailure;
            const auto &memory = assets.program->Memory();
            StorageBudget charge{context.maximumStorageBytes};
            if (!AdmitPreparedStorage(assets, context, charge))
                return LimitExceeded;
            if (!charge(memory.stateMachines, 2ULL * sizeof(Detail::GraphMachineState) + sizeof(Detail::GraphPreparedMachine)) ||
                !charge(memory.conditionLatches, 3ULL * sizeof(std::uint8_t) + sizeof(Detail::StateMachineCondition)) ||
                !charge(memory.stateEvents, 3ULL * sizeof(GraphStateEvent)))
                return LimitExceeded;
            for (const auto &binding : assets.program->StateMachines()) {
                const auto &machine = MachineDefinition(*assets.program, binding);
                if (!charge(machine.states.size(), sizeof(Detail::StateMachineState)) ||
                    !charge(machine.transitions.size(), sizeof(Detail::StateMachineTransition)))
                    return LimitExceeded;
            }
            for (std::size_t type = 1; type < memory.workingSlots.size(); ++type)
                if (!charge(memory.workingSlots[type], sizeof(GraphParameterValue)))
                    return LimitExceeded;
            return None;
        }

        /** @brief The immutable program must exactly pin the supplied skeleton
         * publication. */
        bool SkeletonMatches(const GraphInstanceAssets &assets) noexcept {
            const auto &binding = assets.program->SkeletonBinding();
            const auto &skeleton = assets.skeleton->Data();
            return binding.id == skeleton.skeleton && binding.generation == assets.skeletonGeneration &&
                   binding.contractVersion == skeleton.contractVersion && binding.joints == skeleton.joints.size();
        }

        /** @brief Caller instruction policy must admit the entire prepared stream, not
         * merely its active subset. */
        bool InstructionsAdmitted(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) noexcept {
            return context.maximumInstructions != 0 && context.maximumInstructions <= AnimationGraphHardLimits::EvaluationInstructions &&
                   assets.program->Occurrences().size() <= context.maximumInstructions;
        }

        /** @brief Checks runtime identity, skeleton publication compatibility and
         * immutable instruction/clip policy. */
        GraphInstanceFailure AdmitCompatibility(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) noexcept {
            using enum GraphInstanceFailure;
            if (!context.instance.IsValid())
                return HandleMalformed;
            if (!assets.program || !assets.skeleton || assets.program->Occurrences().empty())
                return BindingMismatch;
            if (!SkeletonMatches(assets))
                return BindingMismatch;
            if (!InstructionsAdmitted(assets, context))
                return LimitExceeded;
            if (assets.clips.size() != assets.program->ClipBindings().size())
                return BindingMismatch;
            if (!ValidClipLimits(context.clipLimits) || !Detail::ValidActionLimits(context.actions))
                return LimitExceeded;
            return None;
        }

        /** @brief Charges the complete bounded control/latch/event stream independently
         * of pose sampling work. */
        GraphInstanceFailure AdmitControlWork(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) noexcept {
            using enum GraphInstanceFailure;
            if (context.maximumControlOperations > 64ULL * 1024ULL * 1024ULL)
                return LimitExceeded;
            std::uint64_t control = Detail::ClipNotifyOperations(assets, context) + Detail::RootMotionOperations(*assets.program, context) +
                                    assets.program->Occurrences().size() * (4ULL * assets.program->Memory().callDepth + 4ULL);
            control += 2048ULL * assets.program->Memory().blendMembers;
            control += Detail::ActionControlOperations(*assets.program, context.actions);
            for (const auto &occurrence : assets.program->Occurrences())
                if (occurrence.blendTree.has_value()) {
                    const auto &tree = std::get<GraphBlendTreeNode>(
                        assets.program->Definitions()[occurrence.definitionIndex].instructions[occurrence.instructionIndex].payload);
                    control += 128ULL * tree.samples.size() * (tree.triangles.size() + 1);
                }
            control += 3ULL * assets.program->Memory().conditionLatches + 3ULL * assets.program->Memory().stateEvents;
            for (const auto &binding : assets.program->StateMachines()) {
                const auto &machine = MachineDefinition(*assets.program, binding);
                control += 2ULL * machine.transitions.size() + assets.program->Parameters().size();
            }
            if (control > context.maximumControlOperations)
                return LimitExceeded;
            return None;
        }

        /** @brief Checks identity, immutable compatibility and complete storage before
         * any runtime allocation. */
        GraphInstanceFailure Admit(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) noexcept {
            using enum GraphInstanceFailure;
            if (context.cancellation.IsCancellationRequested())
                return Cancelled;
            if (const auto failure = AdmitCompatibility(assets, context); failure != None)
                return failure;
            if (const auto failure = Detail::AdmitClipNotifies(assets, context); failure != None)
                return failure;
            if (const auto failure = AdmitStorage(assets, context); failure != None)
                return failure;
            if (const auto failure = AdmitClipBindings(assets, context.clipLimits); failure != None)
                return failure;
            if (const auto failure = Detail::AdmitRootMotion(assets, context); failure != None)
                return failure;
            if (const auto failure = AdmitCurves(assets, context); failure != None)
                return failure;
            if (const auto failure = AdmitControlWork(assets, context); failure != None)
                return failure;
            return AdmitClipWork(assets, context);
        }

        /** @brief Allocates all scalar, pose, control and publication workspaces before
         * the instance can execute. */
        GraphInstanceFailure PrepareWorkspace(Detail::GraphInstanceState &state, const GraphInstanceAssets &assets,
                                              const GraphActionLimits &actions) {
            const auto &memory = state.program->Memory();
            state.poses.transforms.resize(static_cast<std::size_t>(memory.poseTransforms));
            state.poses.coverage.resize(static_cast<std::size_t>(memory.poseTransforms));
            std::size_t scalars = 0;
            for (std::size_t type = 1; type < memory.workingSlots.size(); ++type) {
                state.scalars.offsets[type] = scalars;
                scalars += memory.workingSlots[type];
            }
            state.scalars.values.resize(scalars);
            state.players.resize(memory.clipPlayers);
            state.candidate.players.resize(memory.clipPlayers);
            if (const auto failure = Detail::PrepareGraphBlendTrees(state); failure != GraphInstanceFailure::None)
                return failure;
            if (const auto failure = Detail::PrepareGraphStateMachines(state); failure != GraphInstanceFailure::None)
                return failure;
            if (const auto failure = Detail::PrepareActions(state, actions); failure != GraphInstanceFailure::None)
                return failure;
            state.parameters.resize(memory.parameters);
            state.candidate.parameters.resize(memory.parameters);
            state.queuedParameters.resize(memory.parameters);
            for (auto &parameters : state.published.parameters)
                parameters.resize(memory.parameters);
            state.curves.publications.assign(assets.curves.begin(), assets.curves.end());
            state.curves.parameters.reserve(assets.curves.size());
            for (const auto &curve : assets.curves) {
                const auto declarations = state.program->Parameters();
                const auto found = std::ranges::lower_bound(declarations, curve->Parameter(), {}, &GraphParameter::id);
                state.curves.parameters.push_back(static_cast<std::size_t>(found - declarations.begin()));
            }
            for (auto &pose : state.published.poses)
                pose.resize(state.program->SkeletonBinding().joints);
            return GraphInstanceFailure::None;
        }

        /** @brief Publishes exactly the candidate member observations in the same
         * prepared pose slot. */
        void PublishBlendMembers(Detail::GraphInstanceState &state, const std::uint32_t slot) noexcept {
            for (std::size_t index = 0; index < state.blends.members.size(); ++index)
                state.blends.published[slot][index] = state.blends.members[index].observation;
        }

        /** @brief Reload keeps the same owner/component/slot and advances exactly one nonwrapping incarnation. */
        bool ReplacementIdentity(const AnimationInstanceHandle &old, const AnimationInstanceHandle &next) noexcept {
            return next.owner == old.owner && next.component == old.component && next.slot.index == old.slot.index &&
                   old.slot.generation != std::numeric_limits<std::uint32_t>::max() && next.slot.generation == old.slot.generation + 1;
        }

        /** @brief Independently loaded skeletons may reuse a binding only with identical canonical data. */
        bool PreservesSkeleton(const Detail::GraphInstanceState &current, const Detail::GraphInstanceState &candidate) noexcept {
            const auto &prior = current.program->SkeletonBinding();
            const auto &next = candidate.program->SkeletonBinding();
            return prior.id != next.id || prior.generation != next.generation || current.skeleton == candidate.skeleton ||
                   current.skeleton->Data() == candidate.skeleton->Data();
        }

        /** @brief Compare reused clip generations in one forward pass over the pinned publications. */
        bool PreservesClips(const Detail::GraphInstanceState &current, const Detail::GraphInstanceState &candidate) noexcept {
            // Create pins both bounded clip lists in the program's canonical ID order.
            auto previous = current.clips.begin();
            for (const auto &clip : candidate.clips) {
                const auto &descriptor = clip->Data().descriptor;
                while (previous != current.clips.end() && (*previous)->Data().descriptor.id < descriptor.id)
                    ++previous;
                if (previous == current.clips.end())
                    break;
                const auto &old = (*previous)->Data();
                if (old.descriptor.id == descriptor.id && old.descriptor.generation == descriptor.generation && *previous != clip &&
                    old != clip->Data())
                    return false;
            }
            return true;
        }

        /** @brief Owner-thread gate does not inspect mutable runtime state from another
         * thread. */
        GraphInstanceOutcome Owner(const Detail::GraphInstanceState *state) noexcept {
            if (!state)
                return {GraphInstanceFailure::AdmissionRejected};
            if (state->ownerThread != std::this_thread::get_id())
                return {GraphInstanceFailure::ThreadViolation};
            return {};
        }

        /** @brief After owner admission, verify the live instance and requested source before constructing a candidate. */
        Result<void> ValidateReplacement(const Detail::GraphInstanceState &current, const GraphInstanceAssets &assets,
                                         const AnimationInstanceHandle &next) {
            if (current.closed || current.candidate.tick.IsValid() || Detail::ClipNotifyBacklog(current))
                return Result<void>::Failure(DescribeGraphInstanceFailure({GraphInstanceFailure::StateInvalid}));
            if (current.ownerCancellation.IsCancellationRequested())
                return Result<void>::Failure(DescribeGraphInstanceFailure({GraphInstanceFailure::Cancelled}));
            if (!ReplacementIdentity(current.identity, next))
                return Result<void>::Failure(DescribeGraphInstanceFailure({GraphInstanceFailure::HandleStale}));
            if (!assets.program || assets.program->Source() != current.program->Source())
                return Result<void>::Failure(MakeError(AnimationErrors::GraphReloadMismatch));
            return Result<void>::Success();
        }

        /** @brief Fences all copied publications before reading mutable handle metadata
         * or caller outputs. */
        GraphInstanceOutcome ResidentPublication(const Detail::GraphInstanceState *state, const PoseHandle &publication) noexcept {
            if (const auto owner = Owner(state); owner.HasError())
                return owner;
            if (!publication.IsValid())
                return {GraphInstanceFailure::HandleMalformed};
            if (publication.instance != state->identity || publication.slot.index >= state->published.handles.size() ||
                publication != state->published.handles[publication.slot.index])
                return {GraphInstanceFailure::HandleStale};
            return {};
        }

        /** @brief Resolves one model transform through the validated parent chain of a resident pose. */
        Result<Math::Mat4> ReadJointModel(const SkeletonAsset &skeleton, const std::span<const Math::Transform> locals,
                                          const JointId joint) {
            auto index = skeleton.FindJointIndex(joint);
            if (!index.has_value())
                return Result<Math::Mat4>::Failure(MakeError(AnimationErrors::PoseJointMissing));

            auto model = Math::Mat4::Identity();
            do {
                const auto local = locals[*index].TryToMatrix();
                if (local.HasError())
                    return Result<Math::Mat4>::Failure(MakeError(AnimationErrors::PoseTransformInvalid));
                model = Math::Multiply(local.Value(), model);
                const auto &parent = skeleton.Data().joints[*index].parent;
                index = parent ? skeleton.FindJointIndex(*parent) : std::nullopt;
            } while (index.has_value());

            if (!Math::IsFinite(model))
                return Result<Math::Mat4>::Failure(MakeError(AnimationErrors::PoseTransformInvalid));
            return Result<Math::Mat4>::Success(model);
        }
    }  // namespace

    /** @copydoc DescribeGraphInstanceFailure */
    Error DescribeGraphInstanceFailure(const GraphInstanceOutcome &outcome) {
        if (outcome.failure == GraphInstanceFailure::ClipFailure)
            return DescribeAnimationClipFailure(outcome.clipFailure);
        return MakeError(FailureDescriptor(outcome.failure));
    }

    /** @copydoc AnimationGraphInstance::Create */
    Result<AnimationGraphInstance> AnimationGraphInstance::Create(const GraphInstanceAssets &assets,
                                                                  const GraphInstanceCreateContext &context) {
        if (const auto failure = Admit(assets, context); failure != GraphInstanceFailure::None)
            return Result<AnimationGraphInstance>::Failure(DescribeGraphInstanceFailure({failure}));
        try {
            auto state = std::make_unique<Detail::GraphInstanceState>();
            state->identity = context.instance;
            state->program = assets.program;
            state->skeleton = assets.skeleton;
            state->clipLimits = context.clipLimits;
            state->clips.reserve(assets.clips.size());
            state->ownerCancellation = context.cancellation;
            for (const auto &expected : state->program->ClipBindings()) {
                const auto found = std::ranges::find_if(assets.clips, [&expected](const auto &clip) {
                    return clip->Data().descriptor == expected;
                });
                state->clips.push_back(*found);
            }
            if (const auto failure = PrepareWorkspace(*state, assets, context.actions); failure != GraphInstanceFailure::None)
                return Result<AnimationGraphInstance>::Failure(DescribeGraphInstanceFailure({failure}));
            Detail::PrepareRootMotion(*state, context);
            if (const auto failure = Detail::PrepareClipNotifies(*state, context); failure != GraphInstanceFailure::None)
                return Result<AnimationGraphInstance>::Failure(DescribeGraphInstanceFailure({failure}));
            if (context.cancellation.IsCancellationRequested())
                return Result<AnimationGraphInstance>::Failure(DescribeGraphInstanceFailure({GraphInstanceFailure::Cancelled}));
            return Result<AnimationGraphInstance>::Success(AnimationGraphInstance{std::move(state)});
        } catch (const std::bad_alloc &) {
            return Result<AnimationGraphInstance>::Failure(DescribeGraphInstanceFailure({GraphInstanceFailure::LimitExceeded}));
        }
    }

    /** @copydoc AnimationGraphInstance::AnimationGraphInstance */
    AnimationGraphInstance::AnimationGraphInstance(std::unique_ptr<Detail::GraphInstanceState> state) noexcept : state_(std::move(state)) {}

    AnimationGraphInstance::AnimationGraphInstance(AnimationGraphInstance &&) noexcept = default;
    AnimationGraphInstance &AnimationGraphInstance::operator=(AnimationGraphInstance &&) noexcept = default;
    AnimationGraphInstance::~AnimationGraphInstance() = default;

    /** @copydoc AnimationGraphInstance::Replace */
    Result<void> AnimationGraphInstance::Replace(const GraphInstanceAssets &assets, const GraphInstanceCreateContext &context) {
        if (const auto owner = Owner(state_.get()); owner.HasError())
            return Result<void>::Failure(DescribeGraphInstanceFailure(owner));
        if (auto valid = ValidateReplacement(*state_, assets, context.instance); valid.HasError())
            return valid;
        auto candidate = Create(assets, context);
        if (candidate.HasError())
            return Result<void>::Failure(std::move(candidate).ErrorValue());
        const auto &replacement = *candidate.Value().state_;
        if (!PreservesSkeleton(*state_, replacement) || !PreservesClips(*state_, replacement))
            return Result<void>::Failure(MakeError(AnimationErrors::GraphReloadMismatch));
        if (state_->ownerCancellation.IsCancellationRequested() || context.cancellation.IsCancellationRequested())
            return Result<void>::Failure(DescribeGraphInstanceFailure({GraphInstanceFailure::Cancelled}));
        state_ = std::move(candidate).Value().state_;
        return Result<void>::Success();
    }

    /** @copydoc AnimationGraphInstance::Evaluate */
    GraphInstanceOutcome AnimationGraphInstance::Evaluate(const GraphEvaluationInput &input) {
        if (const auto owner = Owner(state_.get()); owner.HasError())
            return owner;
        return EvaluateExclusive(input, input.cancellation);
    }

    /** @copydoc AnimationGraphInstance::EvaluateExclusive */
    GraphInstanceOutcome AnimationGraphInstance::EvaluateExclusive(const GraphEvaluationInput &input,
                                                                   const CancellationToken &publicationCancellation) {
        if (state_->closed)
            return {GraphInstanceFailure::AdmissionRejected};
        if (state_->ownerCancellation.IsCancellationRequested() || input.cancellation.IsCancellationRequested())
            return {GraphInstanceFailure::Cancelled};
        if (state_->candidate.tick.IsValid())
            return {GraphInstanceFailure::StateInvalid};
        if (!input.tick.IsValid() || input.tick <= state_->published.publication.tick)
            return {GraphInstanceFailure::TickStale};
        if (state_->published.nextGeneration == 0 || state_->published.nextGeneration > std::numeric_limits<std::uint32_t>::max())
            return {GraphInstanceFailure::LimitExceeded};
        if (const auto executed = Detail::ExecuteGraph(*state_, input); executed.HasError())
            return executed;
        state_->candidate.cancellation = publicationCancellation;
        state_->candidate.tick = input.tick;
        return {};
    }

    /** @copydoc AnimationGraphInstance::PrepareCommit */
    GraphInstanceOutcome AnimationGraphInstance::PrepareCommit(const AnimationTickId tick) {
        if (const auto owner = Owner(state_.get()); owner.HasError())
            return owner;
        if (state_->closed)
            return {GraphInstanceFailure::AdmissionRejected};
        if (!tick.IsValid() || tick != state_->candidate.tick)
            return {GraphInstanceFailure::TickStale};
        if (state_->candidate.commitArmed)
            return {GraphInstanceFailure::StateInvalid};
        if (state_->ownerCancellation.IsCancellationRequested() || state_->candidate.cancellation.IsCancellationRequested()) {
            state_->candidate.tick = {};
            state_->candidate.cancellation = {};
            return {GraphInstanceFailure::Cancelled};
        }
        state_->candidate.commitArmed = true;
        return {};
    }

    /** @copydoc AnimationGraphInstance::Commit */
    GraphInstanceOutcome AnimationGraphInstance::Commit(const AnimationTickId tick) {
        if (auto prepared = PrepareCommit(tick); prepared.HasError())
            return prepared;
        return {GraphInstanceFailure::None, {}, PublishPrepared()};
    }

    /** @copydoc AnimationGraphInstance::PublishPrepared */
    GraphInstancePublication AnimationGraphInstance::PublishPrepared() noexcept {
        // Only the Scene bridge owns this armed instance across the scheduler's commitment fence.
        // A violated programming contract must never masquerade as a successful partial tick.
        if (Owner(state_.get()).HasError() || state_->closed || !state_->candidate.commitArmed)
            std::terminate();
        const auto tick = state_->candidate.tick;
        const auto generation = state_->published.nextGeneration;
        const auto slot = static_cast<std::uint32_t>((generation - 1) % 2);
        const PoseHandle handle{state_->identity,
                                {slot, static_cast<std::uint32_t>(generation)},
                                PoseGeneration::Create(generation).Value()};
        std::ranges::copy(state_->Pose(state_->program->OutputSlot()), state_->published.poses[slot].begin());
        if (!state_->rootMotion.poses.empty())
            state_->published.rootMotion[slot] = state_->rootMotion.poses[state_->program->OutputSlot().index];
        std::ranges::copy(state_->candidate.parameters, state_->published.parameters[slot].begin());
        std::ranges::fill(state_->queuedParameters, std::nullopt);
        PublishBlendMembers(*state_, slot);
        state_->published.handles[slot] = handle;
        state_->players.swap(state_->candidate.players);
        state_->machines.swap(state_->candidate.machines);
        state_->latches.swap(state_->candidate.latches);
        Detail::CommitActions(*state_, slot, tick);
        Detail::CommitClipNotifies(*state_, slot);
        state_->published.eventCounts[slot] = state_->candidate.eventCount;
        std::copy_n(state_->candidate.events.begin(), state_->candidate.eventCount, state_->published.events[slot].begin());
        for (std::size_t index = 0; index < state_->machines.size(); ++index) {
            if (!state_->machines[index].visited)
                continue;
            const auto &binding = state_->program->StateMachines()[index];
            std::ranges::copy(state_->Pose(binding.poses[1]), state_->Pose(binding.poses[0]).begin());
            std::ranges::copy(state_->Pose(binding.poses[3]), state_->Pose(binding.poses[2]).begin());
            std::ranges::copy(state_->Coverage(binding.poses[1]), state_->Coverage(binding.poses[0]).begin());
            std::ranges::copy(state_->Coverage(binding.poses[3]), state_->Coverage(binding.poses[2]).begin());
        }
        state_->parameters.swap(state_->candidate.parameters);
        state_->published.publication = {tick, state_->published.publication.currentPose, handle};
        state_->published.nextGeneration = generation == std::numeric_limits<std::uint64_t>::max() ? 0 : generation + 1;
        state_->candidate.tick = {};
        state_->candidate.cancellation = {};
        state_->candidate.commitArmed = false;
        return state_->published.publication;
    }

    /** @copydoc Detail::GraphSceneCommitAccess::Prepare */
    GraphInstanceOutcome Detail::GraphSceneCommitAccess::Prepare(AnimationGraphInstance &instance, const AnimationTickId tick) {
        return instance.PrepareCommit(tick);
    }

    /** @copydoc Detail::GraphSceneCommitAccess::ReadRootMotion */
    GraphInstanceOutcome Detail::GraphSceneCommitAccess::ReadRootMotion(const AnimationGraphInstance &instance, const AnimationTickId tick,
                                                                        AnimationRootMotionDelta &output) {
        const auto *state = instance.state_.get();
        if (const auto owner = Owner(state); owner.HasError())
            return owner;
        if (state->rootMotion.poses.empty())
            return {GraphInstanceFailure::AdmissionRejected};
        if (!tick.IsValid() || state->candidate.tick != tick || state->candidate.commitArmed)
            return {GraphInstanceFailure::TickStale};
        output = state->rootMotion.poses[state->program->OutputSlot().index];
        return {};
    }

    /** @copydoc Detail::GraphSceneCommitAccess::Publish */
    GraphInstancePublication Detail::GraphSceneCommitAccess::Publish(AnimationGraphInstance &instance) noexcept {
        return instance.PublishPrepared();
    }

    /** @copydoc AnimationGraphInstance::Abort */
    GraphInstanceOutcome AnimationGraphInstance::Abort() {
        if (const auto owner = Owner(state_.get()); owner.HasError())
            return owner;
        state_->candidate.tick = {};
        state_->candidate.cancellation = {};
        state_->candidate.eventCount = 0;
        state_->candidate.commitArmed = false;
        return {};
    }

    /** @copydoc AnimationGraphInstance::QueueTrigger */
    GraphInstanceOutcome AnimationGraphInstance::QueueTrigger(const GraphParameterId parameter) {
        return QueueParameterInput({parameter, true}, true);
    }

    /** @copydoc AnimationGraphInstance::QueueParameter */
    GraphInstanceOutcome AnimationGraphInstance::QueueParameter(const GraphParameterInput &parameter) {
        return QueueParameterInput(parameter, false);
    }

    /** @copydoc AnimationGraphInstance::QueueParameterInput */
    GraphInstanceOutcome AnimationGraphInstance::QueueParameterInput(const GraphParameterInput &parameter, const bool trigger) {
        if (const auto owner = Owner(state_.get()); owner.HasError())
            return owner;
        if (state_->closed)
            return {GraphInstanceFailure::AdmissionRejected};
        if (state_->candidate.tick.IsValid())
            return {GraphInstanceFailure::StateInvalid};
        if (state_->ownerCancellation.IsCancellationRequested())
            return {GraphInstanceFailure::Cancelled};
        const auto declarations = state_->program->Parameters();
        const auto found = std::ranges::lower_bound(declarations, parameter.id, {}, &GraphParameter::id);
        if (found == declarations.end() || found->id != parameter.id)
            return {GraphInstanceFailure::BindingMismatch};
        if ((found->type == GraphValueType::Trigger) != trigger)
            return {GraphInstanceFailure::TypeMismatch};
        if (const auto failure = Detail::ValidateParameterValue(*found, parameter); failure != GraphInstanceFailure::None)
            return {failure};
        state_->queuedParameters[static_cast<std::size_t>(found - declarations.begin())] = parameter.value;
        return {};
    }

    /** @copydoc AnimationGraphInstance::CopyParameters */
    GraphInstanceOutcome AnimationGraphInstance::CopyParameters(const PoseHandle &publication,
                                                                const std::span<GraphParameterInput> output) const {
        if (const auto resident = ResidentPublication(state_.get(), publication); resident.HasError())
            return resident;
        const auto declarations = state_->program->Parameters();
        if (output.size() != declarations.size())
            return {GraphInstanceFailure::LimitExceeded};
        for (std::size_t index = 0; index < output.size(); ++index)
            output[index] = {declarations[index].id, state_->published.parameters[publication.slot.index][index]};
        return {};
    }

    /** @copydoc AnimationGraphInstance::CopyRootMotion */
    GraphInstanceOutcome AnimationGraphInstance::CopyRootMotion(const PoseHandle &publication, AnimationRootMotionDelta &output) const {
        if (const auto resident = ResidentPublication(state_.get(), publication); resident.HasError())
            return resident;
        if (state_->rootMotion.poses.empty())
            return {GraphInstanceFailure::AdmissionRejected};
        output = state_->published.rootMotion[publication.slot.index];
        return {};
    }

    /** @copydoc AnimationGraphInstance::CopyStateEvents */
    GraphInstanceOutcome AnimationGraphInstance::CopyStateEvents(const PoseHandle &publication, const std::span<GraphStateEvent> output,
                                                                 std::uint32_t &written) const {
        if (const auto resident = ResidentPublication(state_.get(), publication); resident.HasError())
            return resident;
        const auto count = state_->published.eventCounts[publication.slot.index];
        if (output.size() < count)
            return {GraphInstanceFailure::LimitExceeded};
        std::copy_n(state_->published.events[publication.slot.index].begin(), count, output.begin());
        written = count;
        return {};
    }

    /** @copydoc AnimationGraphInstance::CopyClipEvents */
    GraphInstanceOutcome AnimationGraphInstance::CopyClipEvents(const PoseHandle &publication,
                                                                const std::span<AnimationEventOccurrence> output,
                                                                std::uint32_t &written) const {
        if (const auto resident = ResidentPublication(state_.get(), publication); resident.HasError())
            return resident;
        const auto count = state_->notifies.publishedCounts[publication.slot.index];
        if (output.size() < count)
            return {GraphInstanceFailure::LimitExceeded};
        std::copy_n(state_->notifies.published[publication.slot.index].begin(), count, output.begin());
        written = count;
        return {};
    }

    /** @copydoc AnimationGraphInstance::DrainClipEvents */
    GraphInstanceOutcome AnimationGraphInstance::DrainClipEvents(const AnimationEventConsumerId consumer,
                                                                 const std::span<AnimationEventOccurrence> output, std::uint32_t &written) {
        if (const auto owner = Owner(state_.get()); owner.HasError())
            return owner;
        if (state_->candidate.tick.IsValid())
            return {GraphInstanceFailure::StateInvalid};
        return Detail::DrainClipNotifyQueue(*state_, consumer, output, written);
    }

    /** @copydoc AnimationGraphInstance::CopyBlendMembers */
    GraphInstanceOutcome AnimationGraphInstance::CopyBlendMembers(const PoseHandle &publication,
                                                                  std::span<GraphBlendMemberObservation> output,
                                                                  std::uint32_t &written) const {
        written = 0;
        if (const auto resident = ResidentPublication(state_.get(), publication); resident.HasError())
            return resident;
        const auto &members = state_->blends.published[publication.slot.index];
        if (output.size() < members.size())
            return {GraphInstanceFailure::LimitExceeded};
        std::ranges::copy(members, output.begin());
        written = static_cast<std::uint32_t>(members.size());
        return {};
    }

    /** @copydoc AnimationGraphInstance::CopyActionSlots */
    GraphInstanceOutcome AnimationGraphInstance::CopyActionSlots(const PoseHandle &publication,
                                                                 std::span<GraphActionSlotObservation> output,
                                                                 std::uint32_t &written) const {
        written = 0;
        if (const auto resident = ResidentPublication(state_.get(), publication); resident.HasError())
            return resident;
        const auto &values = state_->actions.published[publication.slot.index];
        if (output.size() < values.size())
            return {GraphInstanceFailure::LimitExceeded};
        std::ranges::copy(values, output.begin());
        written = static_cast<std::uint32_t>(values.size());
        return {};
    }

    /** @copydoc AnimationGraphInstance::CopyActionCompletions */
    GraphInstanceOutcome AnimationGraphInstance::CopyActionCompletions(const PoseHandle &publication,
                                                                       std::span<GraphActionObservation> output,
                                                                       std::uint32_t &written) const {
        written = 0;
        if (const auto resident = ResidentPublication(state_.get(), publication); resident.HasError())
            return resident;
        const auto count = state_->actions.completionCounts[publication.slot.index];
        if (output.size() < count)
            return {GraphInstanceFailure::LimitExceeded};
        std::copy_n(state_->actions.completions[publication.slot.index].begin(), count, output.begin());
        written = count;
        return {};
    }

    /** @copydoc AnimationGraphInstance::CopyPose */
    GraphInstanceOutcome AnimationGraphInstance::CopyPose(const PoseHandle &pose, const std::span<Math::Transform> output) const {
        if (const auto resident = ResidentPublication(state_.get(), pose); resident.HasError())
            return resident;
        if (output.size() != state_->program->SkeletonBinding().joints)
            return {GraphInstanceFailure::LimitExceeded};
        std::ranges::copy(state_->published.poses[pose.slot.index], output.begin());
        return {};
    }

    /** @copydoc AnimationGraphInstance::JointModelTransform */
    Result<Math::Mat4> AnimationGraphInstance::JointModelTransform(const PoseHandle &pose, const JointId joint) const {
        if (const auto resident = ResidentPublication(state_.get(), pose); resident.HasError())
            return Result<Math::Mat4>::Failure(DescribeGraphInstanceFailure(resident));
        return ReadJointModel(*state_->skeleton, state_->published.poses[pose.slot.index], joint);
    }

    /** @copydoc AnimationGraphInstance::SocketModelTransform */
    Result<Math::Mat4> AnimationGraphInstance::SocketModelTransform(const PoseHandle &pose, const SkeletonSocketId socket) const {
        if (const auto resident = ResidentPublication(state_.get(), pose); resident.HasError())
            return Result<Math::Mat4>::Failure(DescribeGraphInstanceFailure(resident));
        const auto *metadata = state_->skeleton->FindSocket(socket);
        if (!metadata)
            return Result<Math::Mat4>::Failure(MakeError(AnimationErrors::PoseSocketMissing));

        const auto joint = ReadJointModel(*state_->skeleton, state_->published.poses[pose.slot.index], metadata->joint);
        if (joint.HasError())
            return joint;
        const auto offset = metadata->localTransform.TryToMatrix();
        if (offset.HasError())
            return Result<Math::Mat4>::Failure(MakeError(AnimationErrors::PoseTransformInvalid));
        const auto model = Math::Multiply(joint.Value(), offset.Value());
        if (!Math::IsFinite(model))
            return Result<Math::Mat4>::Failure(MakeError(AnimationErrors::PoseTransformInvalid));
        return Result<Math::Mat4>::Success(model);
    }

    /** @copydoc AnimationGraphInstance::Publication */
    GraphInstancePublication AnimationGraphInstance::Publication() const noexcept {
        if (!state_ || state_->ownerThread != std::this_thread::get_id())
            return {};
        return state_->published.publication;
    }

    /** @copydoc AnimationGraphInstance::Shutdown */
    GraphInstanceOutcome AnimationGraphInstance::Shutdown() {
        if (const auto owner = Owner(state_.get()); owner.HasError())
            return owner;
        state_->closed = true;
        Detail::ShutdownActions(*state_);
        std::ranges::fill(state_->queuedParameters, std::nullopt);
        state_->candidate.tick = {};
        state_->candidate.cancellation = {};
        state_->candidate.eventCount = 0;
        state_->candidate.commitArmed = false;
        return {};
    }
}  // namespace Horo::Animation
