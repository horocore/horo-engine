#include "Horo/Runtime/Ui/UiLayout.h"

#include "Horo/Runtime/Ui/UiErrors.h"
#include "UiCpuWorkProbe.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <new>
#include <ranges>
#include <utility>
#include <vector>

namespace Horo::Runtime::Ui {
    namespace {
        constexpr std::uint32_t NoParent = std::numeric_limits<std::uint32_t>::max();

        template <typename T = void> [[nodiscard]] Result<T> Failure(const ErrorCodeDescriptor &descriptor) {
            return Result<T>::Failure(MakeError(descriptor));
        }

        /** @brief Reports the element under evaluation without changing the canonical failure. */
        template <typename T = void>
        [[nodiscard]] Result<T> ElementLayoutFailure(const UiLayoutUpdateRequest &request, const UiElementHandle element, Error error) {
            if (request.failedElement)
                *request.failedElement = element;
            return Result<T>::Failure(std::move(error));
        }

        /** @brief Accumulates inert candidate evidence without changing layout admission or dirty state. */
        void AddCause(UiLayoutWork &work, const UiLayoutWorkCause cause) noexcept {
            work.causes = static_cast<UiLayoutWorkCause>(static_cast<std::uint16_t>(work.causes) | static_cast<std::uint16_t>(cause));
        }

        [[nodiscard]] bool IsDirtyKind(const UiLayoutDirtyKind kind) noexcept {
            return kind >= UiLayoutDirtyKind::Arrange && kind <= UiLayoutDirtyKind::All;
        }

        /** @brief Fences dirty publication to the layout owner's exact retained document identity. */
        [[nodiscard]] Result<void> ValidateLayoutOwner(const UiElementTree &tree, const UiLayoutEngineDescriptor &owner) {
            if (tree.Instance() != owner.instance || tree.Canvas() != owner.canvas || tree.SourceDocument() != owner.document)
                return Failure(UiErrors::HandleOwnerMismatch);
            return Result<void>::Success();
        }

