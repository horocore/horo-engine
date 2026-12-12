#include "../runtime/physics/PhysicsTestUtils.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "PhysicsDebugSelection.h"
#include "PhysicsDebugTable.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>

namespace Horo::Editor {
    namespace {
        using Category = Physics::PhysicsDebugCategory;
        using Status = PhysicsDebugSelectionStatus;
        using Key = Physics::PhysicsDiagnosticContextKey;
        using Entry = Physics::PhysicsDiagnosticContextEntry;

        /** @brief Two authored objects with a collider contributing to a body on another object. */
        struct Fixture final {
            Physics::PhysicsWorldId world = Physics::PhysicsWorldId::Create(916).Value();
            Physics::PhysicsPublishedTick published{.completedTick = 3, .publicationRevision = 5};
            Assets::AssetId asset = Assets::AssetId::FromBytes({1});
            Physics::BodyHandle body{world, {0, 7}};
            Physics::ShapeHandle shape{world, {0, 4}};
            Physics::ConstraintHandle constraint{world, {0, 2}};
            Runtime::RigidBodyComponent rigid;
            std::array<Runtime::ColliderComponent, 2> colliders;
            Runtime::PhysicsConstraintComponent joint;
            Physics::PhysicsSceneBodyBinding bodyBinding{{10}, {21}, body};
            Physics::PhysicsSceneShapeBinding shapeBinding{{11}, {22}, shape, body};
            Physics::PhysicsSceneConstraintBinding jointBinding{{11}, {23}, constraint};
            std::array<Runtime::PhysicsSceneComponentView, 2> objects{Runtime::PhysicsSceneComponentView{{11},
                                                                                                         nullptr,
                                                                                                         colliders,
                                                                                                         {&joint, 1}},
                                                                      Runtime::PhysicsSceneComponentView{{10}, &rigid, {}, {}}};

            /** @brief Keep slot, component and object identities deliberately distinct. */
            Fixture() {
                rigid.id = {31};
                rigid.body = {21};
                colliders[0].id = {34};
                colliders[0].collider = {24};
                colliders[0].body = {{10}, {21}};
                colliders[1].id = {32};
                colliders[1].collider = {22};
                colliders[1].generation = 8;
                colliders[1].body = {{10}, {21}};
                colliders[1].source = Runtime::PhysicsShapeAssetReference{asset, {1}};
                joint.id = {33};
                joint.constraint = {23};
                joint.first.body = {{10}, {21}};
            }

            /** @brief Return borrowed views valid only while this fixture lives. */
            PhysicsDebugSelectionContext Context() const {
                return {world, 6, published, {&bodyBinding, 1}, {&shapeBinding, 1}, {&jointBinding, 1}, objects};
            }

            /** @brief Capture one public snapshot without a live world or editor host. */
            std::shared_ptr<const Physics::PhysicsDebugSnapshot> Capture(std::uint64_t collider = 22) const {
                Physics::PhysicsQueryHit hit;
                hit.body = body;
                hit.shape = shape;
                hit.collider = collider;
                const Physics::BodyHandle other{world, {1, 1}};
                Physics::PhysicsEventRecord event;
                event.simulationTick = published.completedTick;
                event.pair.first.body = body;
                event.pair.first.shape = shape;
                event.pair.first.collider = collider;
                event.pair.second.body = other;
                const std::array<Physics::PhysicsDebugRecord, Physics::PhysicsDebugCategoryCount>
                    records{Physics::PhysicsDebugBody{body},
                            Physics::PhysicsDebugShape{shape, body},
                            Physics::PhysicsDebugContact{event},
                            Physics::PhysicsDebugConstraint{constraint, body, other},
                            Physics::PhysicsDebugBroadphase{body, other},
                            Physics::PhysicsDebugQuery{hit},
                            Physics::PhysicsDebugPipeline{1, 2, 3}};
                Physics::PhysicsDebugSource source{.world = world, .simulationTick = 3, .publicationRevision = 5};
                Physics::PhysicsDebugBudget budget;
                budget.maximumPayloadBytes = Physics::MaximumPhysicsDebugPayloadBytes;
                for (std::size_t i = 0; i < records.size(); ++i) {
                    source.categories[i] = {Physics::PhysicsDebugAvailability::Available, {&records[i], 1}};
                    budget.categories[i] = {1, Physics::MaximumPhysicsDebugPayloadBytes};
                }
                const auto snapshot = Physics::CapturePhysicsDebugSnapshot(source, published, budget);
                REQUIRE(snapshot.HasValue());
                return snapshot.Value();
            }
        };

