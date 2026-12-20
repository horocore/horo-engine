#include "../mcp/McpAuthorizationTestSupport.h"
#include "EditorInspectionMcpTools.h"
#include "Horo/Mcp/McpController.h"
#include "Horo/Mcp/McpInProcessAdapter.h"
#include "Horo/Mcp/McpLocalTransport.h"

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Mcp;
    using Json = nlohmann::json;
    constexpr InspectionSceneRevision Scene{7, 19};

    template <typename Page, typename Row> Result<Page> ReadFixture(const ObjectInspectionRequest &request, Row body) {
        using Output = Result<Page>;
        if (request.expected && *request.expected != Scene)
            return Output::Failure(MakeError(ErrorCodeDescriptor{.domain = ErrorDomainId{"editor.inspection"},
                                                                 .code = ErrorCode{"scene_stale"},
                                                                 .defaultSeverity = ErrorSeverity::Warning}));
        if (request.objects.front() == 9)
            return Output::Failure(MakeError(ErrorCodeDescriptor{.domain = ErrorDomainId{"editor.inspection"},
                                                                 .code = ErrorCode{"object_unavailable"},
                                                                 .defaultSeverity = ErrorSeverity::Warning}));
        if constexpr (requires { body.local.object; })
            body.local.object = request.objects.front();
        else
            body.object = request.objects.front();
        return Output::Success({.scene = Scene, .records = {std::move(body)}});
    }

    /** @brief Gives each registered query a schema-valid record with the same exact Scene fence. */
    EditorInspectionCommandEndpoint FixtureEndpoint() {
        return {.project = "project-one",
                .authorizationRevision = 3,
                .owner = std::this_thread::get_id(),
                .readTransforms =
                    [](const ObjectInspectionRequest &request) {
            InspectedTransform body;
            body.local.translation = {1, 2, 3};
            return ReadFixture<TransformInspectionPage>(request, body);
        },
                .readBounds =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<BoundsInspectionPage>(request, InspectedBounds{.minimum = {-1, 0, 2},
                                                                              .maximum = {1, 4, 6},
                                                                              .oriented = InspectedOrientedBounds{.center = {0, 2, 4},
                                                                                                                  .axes = {{{1, 0, 0},
                                                                                                                            {0, 1, 0},
                                                                                                                            {0, 0, 1}}},
                                                                                                                  .halfExtents = {1, 2, 2},
                                                                                                                  .volume = 32}});
        },
                .readComponents =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<ComponentInspectionPage>(request, InspectedComponents{});
        },
                .readGeometry =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<GeometryInspectionPage>(request, InspectedGeometry{.instances = 1, .vertices = 3, .triangles = 1});
        },
                .readDistances =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<DistanceInspectionPage>(request, InspectedDistance{.referenceObject = *request.referenceObject, .gap = 2});
        },
                .readGridOffsets =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<GridInspectionPage>(request, InspectedGridOffset{.gridStep = *request.gridStep});
        },
                .readSurfaces =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<SurfaceInspectionPage>(request, InspectedSurface{.sample = InspectionSurfaceSample{.distance = 2}});
        },
                .readCollisions =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<CollisionInspectionPage>(request, InspectedCollider{.slot = 1,
                                                                                   .bodyObject = 8,
                                                                                   .bodySlot = 2,
                                                                                   .shape = InspectedColliderSphere{0.5F}});
        },
                .readPenetrations =
                    [](const ObjectInspectionRequest &request) {
            return ReadFixture<PenetrationInspectionPage>(request, InspectedPenetration{.referenceObject = request.objects[1],
                                                                                        .sample = InspectionPenetrationSample{.depthMeters =
                                                                                                                                  0.25F}});
        },
                .readVisualIssues = [](const ObjectInspectionRequest &request) {
            return ReadFixture<VisualInspectionPage>(request,
                                                     InspectedVisualIssues{.regionBounds = request.viewportRegion->rect, .clipped = true});
        }};
    }

    class InspectionAdapterPair {
    public:
        explicit InspectionAdapterPair(const std::shared_ptr<const EditorInspectionCommandEndpoint> &endpoint) {
            const auto policy = Test::Authorization();
            auto registry = std::make_shared<McpToolRegistry>(policy);
            const std::vector<std::string> grants{std::string{EditorSceneInspectionGrant}};
            auto registrations = MakeEditorInspectionMcpTools(endpoint);
            REQUIRE(registrations.HasValue());
            toolCount = registrations.Value().size();
            for (const auto &registered : registrations.Value())
                CHECK(registered.descriptor.effect == McpToolEffect::Query);
            const auto revision = registry->Publish(std::move(registrations).Value(), grants);
            REQUIRE(revision.HasValue());
            auto opened = McpController::Create(registry, {}, policy);
            REQUIRE(opened.HasValue());
            controller = std::move(opened).Value();
            REQUIRE(controller->BindOwner(McpOwnerContext::Editor).HasValue());
            const auto manager = McpSessionManager::Create(controller, {}, policy);
            REQUIRE(manager.HasValue());
            const auto admission = Test::Authenticate({.clientIdentity = "inspection-parity",
                                                       .capabilities = grants,
                                                       .projectIdentity = "project-one",
                                                       .authorizationRevision = 3,
                                                       .registryRevision = revision.Value()},
                                                      policy);
            auto inProcess = McpInProcessAdapter::Start(manager.Value(), admission);
            auto framed = McpLocalTransport::Start(manager.Value(), admission);
            REQUIRE(inProcess.HasValue());
            REQUIRE(framed.HasValue());
            embedded = std::move(inProcess).Value();
            local = std::move(framed).Value();
        }

        Json Compare(const std::string_view name, const Json &arguments) const {
            const McpRequest request{.id = "query", .method = "tools/call", .params = {{"name", name}, {"arguments", arguments}}};
            const auto first = embedded->Call(request);
            REQUIRE(first.HasValue());
            const auto peer = Framed(request);
            REQUIRE(controller->Pump(McpOwnerContext::Editor).Value() == 2);
            const auto get = [](const Json &accepted) {
                return McpRequest{.id = "result", .method = "operations/get", .params = {{"operationId", accepted.at("operationId")}}};
            };
            const auto settled = embedded->Call(get(first.Value()));
            REQUIRE(settled.HasValue());
            const auto other = Framed(get(peer));
            CHECK(settled.Value().at("status") == other.at("status"));
            CHECK(settled.Value().at("error") == other.at("error"));
            CHECK(settled.Value().at("result") == other.at("result"));
            return other;
        }

        std::size_t toolCount{};

    private:
        Json Framed(const McpRequest &request) const {
            const auto response = local->Feed(
                Json{{"jsonrpc", "2.0"}, {"id", request.id}, {"method", request.method}, {"params", request.params}}.dump() + "\n");
            REQUIRE(response.HasValue());
            REQUIRE(response.Value().size() == 1);
            return Json::parse(response.Value().front()).at("result");
        }

        std::shared_ptr<McpController> controller;
        std::shared_ptr<McpInProcessAdapter> embedded;
        std::shared_ptr<McpLocalTransport> local;
    };

    TEST_CASE("Every object inspection query agrees through both authenticated MCP transports", "[unit][editor][mcp][inspection]") {
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(FixtureEndpoint());
        const InspectionAdapterPair adapters(endpoint);
        const Json rect{{"minimum", {0, 0}}, {"maximum", {1, 1}}, {"aspect", 1}};
        const Json ray{{"origin", {0, 3, 0}}, {"direction", {0, -1, 0}}, {"maximumDistance", 5}};
        const std::array<std::pair<std::string_view, Json>, 10> queries{{
            {"inspect.transforms", {{"objects", {42}}}},
            {"inspect.bounds", {{"objects", {42}}}},
            {"inspect.components", {{"objects", {42}}}},
            {"inspect.rendering", {{"objects", {42}}}},
            {"inspect.distances", {{"objects", {42}}, {"referenceObject", 8}}},
            {"inspect.grid_offsets", {{"objects", {42}}, {"gridStep", 0.5}}},
            {"inspect.surfaces", {{"objects", {42}}, {"ray", ray}}},
            {"inspect.collisions", {{"objects", {42}}}},
            {"inspect.penetrations", {{"objects", {42, 8}}, {"channel", "5d45c3ed-ffa0-447e-a44f-a700b729d2f1"}}},
            {"inspect.visual_issues", {{"objects", {42}}, {"viewportRegion", rect}}},
        }};
        REQUIRE(queries.size() == adapters.toolCount);
        for (const auto &[name, arguments] : queries) {
            INFO(name);
            const auto success = adapters.Compare(name, arguments);
            REQUIRE(success.at("status") == "succeeded");
            CHECK(success["result"]["records"][0]["object"] == 42);
            auto hidden = arguments;
            hidden["objects"][0] = 9;
            const auto rejected = adapters.Compare(name, hidden);
            CHECK(rejected.at("status") == "failed");
            CHECK(rejected["error"]["code"] == "object_unavailable");
            auto stale = arguments;
            stale["scene"] = {{"epoch", Scene.epoch}, {"revision", Scene.revision - 1}};
            const auto outdated = adapters.Compare(name, stale);
            CHECK(outdated.at("status") == "failed");
            CHECK(outdated["error"]["code"] == "scene_stale");
        }
    }

    TEST_CASE("Both inspection transports withdraw numeric results when the workspace retires", "[unit][editor][mcp][inspection]") {
        CancellationSource lifetime;
        std::shared_ptr<const EditorInspectionCommandEndpoint> endpoint;
        unsigned reads{};
        bool detach{};
        auto fixture = FixtureEndpoint();
        fixture.lifetime = lifetime.Token();
        fixture.readGeometry = [&](const ObjectInspectionRequest &request) {
            ++reads;
            if (detach)
                endpoint.reset();
            else
                lifetime.RequestCancellation();
            return ReadFixture<GeometryInspectionPage>(request, InspectedGeometry{.instances = 1, .vertices = 3, .triangles = 1});
        };
        endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(std::move(fixture));
        const InspectionAdapterPair adapters(endpoint);
        SECTION("the workspace revokes a retained endpoint during the first read") {}
        SECTION("the workspace releases its last endpoint during the first read") {
            detach = true;
        }

        const auto rejected = adapters.Compare("inspect.rendering", {{"objects", {42}}});
        CHECK(rejected.at("status") == "failed");
        CHECK(rejected.at("error").at("code") == "mcp.owner_unavailable");
        CHECK(rejected.at("result").is_null());
        CHECK(reads == 1);
    }

    TEST_CASE("Both inspection transports reject results outside the requested object page", "[unit][editor][mcp][inspection]") {
        ComponentInspectionPage page{.scene = Scene, .records = {{.object = 42}}, .nextOffset = 2};
        const auto read = [&](const ObjectInspectionRequest &) {
            return Result<ComponentInspectionPage>::Success(page);
        };
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(EditorInspectionCommandEndpoint{
            .project = "project-one",
            .authorizationRevision = 3,
            .owner = std::this_thread::get_id(),
            .readComponents = read,
        });
        const InspectionAdapterPair adapters(endpoint);
        const Json query{{"objects", {8, 42, 17}},
                         {"offset", 1},
                         {"limit", 1},
                         {"scene", {{"epoch", Scene.epoch}, {"revision", Scene.revision}}}};
        const auto valid = adapters.Compare("inspect.components", query);
        REQUIRE(valid.at("status") == "succeeded");
        CHECK(valid.at("result").at("nextOffset") == 2);

        SECTION("another scene opening has the same revision") {
            ++page.scene.epoch;
        }
        SECTION("the scene changed during the read") {
            ++page.scene.revision;
        }
        SECTION("a previous page is replayed") {
            page.records.front().object = 8;
        }
        SECTION("a removed object is silently skipped") {
            page.records.clear();
        }
        SECTION("an extra record exceeds the requested limit") {
            page.records.push_back({.object = 17});
        }
        SECTION("the cursor does not advance") {
            page.nextOffset = 1;
        }
        SECTION("the cursor skips an object") {
            page.nextOffset = 3;
        }
        SECTION("the last requested object is silently omitted") {
            page.nextOffset.reset();
        }

        const auto rejected = adapters.Compare("inspect.components", query);
        CHECK(rejected.at("status") == "failed");
        CHECK(rejected.at("error").at("code") == "mcp.tool_output_invalid");
        CHECK(rejected.at("result").is_null());
    }

    TEST_CASE("Viewport inspection requires one complete scoped sample on both transports", "[unit][editor][mcp][inspection]") {
        const InspectionViewportRect region{{0.25, 0}, {0.75, 1}};
        VisualInspectionPage page{.scene = Scene,
                                  .records = {{.object = 42, .regionBounds = region, .largestOverlap = InspectionViewportOverlap{8, 0.5}},
                                              {.object = 8, .regionBounds = region, .largestOverlap = InspectionViewportOverlap{42, 0.5}}}};
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readVisualIssues = [&](const ObjectInspectionRequest &) {
            return Result<VisualInspectionPage>::Success(page);
        }});
        const InspectionAdapterPair adapters(endpoint);
        const Json query{{"objects", {42, 8}},
                         {"viewportRegion", {{"minimum", region.minimum}, {"maximum", region.maximum}, {"aspect", 2}}}};
        REQUIRE(adapters.Compare("inspect.visual_issues", query).at("status") == "succeeded");

        SECTION("a continuation cannot reproduce the original camera") {
            page.records.pop_back();
            page.nextOffset = 1;
        }
        SECTION("bounds escaped the selected region") {
            page.records.front().regionBounds->minimum[0] = 0;
        }
        SECTION("the overlap belongs to an unrequested object") {
            page.records.front().largestOverlap->object = 17;
        }
        SECTION("a reported overlap exceeds the actual intersection") {
            page.records.front().largestOverlap->area = 0.75;
        }
        SECTION("a visible overlap is missing from one side") {
            page.records.front().largestOverlap.reset();
        }
        SECTION("the reported peer has no visible bounds") {
            page.records.back().regionBounds.reset();
            page.records.back().largestOverlap.reset();
        }
        SECTION("an object cannot overlap itself") {
            page.records.front().largestOverlap->object = 42;
        }
        SECTION("an object outside the region cannot report a positive overlap") {
            page.records.front().regionBounds.reset();
        }
        const auto rejected = adapters.Compare("inspect.visual_issues", query);
        CHECK(rejected.at("status") == "failed");
        CHECK(rejected.at("error").at("code") == "mcp.tool_output_invalid");
        CHECK(rejected.at("result").is_null());
    }

    TEST_CASE("Authored scene snapshot pages agree through both authenticated MCP transports", "[unit][editor][mcp][inspection]") {
        std::size_t reads{};
        const auto readScene = [&](const ObjectInspectionRequest &request) {
            ++reads;
            CHECK(request.objects.empty());
            CHECK(request.limit == 1);
            if (request.offset == 0) {
                CHECK_FALSE(request.expected);
                return Result<SceneSnapshotPage>::Success({
                    .scene = Scene,
                    .records = {{42, {1, 2, 3}, {0, 0, 1, 0}, {1, 2, 1}}},
                    .nextOffset = 1,
                    .dirty = true,
                });
            }
            CHECK(request.offset == 1);
            REQUIRE(request.expected);
            if (*request.expected != Scene)
                return Result<SceneSnapshotPage>::Failure(MakeError(ErrorCodeDescriptor{
                    .domain = ErrorDomainId{"editor.inspection"},
                    .code = ErrorCode{"scene_stale"},
                    .defaultSeverity = ErrorSeverity::Warning,
                }));
            return Result<SceneSnapshotPage>::Success({
                .scene = Scene,
                .records = {{8, {4, 5, 6}, {0, 0, 0, 1}, {1, 1, 1}}},
                .dirty = true,
            });
        };
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(EditorInspectionCommandEndpoint{
            .project = "project-one",
            .authorizationRevision = 3,
            .owner = std::this_thread::get_id(),
            .readScene = readScene,
        });
        const InspectionAdapterPair adapters(endpoint);
        REQUIRE(adapters.toolCount == 1);

        const auto first = adapters.Compare("scene.snapshot", {{"limit", 1}});
        REQUIRE(first.at("status") == "succeeded");
        const auto &page = first.at("result");
        CHECK(page.at("scene").at("epoch") == Scene.epoch);
        CHECK(page.at("scene").at("revision") == Scene.revision);
        CHECK(page.at("dirty") == true);
        REQUIRE(page.at("records").size() == 1);
        const auto &record = page.at("records").front();
        CHECK(record.at("object") == 42);
        CHECK((record.at("translation") == Json{1, 2, 3}));
        CHECK((record.at("rotationXYZW") == Json{0, 0, 1, 0}));
        CHECK((record.at("scale") == Json{1, 2, 1}));
        CHECK(page.at("nextOffset") == 1);

        Json continuation{{"limit", 1}, {"offset", page.at("nextOffset")}, {"scene", page.at("scene")}};
        const auto last = adapters.Compare("scene.snapshot", continuation);
        REQUIRE(last.at("status") == "succeeded");
        const auto &lastPage = last.at("result");
        CHECK(lastPage.at("scene") == page.at("scene"));
        CHECK(lastPage.at("dirty") == true);
        REQUIRE(lastPage.at("records").size() == 1);
        CHECK(lastPage.at("records").front().at("object") == 8);
        CHECK_FALSE(lastPage.contains("nextOffset"));

        continuation["scene"]["revision"] = Scene.revision - 1;
        const auto stale = adapters.Compare("scene.snapshot", continuation);
        CHECK(stale.at("status") == "failed");
        CHECK(stale.at("error").at("code") == "scene_stale");
        CHECK(stale.at("result").is_null());
        CHECK(reads == 6);
    }

    TEST_CASE("Unavailable viewport geometry preserves authored inspection on both MCP transports", "[unit][editor][mcp][inspection]") {
        auto fixture = FixtureEndpoint();
        fixture.readGeometry = [](const ObjectInspectionRequest &) {
            return Result<GeometryInspectionPage>::Failure(MakeError(ErrorCodeDescriptor{
                .domain = ErrorDomainId{"editor.inspection"},
                .code = ErrorCode{"geometry_unavailable"},
                .defaultSeverity = ErrorSeverity::Warning,
            }));
        };
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(std::move(fixture));
        const InspectionAdapterPair adapters(endpoint);
        const Json arguments{{"scene", {{"epoch", Scene.epoch}, {"revision", Scene.revision}}}, {"objects", {42}}};
        const auto unavailable = adapters.Compare("inspect.rendering", arguments);
        CHECK(unavailable.at("status") == "failed");
        CHECK(unavailable["error"]["code"] == "geometry_unavailable");
        CHECK(unavailable.at("result").is_null());

        const auto authored = adapters.Compare("inspect.transforms", arguments);
        REQUIRE(authored.at("status") == "succeeded");
        CHECK(authored["result"]["records"][0]["object"] == 42);
    }

    TEST_CASE("Scene proposal inspection reports scoped objects without opening a preview", "[mcp][editor][plan]") {
        auto fixture = FixtureEndpoint();
        unsigned invocations{};
        fixture.proposeEdits = [&](auto, auto, auto, auto, auto, auto, auto) {
            ++invocations;
            return Result<std::uint64_t>::Success(1);
        };
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(std::move(fixture));
        auto registrations = MakeEditorInspectionMcpTools(endpoint);
        REQUIRE(registrations.HasValue());
        const std::vector<std::string> grants{std::string{EditorSceneInspectionGrant}, std::string{EditorSceneProposalGrant}};
        McpToolRegistry registry;
        REQUIRE(registry.Publish(std::move(registrations).Value(), grants).HasValue());
        const auto tools = registry.Read();
        const McpToolId id{"scene.propose_edits"};
        auto arguments = Json::parse(R"({"scene":{"epoch":7,"revision":19},
             "renames":[{"object":42,"name":"Renamed"}],
             "lights":[{"object":42,"enabled":true},{"object":8,"enabled":false}],
             "removals":[95]})");
        CHECK(tools->InspectDraft(id, arguments, {}).HasError());
        const auto inspected = tools->InspectDraft(id, arguments, grants);
        REQUIRE(inspected.HasValue());
        CHECK(inspected.Value().effect == McpToolEffect::PresentationSideEffect);
        const auto &scope = inspected.Value().scope;
        REQUIRE(scope);
        CHECK(scope->opening == Scene.epoch);
        CHECK(scope->revision == Scene.revision);
        CHECK((scope->objects == std::vector<std::uint64_t>{42, 8, 95}));
        arguments["removals"] = {42};
        CHECK(tools->InspectDraft(id, arguments, grants).HasError());
        arguments["removals"] = {95, 95};
        CHECK(tools->InspectDraft(id, arguments, grants).HasError());
        arguments.erase("renames");
        arguments.erase("lights");
        arguments.erase("removals");
        CHECK(tools->InspectDraft(id, arguments, grants).HasError());
        arguments["creations"] =
            Json::array({{{"name", "New object"}, {"translation", {1, 2, 3}}, {"rotationXYZW", {0, 0, 0, 1}}, {"scale", {1, 1, 1}}}});
        const auto creation = tools->InspectDraft(id, arguments, grants);
        REQUIRE(creation.HasValue());
        REQUIRE(creation.Value().scope);
        CHECK(creation.Value().scope->opening == Scene.epoch);
        CHECK(creation.Value().scope->revision == Scene.revision);
        CHECK(creation.Value().scope->objects.empty());
        arguments["creations"][0]["rotationXYZW"] = {0, 0, 0, 0};
        CHECK(tools->InspectDraft(id, arguments, grants).HasError());
        CHECK(invocations == 0);
    }
}  // namespace
