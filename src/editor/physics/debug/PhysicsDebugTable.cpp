#include "PhysicsDebugTable.h"

#include "CharacterDebugTable.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <type_traits>
#include <utility>

namespace Horo::Editor {
    namespace {
        using Category = Physics::PhysicsDebugCategory;
        using Row = PhysicsDebugTableRow;

        /** @brief Index and generation are both required to identify a row within the displayed world. */
        std::string Slot(const auto &handle) {
            return handle.IsValid() ? std::format("{}.{}", handle.slot.index, handle.slot.generation) : "—";
        }

        /** @brief Localizable labels remain keys until the current frame is drawn. */
        const char *EventKey(Physics::PhysicsEventKind kind) noexcept {
            constexpr std::array keys{"begin", "persist", "end", "enter", "exit"};
            const auto index = static_cast<std::size_t>(kind);
            return index < keys.size() ? keys[index] : "invalid";
        }

        /** @brief Project only published values. No derived timing, sleeping state or query path is inferred. */
        Row Describe(const Physics::PhysicsDebugRecord &record, std::size_t index) {
            return std::visit([index]<typename T>(const T &entry) -> Row {
                if constexpr (std::is_same_v<T, Physics::PhysicsDebugBody>)
                    return {index, Slot(entry.body), "—", "body", {}};
                else if constexpr (std::is_same_v<T, Physics::PhysicsDebugShape>)
                    return {index, Slot(entry.shape), Slot(entry.body), "shape", {}};
                else if constexpr (std::is_same_v<T, Physics::PhysicsDebugContact>) {
                    const auto &event = entry.event;
                    return {index, Slot(event.pair.first.body), Slot(event.pair.second.body), EventKey(event.kind),
                            std::format("{} (+{})", event.contact.pointCount, event.contact.omittedPointCount)};
                } else if constexpr (std::is_same_v<T, Physics::PhysicsDebugConstraint>)
                    return {index, Slot(entry.constraint), std::format("{} / {}", Slot(entry.first), Slot(entry.second)), "constraint", {}};
                else if constexpr (std::is_same_v<T, Physics::PhysicsDebugBroadphase>)
                    return {index, Slot(entry.first), Slot(entry.second), "pair", {}};
                else if constexpr (std::is_same_v<T, Physics::PhysicsDebugQuery>) {
                    const float distance = entry.hit.distanceMeters;
                    if (!std::isfinite(distance) || distance < 0)
                        return {index, Slot(entry.hit.body), Slot(entry.hit.shape), "invalid", {}};
                    return {index, Slot(entry.hit.body), Slot(entry.hit.shape), "distance", std::format("{:.5g}", distance)};
                } else {
                    static_assert(std::is_same_v<T, Physics::PhysicsDebugPipeline>);
                    return {index, std::to_string(entry.appliedCommands), std::to_string(entry.eventCount), "dropped",
                            std::to_string(entry.droppedEventCount)};
                }
            }, record);
        }
    }  // namespace

    namespace {
        constexpr std::array Categories{Category::Body,       Category::Shape, Category::Contact, Category::Constraint,
                                        Category::Broadphase, Category::Query, Category::Pipeline};
        static_assert(Categories.size() == static_cast<std::size_t>(PhysicsPaneCategory::Character));
        static_assert(Categories.size() == Physics::PhysicsDebugCategoryCount);
    }  // namespace

    /** @copydoc PhysicsDebugTable::PhysicsDebugTable */
    PhysicsDebugTable::PhysicsDebugTable(std::shared_ptr<const Physics::PhysicsDebugSnapshot> snapshot, PhysicsPaneSection characters)
        : source_(std::move(snapshot)) {
        if (!source_)
            return;
        auto view = std::make_shared<PhysicsDebugPresentation>();
        view->stamp = {source_->World().Value(), source_->SimulationTick(), source_->PublicationRevision()};
        for (std::size_t i = 0; i < Categories.size(); ++i) {
            const auto evidence = source_->Evidence(Categories[i]);
            auto &section = view->sections[i];
            section.available = evidence.availability == Physics::PhysicsDebugAvailability::Available;
            section.truncated = evidence.truncated;
            section.dropped = evidence.dropped;
            const auto records = source_->Records(Categories[i]);
            section.rows.reserve(records.size());
            for (const auto &record : records)
                section.rows.push_back(Describe(record, section.rows.size()));
        }
        view->sections.back() = std::move(characters);
        observation_ = std::move(view);
    }

    /** @copydoc PhysicsDebugTable::Resolve */
    PhysicsDebugSelection PhysicsDebugTable::Resolve(const PhysicsDebugSelectionContext &current,
                                                     const PhysicsPaneNavigation &request) const noexcept {
        if (!observation_ || request.source.lock() != observation_)
            return {PhysicsDebugSelectionStatus::Stale};
        constexpr std::array endpoints{PhysicsDebugEndpoint::Row, PhysicsDebugEndpoint::First, PhysicsDebugEndpoint::Second};
        const auto side = static_cast<std::size_t>(request.endpoint);
        if (request.category >= PhysicsPaneCategory::Count || side >= endpoints.size())
            return {PhysicsDebugSelectionStatus::Invalid};
        if (request.category == PhysicsPaneCategory::Character)
            return {PhysicsDebugSelectionStatus::Unsupported};
        return ResolvePhysicsDebugSelection(current, *source_, Categories[static_cast<std::size_t>(request.category)], request.index,
                                            endpoints[side]);
    }

    /** @copydoc CapturePhysicsDebugger */
    std::shared_ptr<const EditorPhysicsDebugFrame> CapturePhysicsDebugger(const Physics::PhysicsWorld &world,
                                                                          const std::shared_ptr<const EditorPhysicsDebugFrame> &previous,
                                                                          const CharacterPaneSource *characters) {
        if (world.State() != Physics::PhysicsWorldState::ActiveSolver)
            return {};
        const auto published = world.PublishedTick();
        if (!published.completedTick)
            return {};
        const PhysicsPaneStamp stamp{world.Identity().Value(), published.completedTick, published.publicationRevision};
        auto observed = characters ? CaptureCharacterPane(*characters, stamp) : PhysicsPaneSection{};
        if (previous && previous->observation && previous->current == stamp && previous->observation->stamp == stamp &&
            !previous->requestedSelection && previous->observation->sections.back() == observed)
            return previous;
        Physics::PhysicsDebugBudget budget;
        budget.maximumPayloadBytes = Physics::MaximumPhysicsDebugPayloadBytes;
        // Reserve equal byte allowances so a dense body inventory cannot hide contact or pipeline losses.
        constexpr std::uint32_t categoryBytes = Physics::MaximumPhysicsDebugPayloadBytes / Physics::PhysicsDebugCategoryCount;
        budget.categories.fill({128, categoryBytes});
        const auto snapshot = world.CaptureDebugSnapshot(budget);
        if (snapshot.HasError() || !snapshot.Value()->Matches(world.Identity(), published))
            return {};
        const PhysicsDebugTable table(snapshot.Value(), std::move(observed));
        return std::make_shared<const EditorPhysicsDebugFrame>(EditorPhysicsDebugFrame{table.Observation(), stamp});
    }
}  // namespace Horo::Editor