        /** @brief Use the public canonical diagnostic factory for every valid test record. */
        Physics::PhysicsDiagnosticRecord Diagnostic(std::span<const Entry> entries) {
            const auto result = Physics::MakePhysicsDiagnosticRecord(Physics::PhysicsDiagnosticCategory::Runtime,
                                                                     MakeError(Physics::PhysicsErrors::HandleStale), entries);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        /** @brief A rejected selection never leaks partial targets for navigation. */
        void RequireRejected(const PhysicsDebugSelection &selection, Status expected) {
            REQUIRE(selection.status == expected);
            REQUIRE_FALSE(selection.object.IsValid());
            REQUIRE_FALSE(selection.component.IsValid());
            REQUIRE(selection.componentGeneration == 0);
            REQUIRE_FALSE(selection.asset);
        }
    }  // namespace

    TEST_CASE("Detached Physics pane rows retain exact source ordinals and reject replaced observations", "[editor][physics][debugger]") {
        Fixture f;
        const PhysicsDebugTable table(f.Capture());
        const auto &view = table.Observation();
        REQUIRE(view);
        CHECK(view->stamp == PhysicsPaneStamp{f.world.Value(), 3, 5});
        REQUIRE_FALSE(view->sections.back().available);
        for (const auto &section : std::span{view->sections}.first(Physics::PhysicsDebugCategoryCount)) {
            REQUIRE(section.available);
            REQUIRE(section.rows.size() == 1);
            REQUIRE(section.rows.front().index == 0);
        }
        CHECK(view->sections.front().rows.front().primary == "0.7");
        CHECK(view->sections[static_cast<std::size_t>(PhysicsPaneCategory::Pipeline)].rows.front().primary == "1");
        CHECK(view->sections[static_cast<std::size_t>(PhysicsPaneCategory::Pipeline)].rows.front().secondary == "2");
        CHECK(view->sections[static_cast<std::size_t>(PhysicsPaneCategory::Pipeline)].rows.front().value == "3");
        PhysicsPaneNavigation request{view, PhysicsPaneCategory::Contact, 0, PhysicsPaneEndpoint::First};
        REQUIRE(table.Resolve(f.Context(), request).component.value == 32);
        const PhysicsDebugTable newer(f.Capture());
        RequireRejected(newer.Resolve(f.Context(), request), Status::Stale);
        request.index = 1;
        RequireRejected(table.Resolve(f.Context(), request), Status::Missing);
        request.category = PhysicsPaneCategory::Count;
        RequireRejected(table.Resolve(f.Context(), request), Status::Invalid);
        request.category = PhysicsPaneCategory::Body;
        request.endpoint = static_cast<PhysicsPaneEndpoint>(255);
        RequireRejected(table.Resolve(f.Context(), request), Status::Invalid);
        const PhysicsDebugTable missing(nullptr);
        CHECK_FALSE(missing.Observation());
    }

#if HORO_TEST_PHYSICS_NATIVE
    TEST_CASE("Play Physics reader reuses only a matching publication and withdraws on stop", "[editor][physics][debugger]") {
        using namespace Physics;
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(915).Value()).HasValue());
        CHECK_FALSE(CapturePhysicsDebugger(*world, {}));
        const auto delta = Duration::FromNanoseconds(16'666'667);
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 1, .fixedDelta = delta}).HasValue());
        const auto first = CapturePhysicsDebugger(*world, {});
        REQUIRE(first);
        REQUIRE(first->observation);
        CHECK(first->current.tick == 1);
        CHECK(first->observation->sections.front().available);
        CHECK(first->observation->sections.front().rows.empty());
        CHECK_FALSE(first->observation->sections[static_cast<std::size_t>(PhysicsPaneCategory::Query)].available);
        CHECK(CapturePhysicsDebugger(*world, first) == first);
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 1, .fixedDelta = delta}).HasValue());
        const auto second = CapturePhysicsDebugger(*world, first);
        REQUIRE(second);
        CHECK(second != first);
        CHECK(second->current.tick == 2);
        world->Shutdown();
        CHECK_FALSE(CapturePhysicsDebugger(*world, second));
        world.reset();
        CHECK(first->observation->stamp.tick == 1);
    }