        /** @brief Rejects malformed or foreign-generation dirties before candidate queue mutation. */
        [[nodiscard]] Result<void> ValidateInvalidation(const UiElementTree &tree, const UiLayoutInvalidation &item) {
            if (!item.tree.IsValid() || !IsDirtyKind(item.kind))
                return Failure(UiErrors::LayoutInvalid);
            if (item.tree != tree.Revision())
                return Failure(UiErrors::RevisionStale);
            if (item.kind != UiLayoutDirtyKind::All) {
                if (const auto element = tree.Get(item.element); element.HasError())
                    return Result<void>::Failure(element.ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Validates a bounded dirty span without touching queue state. */
        [[nodiscard]] Result<void> ValidateInvalidations(const UiElementTree &tree, const std::span<const UiLayoutInvalidation> items) {
            for (const auto &item : items)
                if (const auto valid = ValidateInvalidation(tree, item); valid.HasError())
                    return valid;
            return Result<void>::Success();
        }

        /** @brief Coalesces validated work in preallocated scratch; callers publish only after complete capacity admission. */
        [[nodiscard]] Result<void> MergeInvalidations(std::vector<UiLayoutInvalidation> &candidate,
                                                      const std::span<const UiLayoutInvalidation> items, const std::size_t capacity) {
            if (std::ranges::find(candidate, UiLayoutDirtyKind::All, &UiLayoutInvalidation::kind) != candidate.end())
                return Result<void>::Success();
            // A full pass subsumes the entire validated batch, regardless of its position in the producer's list.
            if (const auto all = std::ranges::find(items, UiLayoutDirtyKind::All, &UiLayoutInvalidation::kind); all != items.end()) {
                candidate.clear();
                candidate.push_back(*all);
                return Result<void>::Success();
            }
            for (const auto &item : items) {
                if (const auto existing = std::ranges::find(candidate, item.element, &UiLayoutInvalidation::element);
                    existing != candidate.end()) {
                    existing->kind = std::max(existing->kind, item.kind);
                    continue;
                }
                if (candidate.size() == capacity)
                    return Failure(UiErrors::CapacityExceeded);
                candidate.push_back(item);
            }
            return Result<void>::Success();
        }

    }  // namespace

    struct UiLayoutSnapshot::Storage final {
        mutable std::atomic<std::uint64_t> leases{};
        UiLayoutSnapshotDescriptor descriptor;
        std::vector<UiLayoutRecord> records;
        std::vector<std::uint32_t> recordLookup;

        explicit Storage(const std::uint32_t capacity) {
            records.reserve(capacity);
            recordLookup.reserve(capacity);
        }
    };

    struct UiLayoutEngine::Storage final {
        struct Node final {
            UiElementHandle element;
            std::uint32_t parent{NoParent};
            std::uint32_t firstChild{};
            std::uint32_t childCount{};
            UiLayoutConstraints constraints;
            UiLayoutMeasurement measurement;
            UiLogicalRect assignedContent;
            UiLayoutArrangement arrangement;
            UiLayoutWork work;
            bool measureDirty{true};
            bool arrangeDirty{true};
        };

        struct PublishedState final {
            UiLayoutSourceRevisions sources;
            UiLayoutConstraints rootConstraints;
            UiLogicalRect rootContent;
            UiCanvasScaleFactor fontScale;
            UiInteractionRevision interaction;
            UiLayoutInlineDirection inlineDirection{};
        };

        UiLayoutEngineDescriptor descriptor;
        UiCpuWorkStatistics cpuWork{descriptor.measureCpuWork};
        UiLayoutEngineState lifecycle{UiLayoutEngineState::Active};
        std::vector<Node> activeNodes;

        struct TreeCandidate final {
            std::vector<Node> nodes;
            std::vector<std::uint32_t> children;
            std::vector<std::uint32_t> lookup;
        };

        TreeCandidate candidateTree;

        std::vector<std::uint32_t> activeChildren;
        std::vector<UiElementHandle> traversalScratch;
        std::vector<UiElementHandle> childHandleScratch;
        std::vector<UiLayoutConstraints> constraintScratch;
        std::vector<UiLayoutChildMeasurement> measurementScratch;
        std::vector<UiLogicalRect> rectangleScratch;
        std::vector<UiLayoutChildPlacement> placementScratch;
        std::vector<UiLayoutLine> lineScratch;
        std::vector<UiLayoutInvalidation> invalidations;
        std::vector<UiLayoutInvalidation> invalidationScratch;
        std::vector<std::shared_ptr<UiLayoutSnapshot::Storage>> slots;
        std::shared_ptr<UiLayoutSnapshot::Storage> current;
        std::size_t nextSlot{};
        PublishedState published;
        bool prepared{};
        std::uint64_t reservationSequence{};
        UiInteractionRevision reservedInteraction;
        UiInteractionRevision lastIssued;

        struct Reservation final {
            explicit Reservation(Storage &owner) noexcept : owner(owner) {
                owner.prepared = true;
            }

            ~Reservation() {
                if (!retained)
                    owner.prepared = false;
            }

            Reservation(const Reservation &) = delete;
            Reservation &operator=(const Reservation &) = delete;
            Storage &owner;
            bool retained{};
        };

        explicit Storage(const UiLayoutEngineDescriptor &source)
            : descriptor(source), published{.interaction = source.initialInteractionRevision} {
            activeNodes.reserve(source.elementCapacity);
            candidateTree.nodes.reserve(source.elementCapacity);
            activeChildren.reserve(source.elementCapacity - 1);
            candidateTree.children.reserve(source.elementCapacity - 1);
            candidateTree.lookup.reserve(source.elementCapacity);
            traversalScratch.reserve(source.elementCapacity);
            childHandleScratch.reserve(source.elementCapacity);
            constraintScratch.reserve(source.elementCapacity);
            measurementScratch.reserve(source.elementCapacity);
            rectangleScratch.reserve(source.elementCapacity);
            placementScratch.reserve(source.elementCapacity);
            lineScratch.reserve(source.elementCapacity);
            invalidations.reserve(source.invalidationCapacity);
            invalidationScratch.reserve(source.invalidationCapacity);
            slots.reserve(source.concurrentSnapshots);
            for (std::uint32_t index = 0; index < source.concurrentSnapshots; ++index)
                slots.push_back(std::make_shared<UiLayoutSnapshot::Storage>(source.elementCapacity));
        }

        Storage(const Storage &) = delete;
        Storage &operator=(const Storage &) = delete;
        Storage(Storage &&) = delete;
        Storage &operator=(Storage &&) = delete;

        ~Storage() {
            ReleaseCurrent();
        }

        [[nodiscard]] std::uint32_t FindCandidate(const UiElementHandle element) const noexcept {
            const auto found = std::ranges::lower_bound(candidateTree.lookup, element, {}, [this](const std::uint32_t index) {
                return candidateTree.nodes[index].element;
            });
            return found != candidateTree.lookup.end() && candidateTree.nodes[*found].element == element ? *found : NoParent;
        }

        [[nodiscard]] Result<void> BuildTopology(const UiElementTree &tree) {
            traversalScratch.resize(descriptor.elementCapacity);
            const auto preorder = tree.Preorder(traversalScratch);
            if (preorder.HasError())
                return Result<void>::Failure(preorder.ErrorValue());
            traversalScratch.resize(preorder.Value());
            if (traversalScratch.empty() || traversalScratch.size() > descriptor.elementCapacity)
                return Failure(UiErrors::CapacityExceeded);

            candidateTree.nodes.clear();
            candidateTree.children.clear();
            candidateTree.lookup.clear();
            candidateTree.nodes.resize(traversalScratch.size());
            candidateTree.lookup.resize(traversalScratch.size());
            for (std::uint32_t index = 0; index < traversalScratch.size(); ++index) {
                candidateTree.nodes[index].element = traversalScratch[index];
                candidateTree.lookup[index] = index;
            }
            std::ranges::sort(candidateTree.lookup, {}, [this](const std::uint32_t index) {
                return candidateTree.nodes[index].element;
            });

            // Children writes only its returned prefix. Size the writable scratch once for the whole traversal.
            childHandleScratch.resize(traversalScratch.size());
            for (std::uint32_t index = 0; index < candidateTree.nodes.size(); ++index) {
                const auto record = tree.Get(candidateTree.nodes[index].element);
                if (record.HasError())
                    return Result<void>::Failure(record.ErrorValue());
                if (record.Value().parent.IsValid()) {
                    const auto parent = FindCandidate(record.Value().parent);
                    if (parent == NoParent || parent >= index)
                        return Failure(UiErrors::ElementTreeInvalid);
                    candidateTree.nodes[index].parent = parent;
                }

                const auto children = tree.Children(candidateTree.nodes[index].element, childHandleScratch);
                if (children.HasError())
                    return Result<void>::Failure(children.ErrorValue());
                candidateTree.nodes[index].firstChild = static_cast<std::uint32_t>(candidateTree.children.size());
                candidateTree.nodes[index].childCount = static_cast<std::uint32_t>(children.Value());
                for (const auto child : std::span<const UiElementHandle>{childHandleScratch}.first(children.Value())) {
                    const auto childIndex = FindCandidate(child);
                    if (childIndex == NoParent)
                        return Failure(UiErrors::ElementTreeInvalid);
                    candidateTree.children.push_back(childIndex);
                }
            }
            return Result<void>::Success();
        }

        void MarkAll(const UiLayoutWorkCause cause) noexcept {
            for (auto &node : candidateTree.nodes) {
                node.measureDirty = true;
                node.arrangeDirty = true;
                AddCause(node.work, cause);
            }
        }

        void MarkMeasureDirtyToRoot(std::uint32_t index, const UiLayoutWorkCause cause) noexcept {
            while (index != NoParent) {
                candidateTree.nodes[index].measureDirty = true;
                candidateTree.nodes[index].arrangeDirty = true;
                AddCause(candidateTree.nodes[index].work, cause);
                index = candidateTree.nodes[index].parent;
                if (index != NoParent)
                    AddCause(candidateTree.nodes[index].work, UiLayoutWorkCause::AncestorMeasure);
            }
        }

        /** @brief Marks direct consumers and their ancestors in one reverse-preorder pass. */
        void MarkFontScaleChanges() noexcept {
            for (auto &node : candidateTree.nodes | std::views::reverse) {
                if (node.measurement.dependsOnFontScale)
                    AddCause(node.work, UiLayoutWorkCause::FontScale);
                if (!node.work.HasCause(UiLayoutWorkCause::FontScale))
                    continue;
                node.measureDirty = true;
                node.arrangeDirty = true;
                if (node.parent != NoParent) {
                    auto &parent = candidateTree.nodes[node.parent];
                    AddCause(parent.work, UiLayoutWorkCause::FontScale);
                    AddCause(parent.work, UiLayoutWorkCause::AncestorMeasure);
                }
            }
        }

        [[nodiscard]] Result<void> ApplyInvalidations(const UiRuntimeTreeRevision treeRevision) {
            for (const auto &invalidation : invalidations) {
                if (!IsDirtyKind(invalidation.kind) || !invalidation.tree.IsValid())
                    return Failure(UiErrors::LayoutInvalid);
                if (invalidation.tree != treeRevision)
                    return Failure(UiErrors::LayoutSourceStale);
                if (invalidation.kind == UiLayoutDirtyKind::All || invalidation.kind == UiLayoutDirtyKind::Structure) {
                    MarkAll(UiLayoutWorkCause::ExplicitInvalidation);
                    for (auto &node : candidateTree.nodes)
                        node.work.invalidation = invalidation.kind;
                    continue;
                }
                auto index = FindCandidate(invalidation.element);
                if (index == NoParent)
                    return Failure(UiErrors::LayoutSourceStale);
                candidateTree.nodes[index].arrangeDirty = true;
                AddCause(candidateTree.nodes[index].work, UiLayoutWorkCause::ExplicitInvalidation);
                auto &admitted = candidateTree.nodes[index].work.invalidation;
                admitted = admitted ? std::max(*admitted, invalidation.kind) : invalidation.kind;
                if (invalidation.kind == UiLayoutDirtyKind::Measure) {
                    candidateTree.nodes[index].measureDirty = true;
                    index = candidateTree.nodes[index].parent;
                    if (index != NoParent)
                        MarkMeasureDirtyToRoot(index, UiLayoutWorkCause::AncestorMeasure);
                }
            }
            return Result<void>::Success();
        }

        std::span<const UiElementHandle> ChildHandles(const Node &node) {
            childHandleScratch.resize(node.childCount);
            for (std::uint32_t offset = 0; offset < node.childCount; ++offset)
                childHandleScratch[offset] = candidateTree.nodes[candidateTree.children[node.firstChild + offset]].element;
            return {childHandleScratch.data(), node.childCount};
        }

        std::span<const UiLayoutChildMeasurement> ChildMeasurements(const Node &node) {
            measurementScratch.resize(node.childCount);
            for (std::uint32_t offset = 0; offset < node.childCount; ++offset) {
                const auto &child = candidateTree.nodes[candidateTree.children[node.firstChild + offset]];
                measurementScratch[offset] = {child.element, child.measurement};
            }
            return {measurementScratch.data(), node.childCount};
        }

        [[nodiscard]] Result<void> ResolveConstraints(const UiLayoutUpdateRequest &request) {
            for (Node &node : candidateTree.nodes) {
                if (!node.measureDirty || node.childCount == 0)
                    continue;
                constraintScratch.resize(node.childCount);
                ++node.work.constraintResolutions;
                const UiLayoutChildConstraintRequest childRequest{node.element, node.constraints, ChildHandles(node)};
                if (const auto resolved = request.evaluator->ResolveChildConstraints(childRequest, constraintScratch); resolved.HasError())
                    return ElementLayoutFailure(request, node.element, resolved.ErrorValue());
                for (std::uint32_t offset = 0; offset < node.childCount; ++offset) {
                    auto &child = candidateTree.nodes[candidateTree.children[node.firstChild + offset]];
                    if (!constraintScratch[offset].IsValid())
                        return ElementLayoutFailure(request, child.element, MakeError(UiErrors::LayoutInvalid));
                    if (child.constraints != constraintScratch[offset]) {
                        child.constraints = constraintScratch[offset];
                        AddCause(child.work, UiLayoutWorkCause::InheritedConstraints);
                        child.measureDirty = true;
                        child.arrangeDirty = true;
                    }
                }
            }
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> MeasureNodes(const UiLayoutUpdateRequest &request, const bool remeasure) {
            for (std::size_t position = candidateTree.nodes.size(); position > 0; --position) {
                auto &node = candidateTree.nodes[position - 1];
                if (!node.measureDirty)
                    continue;
                ++node.work.measurements;
                if (remeasure)
                    ++node.work.remeasurements;
                const UiLayoutMeasureRequest measureRequest{node.element, node.constraints, ChildMeasurements(node), remeasure,
                                                            request.fontScale};
                const auto measured = request.evaluator->Measure(measureRequest);
                if (measured.HasError())
                    return ElementLayoutFailure(request, node.element, measured.ErrorValue());
                if (!measured.Value().IsValid(node.constraints))
                    return ElementLayoutFailure(request, node.element, MakeError(UiErrors::LayoutInvalid));
                if (node.measurement != measured.Value()) {
                    node.arrangeDirty = true;
                    AddCause(node.work, UiLayoutWorkCause::MeasurementChanged);
                }
                node.measurement = measured.Value();
                node.measureDirty = false;
            }
            return Result<void>::Success();
        }

        [[nodiscard]] Result<bool> ArrangeNodes(const UiLayoutUpdateRequest &request, const bool remeasure) {
            bool needsRemeasure = false;
            for (Node &node : candidateTree.nodes) {
                if (!node.arrangeDirty)
                    continue;
                rectangleScratch.resize(node.childCount);
                placementScratch.resize(node.childCount);
                lineScratch.resize(node.childCount);
                ++node.work.arrangements;
                const UiLayoutArrangeRequest
                    arrangeRequest{node.element, node.assignedContent,        node.measurement,       ChildMeasurements(node),
                                   remeasure,    std::span{placementScratch}, std::span{lineScratch}, request.inlineDirection};
                const auto arranged = request.evaluator->Arrange(arrangeRequest, rectangleScratch);
                if (arranged.HasError())
                    return ElementLayoutFailure<bool>(request, node.element, arranged.ErrorValue());
                if (!arranged.Value().IsValid())
                    return ElementLayoutFailure<bool>(request, node.element, MakeError(UiErrors::LayoutInvalid));
                const auto invalid = std::ranges::find_if_not(rectangleScratch, &UiLogicalRect::IsValid);
                if (invalid != rectangleScratch.end()) {
                    const auto offset = static_cast<std::size_t>(invalid - rectangleScratch.begin());
                    const auto &child = candidateTree.nodes[candidateTree.children[node.firstChild + offset]];
                    return ElementLayoutFailure<bool>(request, child.element, MakeError(UiErrors::LayoutInvalid));
                }
                node.arrangement = arranged.Value();
                node.arrangeDirty = false;
                for (std::uint32_t offset = 0; offset < node.childCount; ++offset) {
                    auto &child = candidateTree.nodes[candidateTree.children[node.firstChild + offset]];
                    if (child.assignedContent == rectangleScratch[offset])
                        continue;
                    const auto previousAssignment = child.assignedContent;
                    child.assignedContent = rectangleScratch[offset];
                    child.arrangeDirty = true;
                    AddCause(child.work, UiLayoutWorkCause::ParentAssignment);
                    const bool dependent =
                        (child.measurement.dependsOnParentWidth && previousAssignment.extent.width != child.assignedContent.extent.width) ||
                        (child.measurement.dependsOnParentHeight &&
                         previousAssignment.extent.height != child.assignedContent.extent.height);
                    if (dependent) {
                        MarkMeasureDirtyToRoot(candidateTree.children[node.firstChild + offset], UiLayoutWorkCause::ParentDependency);
                        needsRemeasure = true;
                    }
                }
            }
            return Result<bool>::Success(needsRemeasure);
        }

        [[nodiscard]] Result<bool> EvaluatePass(const UiLayoutUpdateRequest &request, const bool remeasure) {
            candidateTree.nodes.front().constraints = request.rootConstraints;
            candidateTree.nodes.front().assignedContent = request.rootContent;
            if (const auto resolved = ResolveConstraints(request); resolved.HasError())
                return Result<bool>::Failure(resolved.ErrorValue());
            if (const auto measured = MeasureNodes(request, remeasure); measured.HasError())
                return Result<bool>::Failure(measured.ErrorValue());
            return ArrangeNodes(request, remeasure);
        }

        /** @brief Reuses measurements across reading-direction changes, which only affect arrangement. */
        void ReuseTopology(const UiLayoutInlineDirection direction) {
            candidateTree.nodes = activeNodes;
            candidateTree.children = activeChildren;
            for (auto &node : candidateTree.nodes) {
                node.work = {};
                if (published.inlineDirection != direction) {
                    node.arrangeDirty = true;
                    AddCause(node.work, UiLayoutWorkCause::RootInputs);
                }
            }
        }

        [[nodiscard]] Result<void> PrepareCandidate(const UiElementTree &tree, const UiLayoutUpdateRequest &request,
                                                    const bool topologyChanged, const bool rootChanged, const bool sourcesChanged) {
            if (topologyChanged) {
                if (const auto topology = BuildTopology(tree); topology.HasError())
                    return topology;
                MarkAll(UiLayoutWorkCause::Topology);
            } else {
                ReuseTopology(request.inlineDirection);
            }
            if (rootChanged)
                MarkAll(UiLayoutWorkCause::RootInputs);
            else if (!topologyChanged && current && published.fontScale != request.fontScale)
                MarkFontScaleChanges();
            if (sourcesChanged && invalidations.empty() && (!current || published.sources != request.sources))
                MarkAll(UiLayoutWorkCause::SourceRevision);
            return ApplyInvalidations(request.sources.tree);
        }

        [[nodiscard]] Result<void> EvaluateCandidate(const UiLayoutUpdateRequest &request) {
            const auto firstPass = EvaluatePass(request, false);
            if (firstPass.HasError())
                return Result<void>::Failure(firstPass.ErrorValue());
            if (!firstPass.Value())
                return Result<void>::Success();
            const auto secondPass = EvaluatePass(request, true);
            if (secondPass.HasError())
                return Result<void>::Failure(secondPass.ErrorValue());
            return secondPass.Value() ? Failure(UiErrors::LayoutNonConvergent) : Result<void>::Success();
        }

        [[nodiscard]] std::shared_ptr<UiLayoutSnapshot::Storage> TryAcquire() noexcept {
            std::size_t offset = 0;
            while (offset < slots.size()) {
                const auto index = (nextSlot + offset) % slots.size();
                if (std::uint64_t expected{}; !slots[index]->leases.compare_exchange_strong(expected, 1)) {
                    ++offset;
                    continue;
                }
                nextSlot = (index + 1) % slots.size();
                return slots[index];
            }
            return {};
        }

        /** @brief Validates the complete actual request before preparing any candidate state. */
        [[nodiscard]] Result<void> ValidateRequest(const UiElementTree &tree, const UiLayoutUpdateRequest &request) const {
            if (!request.sources.IsValid() || !request.rootConstraints.IsValid() || !request.rootContent.IsValid() ||
                !request.fontScale.IsValid() || request.inlineDirection > UiLayoutInlineDirection::RightToLeft ||
                request.evaluator == nullptr)
                return Failure<void>(UiErrors::LayoutInvalid);
            if (tree.State() != UiElementTreeState::Active || tree.Instance() != descriptor.instance ||
                tree.Canvas() != descriptor.canvas || tree.SourceDocument() != descriptor.document ||
                tree.SourceDocumentRevision() != request.sources.document || tree.Revision() != request.sources.tree ||
                tree.Size() > descriptor.elementCapacity)
                return Failure<void>(UiErrors::LayoutSourceStale);
            return Result<void>::Success();
        }

        /** @brief Distinguishes reused publications from any source, root or primary-reservation change. */
        [[nodiscard]] bool HasSourceChanges(const UiLayoutUpdateRequest &request,
                                            const UiInteractionRevision exactInteraction) const noexcept {
            return !current || published.sources != request.sources || published.rootConstraints != request.rootConstraints ||
                   published.rootContent != request.rootContent || published.fontScale != request.fontScale ||
                   published.inlineDirection != request.inlineDirection ||
                   (exactInteraction.IsValid() && exactInteraction != published.interaction);
        }

        [[nodiscard]] Result<std::shared_ptr<UiLayoutSnapshot::Storage>> BuildSnapshot(const UiLayoutUpdateRequest &request,
                                                                                       const UiInteractionRevision exactInteraction) {
            UiInteractionRevision publication = descriptor.initialInteractionRevision;
            if (exactInteraction.IsValid()) {
                if (lastIssued.IsValid() && exactInteraction <= lastIssued)
                    return Failure<std::shared_ptr<UiLayoutSnapshot::Storage>>(UiErrors::LayoutSourceStale);
                publication = exactInteraction;
            } else if (lastIssued.IsValid()) {
                auto next = lastIssued.Next();
                if (next.HasError())
                    return Result<std::shared_ptr<UiLayoutSnapshot::Storage>>::Failure(next.ErrorValue());
                publication = next.Value();
            }
            auto slot = TryAcquire();
            if (!slot)
                return Failure<std::shared_ptr<UiLayoutSnapshot::Storage>>(UiErrors::LayoutSnapshotStorageExhausted);
            lastIssued = publication;
            reservedInteraction = publication;
            slot->descriptor = {descriptor.instance, descriptor.canvas, descriptor.document,    request.sources,
                                publication,         request.fontScale, request.inlineDirection};
            slot->records.resize(candidateTree.nodes.size());
            slot->recordLookup.resize(candidateTree.nodes.size());
            for (std::uint32_t index = 0; index < candidateTree.nodes.size(); ++index) {
                const auto &node = candidateTree.nodes[index];
                slot->records[index] = {node.element, node.measurement, node.arrangement, node.constraints, node.work};
                slot->recordLookup[index] = index;
            }
            std::ranges::sort(slot->recordLookup, {}, [&records = slot->records](const std::uint32_t index) {
                return records[index].element;
            });

            return Result<std::shared_ptr<UiLayoutSnapshot::Storage>>::Success(std::move(slot));
        }

        void ReleaseCurrent() noexcept {
            if (current) {
                current->leases.fetch_sub(1);
                current.reset();
            }
        }
    };

    /** @copydoc UiLayoutSnapshot::UiLayoutSnapshot */
    UiLayoutSnapshot::UiLayoutSnapshot(std::shared_ptr<const Storage> storage) noexcept : storage_(std::move(storage)) {}

    /** @copydoc UiLayoutSnapshot::~UiLayoutSnapshot */
    UiLayoutSnapshot::~UiLayoutSnapshot() {
        Release();
    }

    /** @copydoc UiLayoutSnapshot::UiLayoutSnapshot */
    UiLayoutSnapshot::UiLayoutSnapshot(const UiLayoutSnapshot &other) noexcept : storage_(other.storage_) {
        Retain();
    }

    /** @copydoc UiLayoutSnapshot::operator= */
    UiLayoutSnapshot &UiLayoutSnapshot::operator=(const UiLayoutSnapshot &other) noexcept {
        if (this != &other) {
            Release();
            storage_ = other.storage_;
            Retain();
        }
        return *this;
    }

    /** @copydoc UiLayoutSnapshot::UiLayoutSnapshot */
    UiLayoutSnapshot::UiLayoutSnapshot(UiLayoutSnapshot &&other) noexcept : storage_(std::move(other.storage_)) {}

    /** @copydoc UiLayoutSnapshot::operator= */
    UiLayoutSnapshot &UiLayoutSnapshot::operator=(UiLayoutSnapshot &&other) noexcept {
        if (this != &other) {
            Release();
            storage_ = std::move(other.storage_);
        }
        return *this;
    }

    /** @copydoc UiLayoutSnapshot::Retain */
    void UiLayoutSnapshot::Retain() const noexcept {
        if (storage_)
            storage_->leases.fetch_add(1);
    }

    /** @copydoc UiLayoutSnapshot::Release */
    void UiLayoutSnapshot::Release() noexcept {
        if (storage_) {
            storage_->leases.fetch_sub(1);
            storage_.reset();
        }
    }

    /** @copydoc UiLayoutSnapshot::Descriptor */
    const UiLayoutSnapshotDescriptor &UiLayoutSnapshot::Descriptor() const noexcept {
        static const UiLayoutSnapshotDescriptor empty{};
        return storage_ ? storage_->descriptor : empty;
    }

    /** @copydoc UiLayoutSnapshot::Records */
    std::span<const UiLayoutRecord> UiLayoutSnapshot::Records() const noexcept {
        return storage_ ? std::span<const UiLayoutRecord>{storage_->records} : std::span<const UiLayoutRecord>{};
    }

    /** @copydoc UiLayoutSnapshot::Get */
    Result<UiLayoutRecord> UiLayoutSnapshot::Get(const UiElementHandle element) const {
        if (!storage_ || !element.IsValid())
            return Failure<UiLayoutRecord>(UiErrors::LayoutInvalid);
        const auto found = std::ranges::lower_bound(storage_->recordLookup, element, {}, [this](const std::uint32_t index) {
            return storage_->records[index].element;
        });
        if (found == storage_->recordLookup.end() || storage_->records[*found].element != element)
            return Failure<UiLayoutRecord>(UiErrors::HandleStale);
        return Result<UiLayoutRecord>::Success(storage_->records[*found]);
    }

    /** @copydoc UiLayoutEngine::Create */
    Result<UiLayoutEngine> UiLayoutEngine::Create(const UiLayoutEngineDescriptor &descriptor) {
        if (!descriptor.IsValid())
            return Failure<UiLayoutEngine>(UiErrors::LayoutInvalid);
        try {
            return Result<UiLayoutEngine>::Success(UiLayoutEngine{std::make_shared<Storage>(descriptor)});
        } catch (const std::bad_alloc &) {
            return Failure<UiLayoutEngine>(UiErrors::CapacityExceeded);
        }
    }

    /** @copydoc UiLayoutEngine::UiLayoutEngine */
    UiLayoutEngine::UiLayoutEngine(std::shared_ptr<Storage> storage) noexcept : storage_(std::move(storage)) {}

    /** @copydoc UiLayoutEngine::~UiLayoutEngine */
    UiLayoutEngine::~UiLayoutEngine() {
        Shutdown();
    }

    /** @copydoc UiLayoutEngine::UiLayoutEngine */
    UiLayoutEngine::UiLayoutEngine(UiLayoutEngine &&) noexcept = default;

    /** @copydoc UiLayoutEngine::operator= */
    UiLayoutEngine &UiLayoutEngine::operator=(UiLayoutEngine &&other) noexcept {
        if (this != &other) {
            Shutdown();
            storage_ = std::move(other.storage_);
        }
        return *this;
    }

    /** @copydoc UiLayoutEngine::Invalidate */
    Result<void> UiLayoutEngine::Invalidate(const UiLayoutInvalidation &invalidation) const {
        if (!storage_ || storage_->lifecycle != UiLayoutEngineState::Active)
            return Failure(UiErrors::LayoutLifecycleUnavailable);
        if (storage_->prepared)
            return Failure(UiErrors::LayoutCandidateBusy);
        if (!invalidation.tree.IsValid() || !IsDirtyKind(invalidation.kind) ||
            (invalidation.kind != UiLayoutDirtyKind::All && !invalidation.element.IsValid()))
            return Failure(UiErrors::LayoutInvalid);
        if (const auto all = std::ranges::find(storage_->invalidations, UiLayoutDirtyKind::All, &UiLayoutInvalidation::kind);
            all != storage_->invalidations.end())
            return Result<void>::Success();
        if (invalidation.kind == UiLayoutDirtyKind::All) {
            storage_->invalidations.clear();
            storage_->invalidations.push_back(invalidation);
            return Result<void>::Success();
        }
        if (const auto existing = std::ranges::find_if(storage_->invalidations,
                                                       [&invalidation](const UiLayoutInvalidation &queued) {
            return queued.tree == invalidation.tree && queued.element == invalidation.element;
        });
            existing != storage_->invalidations.end()) {
            existing->kind = std::max(existing->kind, invalidation.kind);
            return Result<void>::Success();
        }
        if (storage_->invalidations.size() == storage_->descriptor.invalidationCapacity)
            return Failure(UiErrors::CapacityExceeded);
        storage_->invalidations.push_back(invalidation);
        return Result<void>::Success();
    }

    /** @copydoc UiLayoutEngine::InvalidateBatch */
    Result<void> UiLayoutEngine::InvalidateBatch(const UiElementTree &tree,
                                                 const std::span<const UiLayoutInvalidation> invalidations) const {
        if (!storage_ || storage_->lifecycle != UiLayoutEngineState::Active || tree.State() != UiElementTreeState::Active)
            return Failure(UiErrors::LayoutLifecycleUnavailable);
        if (storage_->prepared)
            return Failure(UiErrors::LayoutCandidateBusy);
        const auto &owner = storage_->descriptor;
        if (const auto valid = ValidateLayoutOwner(tree, owner); valid.HasError())
            return valid;
        if (invalidations.size() > MaximumUiStructuralCommands)
            return Failure(UiErrors::CapacityExceeded);
        if (const auto valid = ValidateInvalidations(tree, storage_->invalidations); valid.HasError())
            return valid;
        if (const auto valid = ValidateInvalidations(tree, invalidations); valid.HasError())
            return valid;

        auto &candidate = storage_->invalidationScratch;
        candidate = storage_->invalidations;
        if (const auto merged = MergeInvalidations(candidate, invalidations, owner.invalidationCapacity); merged.HasError())
            return merged;
        storage_->invalidations.swap(candidate);
        return Result<void>::Success();
    }

    /** @copydoc UiLayoutEngine::Prepare */
    Result<UiLayoutEngine::PreparedUpdate> UiLayoutEngine::Prepare(const UiElementTree &tree, const UiLayoutUpdateRequest &request) const {
        return PrepareInternal(tree, request, nullptr);
    }

    /** @copydoc UiLayoutEngine::PrepareDerived */
    Result<UiLayoutEngine::PreparedUpdate> UiLayoutEngine::PrepareDerived(const UiElementTree &tree, const UiLayoutUpdateRequest &request,
                                                                          const PreparedUpdate &primary) const {
        if (primary.owner_ == storage_ || primary.CanPublish(tree).HasError()) {
            if (request.failedElement)
                *request.failedElement = {};
            return Failure<PreparedUpdate>(UiErrors::LayoutSourceStale);
        }
        return PrepareInternal(tree, request, &primary);
    }

    /** @copydoc UiLayoutEngine::PrepareInternal */
    Result<UiLayoutEngine::PreparedUpdate> UiLayoutEngine::PrepareInternal(const UiElementTree &tree, const UiLayoutUpdateRequest &request,
                                                                           const PreparedUpdate *primary) const {
        if (request.failedElement)
            *request.failedElement = {};
        const auto owner = storage_;
        if (!owner)
            return Failure<PreparedUpdate>(UiErrors::LayoutLifecycleUnavailable);
        UiCpuWorkProbe work{owner->cpuWork};
        if (owner->lifecycle != UiLayoutEngineState::Active)
            return Failure<PreparedUpdate>(UiErrors::LayoutLifecycleUnavailable);
        if (owner->prepared)
            return Failure<PreparedUpdate>(UiErrors::LayoutCandidateBusy);
        if (owner->reservationSequence == std::numeric_limits<std::uint64_t>::max())
            return Failure<PreparedUpdate>(UiErrors::GenerationExhausted);
        ++owner->reservationSequence;
        const auto exactInteraction = primary ? primary->Candidate().Descriptor().interaction : UiInteractionRevision{};
        Storage::Reservation reservation{*owner};
        if (auto valid = owner->ValidateRequest(tree, request); valid.HasError())
            return Result<PreparedUpdate>::Failure(valid.ErrorValue());

        const auto treeIssuer = tree.IssuerPin();
        const auto admittedRoot = tree.Root();
        if (admittedRoot.HasError())
            return Failure<PreparedUpdate>(UiErrors::LayoutSourceStale);
        const bool topologyChanged = owner->activeNodes.empty() || owner->published.sources.tree != request.sources.tree;
        const bool rootChanged = owner->current && (owner->published.rootConstraints != request.rootConstraints ||
                                                    owner->published.rootContent != request.rootContent);
        const bool sourcesChanged = owner->HasSourceChanges(request, exactInteraction);
        if (!sourcesChanged && owner->invalidations.empty()) {
            owner->current->leases.fetch_add(1);
            owner->reservedInteraction = owner->published.interaction;
            reservation.retained = true;
            work.Succeed();
            return Result<PreparedUpdate>::Success(PreparedUpdate{owner, UiLayoutSnapshot{owner->current}, false, tree, request,
                                                                  primary ? primary->owner_ : nullptr,
                                                                  primary ? primary->owner_->reservationSequence : 0});
        }

        if (const auto prepared = owner->PrepareCandidate(tree, request, topologyChanged, rootChanged, sourcesChanged); prepared.HasError())
            return Result<PreparedUpdate>::Failure(prepared.ErrorValue());
        if (const auto evaluated = owner->EvaluateCandidate(request); evaluated.HasError())
            return Result<PreparedUpdate>::Failure(evaluated.ErrorValue());
        if (owner->lifecycle != UiLayoutEngineState::Active)
            return Failure<PreparedUpdate>(UiErrors::LayoutLifecycleUnavailable);
        if (const auto evaluatedRoot = tree.Root();
            evaluatedRoot.HasError() || evaluatedRoot.Value().handle != admittedRoot.Value().handle || tree.IssuerPin() != treeIssuer ||
            tree.State() != UiElementTreeState::Active || tree.Revision() != request.sources.tree ||
            tree.SourceDocumentRevision() != request.sources.document)
            return Failure<PreparedUpdate>(UiErrors::LayoutSourceStale);
        auto published = owner->BuildSnapshot(request, exactInteraction);
        if (published.HasError())
            return Result<PreparedUpdate>::Failure(published.ErrorValue());
        reservation.retained = true;
        work.Succeed();
        return Result<PreparedUpdate>::Success(PreparedUpdate{owner, UiLayoutSnapshot{std::move(published).Value()}, true, tree, request,
                                                              primary ? primary->owner_ : nullptr,
                                                              primary ? primary->owner_->reservationSequence : 0});
    }

    /** @copydoc UiLayoutEngine::PreparedUpdate::PreparedUpdate */
    UiLayoutEngine::PreparedUpdate::PreparedUpdate(std::shared_ptr<Storage> owner, UiLayoutSnapshot snapshot, const bool changes,
                                                   const UiElementTree &tree, const UiLayoutUpdateRequest &request,
                                                   std::shared_ptr<Storage> primaryIssuer, const std::uint64_t primaryReservation) noexcept
        : primaryIssuer_(std::move(primaryIssuer)), primaryReservation_(primaryReservation), owner_(std::move(owner)),
          snapshot_(std::move(snapshot)), treeIssuer_(tree.IssuerPin()), root_(snapshot_->Records().front().element),
          rootConstraints_(request.rootConstraints), rootContent_(request.rootContent), fontScale_(request.fontScale), changes_(changes) {}

    /** @copydoc UiLayoutEngine::PreparedUpdate::~PreparedUpdate */
    UiLayoutEngine::PreparedUpdate::~PreparedUpdate() {
        Abandon();
    }

    /** @copydoc UiLayoutEngine::PreparedUpdate::PreparedUpdate */
    UiLayoutEngine::PreparedUpdate::PreparedUpdate(PreparedUpdate &&other) noexcept
        : primaryIssuer_(std::move(other.primaryIssuer_)), primaryReservation_(other.primaryReservation_), owner_(std::move(other.owner_)),
          snapshot_(std::move(other.snapshot_)), treeIssuer_(std::move(other.treeIssuer_)), root_(other.root_),
          rootConstraints_(other.rootConstraints_), rootContent_(other.rootContent_), fontScale_(other.fontScale_),
          changes_(other.changes_) {}

    /** @copydoc UiLayoutEngine::PreparedUpdate::operator= */
    UiLayoutEngine::PreparedUpdate &UiLayoutEngine::PreparedUpdate::operator=(PreparedUpdate &&other) noexcept {
        if (this != &other) {
            Abandon();
            primaryIssuer_ = std::move(other.primaryIssuer_);
            primaryReservation_ = other.primaryReservation_;
            owner_ = std::move(other.owner_);
            snapshot_ = std::move(other.snapshot_);
            treeIssuer_ = std::move(other.treeIssuer_);
            root_ = other.root_;
            rootConstraints_ = other.rootConstraints_;
            rootContent_ = other.rootContent_;
            fontScale_ = other.fontScale_;
            changes_ = other.changes_;
        }
        return *this;
    }

    /** @copydoc UiLayoutEngine::PreparedUpdate::Abandon */
    void UiLayoutEngine::PreparedUpdate::Abandon() noexcept {
        if (owner_)
            owner_->prepared = false;
        snapshot_.reset();
        treeIssuer_.reset();
        owner_.reset();
        primaryIssuer_.reset();
    }

    /** @copydoc UiLayoutEngine::PreparedUpdate::Candidate */
    const UiLayoutSnapshot &UiLayoutEngine::PreparedUpdate::Candidate() const noexcept {
        return *snapshot_;
    }

    /** @copydoc UiLayoutEngine::PreparedUpdate::CanPublish */
    Result<void> UiLayoutEngine::PreparedUpdate::CanPublish(const UiElementTree &tree) const {
        if (!owner_ || !snapshot_ || !owner_->prepared || owner_->lifecycle != UiLayoutEngineState::Active)
            return Failure(UiErrors::LayoutLifecycleUnavailable);
        const auto &candidate = snapshot_->Descriptor();
        if (primaryIssuer_ && (!primaryIssuer_->prepared || primaryIssuer_->reservationSequence != primaryReservation_ ||
                               primaryIssuer_->reservedInteraction != candidate.interaction))
            return Failure(UiErrors::LayoutSourceStale);
        if (const auto root = tree.Root(); root.HasError() || root.Value().handle != root_ || tree.IssuerPin() != treeIssuer_ ||
                                           tree.State() != UiElementTreeState::Active || tree.Instance() != candidate.instance ||
                                           tree.Canvas() != candidate.canvas || tree.SourceDocument() != candidate.document ||
                                           tree.SourceDocumentRevision() != candidate.sources.document ||
                                           tree.Revision() != candidate.sources.tree)
            return Failure(UiErrors::LayoutSourceStale);
        return Result<void>::Success();
    }

    /** @copydoc UiLayoutEngine::PublishValidated */
    UiLayoutSnapshot UiLayoutEngine::PublishValidated(PreparedUpdate &&candidate) const noexcept {
        if (candidate.changes_) {
            storage_->ReleaseCurrent();
            storage_->current = std::const_pointer_cast<UiLayoutSnapshot::Storage>(candidate.snapshot_->storage_);
            storage_->current->leases.fetch_add(1);
            storage_->activeNodes.swap(storage_->candidateTree.nodes);
            storage_->activeChildren.swap(storage_->candidateTree.children);
            const auto &descriptor = candidate.snapshot_->Descriptor();
            storage_->published = {descriptor.sources,   candidate.rootConstraints_, candidate.rootContent_,
                                   candidate.fontScale_, descriptor.interaction,     descriptor.inlineDirection};
            storage_->invalidations.clear();
        }
        auto published = std::move(*candidate.snapshot_);
        candidate.Abandon();
        return published;
    }

    /** @copydoc UiLayoutEngine::Commit */
    Result<UiLayoutSnapshot> UiLayoutEngine::Commit(PreparedUpdate &&candidate, const UiElementTree &tree) const {
        if (candidate.owner_ != storage_)
            return Failure<UiLayoutSnapshot>(UiErrors::LayoutSourceStale);
        if (const auto admitted = candidate.CanPublish(tree); admitted.HasError())
            return Result<UiLayoutSnapshot>::Failure(admitted.ErrorValue());
        return Result<UiLayoutSnapshot>::Success(PublishValidated(std::move(candidate)));
    }

    /** @copydoc UiLayoutEngine::Update */
    Result<UiLayoutSnapshot> UiLayoutEngine::Update(const UiElementTree &tree, const UiLayoutUpdateRequest &request) const {
        auto candidate = Prepare(tree, request);
        if (candidate.HasError())
            return Result<UiLayoutSnapshot>::Failure(candidate.ErrorValue());
        return Commit(std::move(candidate).Value(), tree);
    }

    /** @copydoc UiLayoutEngine::BeginRetirement */
    Result<void> UiLayoutEngine::BeginRetirement() const {
        if (!storage_ || storage_->lifecycle != UiLayoutEngineState::Active)
            return Failure(UiErrors::LayoutLifecycleUnavailable);
        storage_->lifecycle = UiLayoutEngineState::Retiring;
        storage_->invalidations.clear();
        return Result<void>::Success();
    }

    /** @copydoc UiLayoutEngine::Shutdown */
    void UiLayoutEngine::Shutdown() const noexcept {
        if (!storage_ || storage_->lifecycle == UiLayoutEngineState::Stopped)
            return;
        storage_->lifecycle = UiLayoutEngineState::Stopped;
        storage_->invalidations.clear();
        // An evaluator may reenter Shutdown. Its bounded scratch references stay alive until preparation unwinds.
        if (!storage_->prepared) {
            storage_->activeNodes.clear();
            storage_->candidateTree.nodes.clear();
            storage_->activeChildren.clear();
            storage_->candidateTree.children.clear();
        }
        storage_->ReleaseCurrent();
    }

    /** @copydoc UiLayoutEngine::State */
    UiLayoutEngineState UiLayoutEngine::State() const noexcept {
        return storage_ ? storage_->lifecycle : UiLayoutEngineState::Stopped;
    }

    /** @copydoc UiLayoutEngine::CpuWorkStatistics */
    UiCpuWorkStatistics UiLayoutEngine::CpuWorkStatistics() const noexcept {
        return storage_ ? storage_->cpuWork : UiCpuWorkStatistics{};
    }

    /** @copydoc UiLayoutEngine::PublishedInteraction */
    UiInteractionRevision UiLayoutEngine::PublishedInteraction() const noexcept {
        return storage_ ? storage_->published.interaction : UiInteractionRevision{};
    }

    /** @copydoc UiLayoutEngine::IsDrained */
    bool UiLayoutEngine::IsDrained() const noexcept {
        if (!storage_)
            return true;
        return std::ranges::all_of(storage_->slots, [&storage = *storage_](const auto &slot) {
            const auto leases = slot->leases.load();
            return leases == 0 || (slot == storage.current && leases == 1);
        });
    }
}  // namespace Horo::Runtime::Ui