#endif

    TEST_CASE("Pair navigation requires an explicit endpoint and never falls back from an obsolete collider",
              "[editor][physics][selection]") {
        Fixture f;
        const auto snapshot = f.Capture();
        using Side = PhysicsDebugEndpoint;
        const auto resolve = [&](Category category, Side side) {
            return ResolvePhysicsDebugSelection(f.Context(), *snapshot, category, 0, side);
        };
        REQUIRE(resolve(Category::Contact, Side::First).component.value == 32);
        REQUIRE(resolve(Category::Broadphase, Side::First).component.value == 31);
        for (auto category : {Category::Contact, Category::Broadphase}) {
            RequireRejected(resolve(category, Side::Second), Status::Missing);
            RequireRejected(resolve(category, static_cast<Side>(255)), Status::Invalid);
        }
        RequireRejected(resolve(Category::Body, Side::First), Status::Invalid);
        const auto conflicting = f.Capture(24);
        RequireRejected(ResolvePhysicsDebugSelection(f.Context(), *conflicting, Category::Contact, 0, Side::First), Status::Stale);
        RequireRejected(ResolvePhysicsDebugSelection(f.Context(), *conflicting, Category::Query, 0), Status::Stale);
        ++f.shapeBinding.handle.slot.generation;
        RequireRejected(resolve(Category::Contact, Side::First), Status::Stale);
        REQUIRE(resolve(Category::Broadphase, Side::First).component.value == 31);
    }

    TEST_CASE("Physics debugger selects exact authored producers and copies asset identity", "[editor][physics][selection]") {
        PhysicsDebugSelection retained;
        {
            Fixture f;
            const auto snapshot = f.Capture();
            const auto select = [&](Category category) {
                return ResolvePhysicsDebugSelection(f.Context(), *snapshot, category, 0);
            };
            REQUIRE(select(Category::Body).component.value == 31);
            REQUIRE(select(Category::Constraint).component.value == 33);
            REQUIRE(select(Category::Shape).component.value == 32);
            retained = select(Category::Query);
            RequireRejected(select(Category::Broadphase), Status::Ambiguous);
            RequireRejected(select(Category::Contact), Status::Ambiguous);
            RequireRejected(select(Category::Pipeline), Status::Unsupported);
            RequireRejected(select(Category::Count), Status::Invalid);
            RequireRejected(ResolvePhysicsDebugSelection(f.Context(), *snapshot, Category::Body, 1), Status::Missing);
        }
        REQUIRE(retained.status == Status::Resolved);
        REQUIRE(retained.object.value == 11);
        REQUIRE(retained.component.value == 32);
        REQUIRE(retained.componentGeneration == 8);
        REQUIRE(retained.asset == Assets::AssetId::FromBytes({1}));
    }

    TEST_CASE("Physics debugger rejects obsolete publications, deleted components and ambiguous bindings", "[editor][physics][selection]") {
        Fixture f;
        const auto snapshot = f.Capture();
        auto context = f.Context();
        const auto select = [&] {
            return ResolvePhysicsDebugSelection(context, *snapshot, Category::Shape, 0);
        };
        ++context.published.publicationRevision;
        RequireRejected(select(), Status::Stale);
        context = f.Context();
        context.world = Physics::PhysicsWorldId::Create(111).Value();
        RequireRejected(select(), Status::Stale);
        context = f.Context();
        ++f.shapeBinding.handle.slot.generation;
        RequireRejected(select(), Status::Stale);
        f.shapeBinding.handle = f.shape;
        ++f.bodyBinding.handle.slot.generation;
        RequireRejected(select(), Status::Stale);
        f.bodyBinding.handle = f.body;
        f.colliders[1].body.body = {99};
        RequireRejected(select(), Status::Stale);
        f.colliders[1].body.body = {21};
        f.colliders[1].enabled = false;
        RequireRejected(select(), Status::Stale);
        f.colliders[1].enabled = true;
        const std::array duplicates{f.shapeBinding, f.shapeBinding};
        context.shapes = duplicates;
        RequireRejected(select(), Status::Ambiguous);
        context = f.Context();
        f.colliders[0].collider = {22};
        RequireRejected(select(), Status::Ambiguous);
        f.objects[0].colliders = {};
        RequireRejected(select(), Status::Missing);
        context.objects = {};
        RequireRejected(select(), Status::Missing);
    }

    TEST_CASE("Physics diagnostic selection verifies all source evidence before returning a target", "[editor][physics][selection]") {
        Fixture f;
        const auto resolve = [&](const auto &entries) {
            return ResolvePhysicsDiagnosticSelection(f.Context(), Diagnostic(entries));
        };
        const auto body = std::array{Entry{Key::World, f.world}, Entry{Key::Body, f.body}, Entry{Key::SceneGeneration, std::uint64_t{6}},
                                     Entry{Key::SimulationTick, std::uint64_t{3}}, Entry{Key::SceneEntity, std::uint64_t{10}}};
        REQUIRE(resolve(body).component.value == 31);
        REQUIRE(resolve(std::array{Entry{Key::Constraint, f.constraint}}).component.value == 33);
        REQUIRE(resolve(std::array{Entry{Key::Body, f.body}, Entry{Key::Shape, f.shape}}).component.value == 32);
        REQUIRE(resolve(std::array{Entry{Key::World, f.world}, body.back()}).object.value == 10);
        REQUIRE(resolve(std::array{Entry{Key::Asset, f.asset}}).asset == f.asset);
        RequireRejected(resolve(std::array{body.back()}), Status::Unsupported);
        RequireRejected(resolve(std::array{Entry{Key::Shape, f.shape}, Entry{Key::Asset, Assets::AssetId::FromBytes({2})}}),
                        Status::Ambiguous);
        auto context = f.Context();
        ++context.sceneGeneration;
        RequireRejected(ResolvePhysicsDiagnosticSelection(context, Diagnostic(body)), Status::Stale);
        context = f.Context();
        ++context.published.completedTick;
        RequireRejected(ResolvePhysicsDiagnosticSelection(context, Diagnostic(body)), Status::Stale);
        RequireRejected(resolve(std::array{Entry{Key::Body, f.body}, Entry{Key::SceneEntity, std::uint64_t{11}}}), Status::Stale);
        RequireRejected(resolve(std::array{Entry{Key::Body, f.body}, Entry{Key::Constraint, f.constraint}}), Status::Ambiguous);
        RequireRejected(resolve(std::array{Entry{Key::Body, f.body}, Entry{Key::QuerySnapshotGeneration, std::uint64_t{1}}}),
                        Status::Unsupported);
        ++f.bodyBinding.handle.slot.generation;
        RequireRejected(resolve(body), Status::Stale);
        RequireRejected(resolve(std::array{Entry{Key::Body, f.body}, Entry{Key::Asset, f.asset}}), Status::Stale);
    }

    TEST_CASE("Malformed copied Physics diagnostics cannot navigate", "[editor][physics][selection]") {
        Fixture f;
        auto record = Diagnostic(std::array{Entry{Key::World, f.world}, Entry{Key::Body, f.body}});
        const auto reject = [&] {
            RequireRejected(ResolvePhysicsDiagnosticSelection(f.Context(), record), Status::Invalid);
        };
        record.context[1].value = f.shape;
        reject();
        record.context[1] = record.context[0];
        reject();
        record.contextCount = 255;
        reject();
    }
}  // namespace Horo::Editor
