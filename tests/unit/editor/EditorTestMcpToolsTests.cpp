#include "../mcp/McpAuthorizationTestSupport.h"
#include "EditorDebugCaptureMcpTools.h"
#include "EditorInspectionMath.h"
#include "EditorInspectionMcpTools.h"
#include "EditorMcpCommandTestSupport.h"
#include "EditorMcpWorkspaceHost.h"
#include "EditorSourceMcpTools.h"
#include "EditorTestMcpTools.h"
#include "Horo/Mcp/McpController.h"
#include "Horo/Mcp/McpErrors.h"
#include "Horo/Mcp/McpInProcessAdapter.h"
#include "Horo/Mcp/McpLocalTransport.h"

#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <limits>
#include <numeric>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::McpCommandTests;
    using namespace Horo::Mcp;
    using namespace std::chrono_literals;

    TEST_CASE("Debug capture storage bounds samples and expires exact artifacts", "[unit][editor][mcp][debug-capture]") {
        EditorDebugCaptureStorage store;
        const auto now = EditorDebugCaptureStorage::Clock::time_point{};
        CHECK_FALSE(store.Start({42, 17, 100}, now));
        const auto id = store.Start({42, 2, 100}, now);
        REQUIRE(id);
        CHECK_FALSE(store.Start({42, 1, 100}, now));
        store.Sample({1, 2, 3}, now);
        store.Sample({2, 3, 4}, now + 20ms);
        CHECK(store.Read(*id, now + 20ms)->artifact.count == 1);
        store.Sample({2, 3, 4}, now + 190ms);
        const auto ready = store.Read(*id, now + 190ms);
        REQUIRE(ready);
        CHECK(ready->artifact.phase == EditorDebugCapturePhase::Ready);
        CHECK(ready->artifact.samples[1].elapsedMs == 190);
        CHECK(ready->expiresAt == now + EditorDebugCaptureStorage::Lifetime);
        CHECK_FALSE(ready->publication.expired());
        store.RetireScene();
        const auto retired = store.Read(*id, now + 190ms);
        REQUIRE(retired);
        CHECK(retired->artifact.phase == EditorDebugCapturePhase::SceneChanged);
        CHECK(retired->artifact.count == 0);
        CHECK(ready->publication.expired());
        CHECK_FALSE(store.Start({42, 1, 100}, now + 190ms));
        const auto second = store.Start({42, 1, 100}, now + 1s);
        REQUIRE(second);
        CHECK_FALSE(store.Read(*id, now + 1s));
        store.RetireScene();
        CHECK(store.Read(*second, now + 2s)->artifact.phase == EditorDebugCapturePhase::SceneChanged);
        CHECK_FALSE(store.Read(*second, now + 31s));
    }

    TEST_CASE("MCP transform proposal stages only an approved review for a live client", "[unit][editor][mcp][scene-review]") {
        std::function<void()> duringStaging;
        bool stagingFailed{};
        std::function<bool()> retained;
        std::vector<AgentSceneObjectRename> names;
        std::vector<AgentSceneLightUpdate> lights;
        std::vector<AgentSceneObjectRemoval> removed;
        std::vector<AgentSceneObjectCreation> created;
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .proposeEdits =
                                                [&](InspectionSceneRevision revision, std::span<const AgentViewportTransform> transforms,
                                                    std::span<const AgentSceneObjectRename> renames,
                                                    std::span<const AgentSceneLightUpdate> requestedLights,
                                                    std::span<const AgentSceneObjectRemoval> removals,
                                                    std::span<const AgentSceneObjectCreation> creations, std::function<bool()> active) {
            CHECK((revision == InspectionSceneRevision{6, 19}));
            REQUIRE(transforms.size() == 1);
            CHECK(transforms.front().object == 42);
            CHECK((transforms.front().translation == std::array<float, 3>{1, -2, 3}));
            names.assign(renames.begin(), renames.end());
            lights.assign(requestedLights.begin(), requestedLights.end());
            removed.assign(removals.begin(), removals.end());
            created.assign(creations.begin(), creations.end());
            retained = std::move(active);
            if (duringStaging)
                duringStaging();
            if (stagingFailed)
                return Result<std::uint64_t>::Failure(MakeError(McpErrors::OperationUnavailable));
            return Result<std::uint64_t>::Success(71);
        }});
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint},
                                                      {"preview-client", "project-one", 3, {std::string{EditorSceneProposalGrant}}},
                                                      Test::Authorization());
        REQUIRE(opened.HasValue());
        auto &session = *opened.Value();
        CHECK(session.ToolEffect("viewport.propose_light_state").HasError());
        const auto effect = session.ToolEffect("scene.propose_transforms");
        REQUIRE(effect.HasValue());
        CHECK(effect.Value() == McpToolEffect::PresentationSideEffect);
        const Json transform{{"object", 42}, {"translation", {1, -2, 3}}, {"rotationXYZW", {0, 0, 0, 1}}, {"scale", {1, 1, 1}}};
        const Json arguments{{"scene", {{"epoch", 6}, {"revision", 19}}}, {"transforms", Json::array({transform})}};
        enum class Staging {
            Success,
            Expired,
            Failed
        };
        const auto staging = GENERATE(Staging::Success, Staging::Expired, Staging::Failed);
        if (staging != Staging::Success) {
            auto tools = MakeEditorInspectionMcpTools(endpoint);
            REQUIRE(tools.HasValue());
            const auto tool = std::ranges::find_if(tools.Value(), [](const auto &entry) {
                return entry.descriptor.id.value == "scene.propose_transforms";
            });
            REQUIRE(tool != tools.Value().end());
            auto context = Test::Context({.clientIdentity = "preview-client",
                                          .capabilities = {std::string{EditorSceneProposalGrant}},
                                          .projectIdentity = "project-one",
                                          .authorizationRevision = 3});
            if (staging == Staging::Expired) {
                duringStaging = [&] {
                    REQUIRE(retained());
                    context.deadline = std::chrono::steady_clock::time_point::min();
                };
            } else {
                stagingFailed = true;
            }
            const auto result = tool->adapter->Invoke(arguments, context);
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() ==
                  (stagingFailed ? McpErrors::OperationUnavailable.code.Value() : McpErrors::RequestCancelled.code.Value()));
            REQUIRE(retained);
            CHECK_FALSE(retained());
            return;
        }
        const auto request = Command("proposal", "scene.propose_transforms", arguments);
        CHECK(session.Client()->Call(request).HasError());
        CHECK_FALSE(retained);
        auto invalid = arguments;
        invalid["transforms"][0]["translation"][0] = 1.0e100;
        const auto tooLarge = Command("overflow", "scene.propose_transforms", invalid);
        if (const auto challenge = session.RequestApproval(tooLarge); challenge.HasValue()) {
            REQUIRE(session.Decide(challenge.Value(), true).HasValue());
            CHECK(Execute(session, tooLarge).at("status") == "failed");
        }
        CHECK_FALSE(retained);
        Approve(session, request);
        const auto response = Execute(session, request);
        REQUIRE(response.at("status") == "succeeded");
        CHECK(response.at("result") == Json{{"reviewId", "71"}});
        REQUIRE(retained);
        CHECK(retained());
        CHECK(names.empty());
        CHECK(lights.empty());
        CHECK(removed.empty());
        CHECK(created.empty());
        auto mixed = arguments;
        mixed["renames"] = Json::array({{{"object", 42}, {"name", "Platform"}}});
        mixed["lights"] = Json::array({{{"object", 43}, {"enabled", false}}});
        mixed["removals"] = {44};
        mixed["creations"] =
            Json::array({{{"name", "Marker"}, {"translation", {4, 0, 0}}, {"rotationXYZW", {0, 0, 0, 1}}, {"scale", {1, 1, 1}}}});
        const auto rename = Command("mixed-proposal", "scene.propose_edits", mixed);
        Approve(session, rename);
        CHECK(Execute(session, rename).at("status") == "succeeded");
        REQUIRE(names.size() == 1);
        CHECK(names.front().object == 42);
        CHECK(names.front().name == "Platform");
        REQUIRE(lights.size() == 1);
        CHECK(lights.front().object == 43);
        CHECK_FALSE(lights.front().enabled);
        REQUIRE(removed.size() == 1);
        CHECK(removed.front().object == 44);
        REQUIRE(created.size() == 1);
        CHECK(created.front().name == "Marker");
        CHECK(created.front().transform.translation.x == 4.0F);
        REQUIRE(session.Close().HasValue());
        CHECK_FALSE(retained());
    }

    TEST_CASE("Viewport light tools guard their exact brush members and retire with their owner", "[unit][editor][mcp][magic-tool]") {
        const InspectionSceneRevision revision{6, 19};
        std::function<bool()> live;
        std::vector<AgentSceneLightUpdate> updates;
        std::function<void(TransformInspectionPage &)> replaceObservation;
        CancellationSource workspaceLifetime;
        std::function<void()> duringStaging;
        auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readTransforms =
                                                [&](const ObjectInspectionRequest &request) {
            CHECK(request.expected == revision);
            TransformInspectionPage page{.scene = revision};
            for (const auto object : request.objects)
                page.records.push_back({.local = {.object = object}, .worldPivot = {object == 42 ? 1.0F : 3.0F, 0, 0}});
            if (replaceObservation)
                replaceObservation(page);
            return Result<TransformInspectionPage>::Success(std::move(page));
        },
                                            .proposeEdits =
                                                [&](InspectionSceneRevision scene, std::span<const AgentViewportTransform> transforms,
                                                    std::span<const AgentSceneObjectRename> renames,
                                                    std::span<const AgentSceneLightUpdate> lights,
                                                    std::span<const AgentSceneObjectRemoval> removals,
                                                    std::span<const AgentSceneObjectCreation> creations, std::function<bool()> authorized) {
            CHECK(scene == revision);
            CHECK(removals.empty());
            CHECK(creations.empty());
            CHECK(transforms.empty());
            CHECK(renames.empty());
            updates.assign(lights.begin(), lights.end());
            live = std::move(authorized);
            if (duringStaging)
                duringStaging();
            return Result<std::uint64_t>::Success(71);
        },
                                            .lifetime = workspaceLifetime.Token()});
        const std::vector<std::string> grants{std::string{EditorSceneProposalGrant}, std::string{EditorSceneInspectionGrant}};
        auto authorized =
            EditorCommandMcpSession::Create({.inspection = endpoint}, {"viewport-client", "project-one", 3, grants}, Test::Authorization());
        REQUIRE(authorized.HasValue());
        auto &session = *authorized.Value();
        const auto effect = session.ToolEffect("viewport.propose_light_state");
        REQUIRE(effect.HasValue());
        CHECK(effect.Value() == McpToolEffect::PresentationSideEffect);
        auto inspectionOnly =
            EditorCommandMcpSession::Create({.inspection = endpoint},
                                            {"reader", "project-one", 3, {std::string{EditorSceneInspectionGrant}}}, Test::Authorization());
        REQUIRE(inspectionOnly.HasValue());
        CHECK(inspectionOnly.Value()->ToolEffect("viewport.propose_light_state").HasError());

        Json arguments{{"scene", {{"epoch", 6}, {"revision", 19}}},
                       {"objects", {42, 43}},
                       {"enabled", false},
                       {"brush", {{"pointsMeters", {{0, -1, 0}, {0, 1, 0}}}, {"radiusMeters", 1}}}};
        const auto outside = Command("outside-brush", "viewport.propose_light_state", arguments);
        CHECK(session.Client()->Call(outside).HasError());
        Approve(session, outside);
        CHECK(Execute(session, outside).at("status") == "failed");
        CHECK(updates.empty());
        CHECK_FALSE(live);

        auto tooLong = arguments;
        tooLong["objects"] = {42};
        tooLong["brush"]["pointsMeters"] = {{0, -200, 0}, {0, 200, 0}};
        const auto exceedLength = Command("overlong-stroke", "viewport.propose_light_state", tooLong);
        Approve(session, exceedLength);
        CHECK(Execute(session, exceedLength).at("status") == "failed");
        CHECK_FALSE(live);

        arguments["objects"] = {42};
        SECTION("a stale or truncated observation cannot open a review") {
            const auto stale = GENERATE(false, true);
            replaceObservation = [stale](TransformInspectionPage &page) {
                if (stale)
                    page.scene = InspectionSceneRevision{6, 20};
                else
                    page.nextOffset = 1;
            };
            arguments.erase("brush");
            const auto command = Command("inexact-scope", "viewport.propose_light_state", arguments);
            Approve(session, command);
            CHECK(Execute(session, command).at("status") == "failed");
            CHECK(updates.empty());
            CHECK_FALSE(live);
            replaceObservation = {};
        }

        SECTION("a narrow brush keeps its center at large coordinates") {
            replaceObservation = [](TransformInspectionPage &page) {
                page.records.front().worldPivot = {16'777'216.0F, 0, 0};
            };
            auto precise = arguments;
            precise["objects"] = {42};
            precise["brush"] = {{"pointsMeters", {{16'777'217.0, 0, 0}}}, {"radiusMeters", 0.25}};
            const auto command = Command("narrow-brush", "viewport.propose_light_state", precise);
            Approve(session, command);
            CHECK(Execute(session, command).at("status") == "failed");
            CHECK(updates.empty());
            CHECK_FALSE(live);
            replaceObservation = {};
        }

        SECTION("retirement during inspection prevents staging on a retained endpoint") {
            replaceObservation = [&](TransformInspectionPage &) {
                workspaceLifetime.RequestCancellation();
            };
            arguments.erase("brush");
            const auto command = Command("retired-brush", "viewport.propose_light_state", arguments);
            Approve(session, command);
            CHECK(Execute(session, command).at("status") == "failed");
            CHECK(updates.empty());
            CHECK_FALSE(live);
            return;
        }

        SECTION("a request deadline reached during staging revokes the retained review") {
            std::vector<McpToolRegistration> tools;
            AppendEditorViewportTools(endpoint, tools);
            REQUIRE(tools.size() == 1);
            auto context = Test::Context({.clientIdentity = "viewport-client",
                                          .capabilities = grants,
                                          .projectIdentity = "project-one",
                                          .authorizationRevision = 3});
            duringStaging = [&] {
                REQUIRE(live());
                context.deadline = std::chrono::steady_clock::time_point::min();
            };
            const auto result = tools.front().adapter->Invoke(arguments, context);
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == McpErrors::RequestCancelled.code.Value());
            CHECK_FALSE(context.cancellation.IsCancellationRequested());
            CHECK_FALSE(live());
            return;
        }

        SECTION("retirement during staging withholds the review and prevents registration on the retained endpoint") {
            duringStaging = [&] {
                workspaceLifetime.RequestCancellation();
            };
            const auto command = Command("retired-during-staging", "viewport.propose_light_state", arguments);
            Approve(session, command);
            const auto result = Execute(session, command);
            CHECK(result.at("status") == "failed");
            CHECK(result.at("result").is_null());
            REQUIRE(live);
            CHECK_FALSE(live());

            std::vector<McpToolRegistration> tools;
            AppendEditorViewportTools(endpoint, tools);
            CHECK(tools.empty());
            return;
        }

        SECTION("a long stroke preserves the exact radius at its final dab") {
            replaceObservation = [](TransformInspectionPage &page) {
                page.records.front().worldPivot = {0, 0, 0};
            };
            arguments["brush"] = {{"pointsMeters", {{128, 0, 0}, {0.100000000000001, 0, 0}}}, {"radiusMeters", 0.1}};
            const auto beyond = Command("past-endpoint", "viewport.propose_light_state", arguments);
            Approve(session, beyond);
            CHECK(Execute(session, beyond).at("status") == "failed");
            CHECK(updates.empty());
            CHECK_FALSE(live);

            arguments["brush"]["pointsMeters"] = {{64, 0, 0}, {0.1, 0, 0}};
        }
        SECTION("a pivot on the brush boundary is included") {}
        SECTION("an explicit selection does not need a brush") {
            arguments["objects"] = {42, 43};
            arguments.erase("brush");
        }
        const auto inside = Command("light-review", "viewport.propose_light_state", arguments);
        Approve(session, inside);
        const auto result = Execute(session, inside);
        REQUIRE(result.at("status") == "succeeded");
        CHECK(result.at("result") == Json{{"reviewId", "71"}});
        REQUIRE(updates.size() == arguments.at("objects").size());
        CHECK(updates.front().object == 42);
        CHECK_FALSE(updates.front().enabled);
        REQUIRE(live);
        CHECK(live());
        workspaceLifetime.RequestCancellation();
        CHECK_FALSE(live());
        endpoint.reset();
        CHECK_FALSE(live());
    }

    TEST_CASE("Debug capture requires exact approval and returns only numeric evidence", "[unit][editor][mcp][debug-capture]") {
        EditorDebugCaptureStorage store;
        const auto now = EditorDebugCaptureStorage::Clock::now();
        CancellationSource lifetime;
        unsigned starts{};
        std::function<bool()> authorized;
        std::function<void(EditorDebugCaptureArtifact &)> replaceEvidence;
        const auto endpoint = std::make_shared<const EditorDebugCaptureEndpoint>(
            EditorDebugCaptureEndpoint{.project = "project-one",
                                       .authorizationRevision = 3,
                                       .owner = std::this_thread::get_id(),
                                       .start =
                                           [&](const EditorDebugCaptureRequest &request, std::function<bool()> current) {
            ++starts;
            authorized = std::move(current);
            const auto id = store.Start(request, now);
            REQUIRE(id);
            return Result<std::uint64_t>::Success(*id);
        },
                                       .read =
                                           [&](std::uint64_t id) {
            auto snapshot = store.Read(id, now + 100ms);
            if (snapshot && replaceEvidence)
                replaceEvidence(snapshot->artifact);
            return snapshot;
        },
                                       .cancel =
                                           [&](std::uint64_t id) {
            return store.Cancel(id, now + 100ms);
        },
                                       .lifetime = lifetime.Token()});
        const EditorCommandMcpAdmission admission{"capture-client", "project-one", 3, {std::string{EditorDebugCaptureGrant}}};
        auto opened = EditorCommandMcpSession::Create({.debugCapture = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        auto &session = *opened.Value();
        const auto start = Command("start", "debug.capture_telemetry", {{"target", 42}, {"samples", 2}, {"intervalMs", 100}});
        CHECK(session.Client()->Call(start).HasError());
        CHECK(starts == 0);
        Approve(session, start);
        const auto started = Execute(session, start);
        REQUIRE(started["status"] == "succeeded");
        CHECK(starts == 1);
        const auto args = started["result"];
        store.Sample({1, 2, 3}, now);
        const auto read = Execute(session, Command("read", "debug.get_capture", args));
        REQUIRE(read["status"] == "succeeded");
        CHECK(read["result"]["phase"] == "sampling");
        CHECK(read["result"]["samples"][0]["worldPosition"] == Json::array({1, 2, 3}));
        SECTION("rejects inconsistent evidence without publishing samples") {
            SECTION("a different capture") {
                replaceEvidence = [](auto &artifact) {
                    ++artifact.id;
                };
            }
            SECTION("a different target or interval") {
                const auto target = GENERATE(false, true);
                replaceEvidence = [target](auto &artifact) {
                    if (target)
                        ++artifact.request.target;
                    else
                        ++artifact.request.intervalMs;
                };
            }
            SECTION("a count beyond the approved budget") {
                replaceEvidence = [](auto &artifact) {
                    artifact.count = artifact.request.samples + 1;
                };
            }
            SECTION("a count beyond detached storage") {
                replaceEvidence = [](auto &artifact) {
                    artifact.count = EditorDebugCaptureRequest::MaximumSamples + 1;
                };
            }
            SECTION("a nonfinite position") {
                replaceEvidence = [](auto &artifact) {
                    artifact.samples.front().worldPosition.front() = std::numeric_limits<float>::quiet_NaN();
                };
            }
            SECTION("a sample at the expiry deadline") {
                replaceEvidence = [](auto &artifact) {
                    constexpr auto lifetimeMs = std::chrono::duration_cast<std::chrono::milliseconds>(EditorDebugCaptureStorage::Lifetime);
                    artifact.samples.front().elapsedMs = static_cast<std::uint32_t>(lifetimeMs.count());
                };
            }
            SECTION("a second sample is too early or the clock rewinds") {
                const auto secondElapsed = GENERATE(199U, 99U);
                replaceEvidence = [secondElapsed](auto &artifact) {
                    artifact.phase = EditorDebugCapturePhase::Ready;
                    artifact.count = 2;
                    artifact.samples[0].elapsedMs = 100;
                    artifact.samples[1].elapsedMs = secondElapsed;
                };
            }
            SECTION("a retired trace with retained samples") {
                replaceEvidence = [](auto &artifact) {
                    artifact.phase = EditorDebugCapturePhase::SceneChanged;
                };
            }
            const auto rejected = Execute(session, Command("invalid-evidence", "debug.get_capture", args));
            CHECK(rejected["status"] == "failed");
            CHECK(rejected["result"].is_null());
            replaceEvidence = {};
            const auto retry = Execute(session, Command("valid-evidence", "debug.get_capture", args));
            CHECK(retry["result"] == read["result"]);
        }
        SECTION("cancelling the capture revokes queued samples") {
            SECTION("sampling is still in progress") {
                REQUIRE(store.Due(now + 100ms));
            }
            SECTION("the final sample has already been collected") {
                store.Sample({4, 5, 6}, now + 100ms);
                const auto completed = Execute(session, Command("completed", "debug.get_capture", args));
                REQUIRE(completed["result"]["phase"] == "ready");
                REQUIRE(completed["result"]["samples"].size() == 2);
            }
            const auto queued = QueueAndPump(session, Command("queued", "debug.get_capture", args));
            const auto cancel = Command("cancel", "debug.cancel_capture", args);
            Approve(session, cancel);
            CHECK(Execute(session, cancel)["result"]["cancelled"] == true);
            const auto after = Execute(session, Command("after", "debug.get_capture", args));
            CHECK(after["result"]["phase"] == "cancelled");
            CHECK(after["result"]["samples"].empty());
            CHECK(session.Client()->Call({.id = "withdrawn", .method = "operations/get", .params = queued}).HasError());
        }
        SECTION("retiring the workspace revokes queued samples without another frame") {
            const auto queued = QueueAndPump(session, Command("queued", "debug.get_capture", args));
            lifetime.RequestCancellation();
            CHECK(session.Client()->Call({.id = "withdrawn", .method = "operations/get", .params = queued}).HasError());
        }
        REQUIRE(authorized);
        CHECK(authorized());
        CHECK(session.Close().HasValue());
        CHECK_FALSE(authorized());
    }

    TEST_CASE("Approved viewport crops return bounded chunks to the exact MCP session", "[unit][editor][mcp][debug-capture]") {
        constexpr EditorViewportImageRegion region{1, 2, 256, 3};
        auto image = std::make_shared<EditorViewportImageArtifact>(
            EditorViewportImageArtifact{region, std::vector<std::byte>(region.Bytes(), std::byte{0xf0})});
        auto phase = EditorViewportImagePhase::Pending;
        auto publication = std::make_shared<const bool>(true);
        auto expiresAt = std::chrono::steady_clock::now() + 30s;
        std::function<bool()> authorized;
        std::function<void()> duringSourceRead;
        std::function<void()> duringStart;
        EditorDebugImageSource source{6, 19, 2, 3, 640, 480};
        const auto endpoint = std::make_shared<const EditorDebugCaptureEndpoint>(EditorDebugCaptureEndpoint{
            .project = "project-one",
            .authorizationRevision = 3,
            .owner = std::this_thread::get_id(),
            .start =
                [](const EditorDebugCaptureRequest &, std::function<bool()>) {
            return Result<std::uint64_t>::Success(12);
        },
            .read =
                [](std::uint64_t) {
            return std::optional<EditorDebugCaptureSnapshot>{};
        },
            .cancel =
                [](std::uint64_t) {
            return false;
        },
            .readImageSource =
                [&] {
            if (duringSourceRead)
                duringSourceRead();
            return std::optional{source};
        },
            .startImage =
                [&](EditorDebugImageSource expected, EditorViewportImageRegion requested, std::function<bool()> active) {
            CHECK(expected == source);
            CHECK(requested == region);
            authorized = std::move(active);
            if (duringStart)
                duringStart();
            return Result<std::uint64_t>::Success(12);
        },
            .readImage = [&](std::uint64_t id) -> std::optional<EditorViewportImageSnapshot> {
            CHECK(id == 12);
            return EditorViewportImageSnapshot{phase, image, publication, expiresAt};
        },
            .cancelImage =
                [&](std::uint64_t id) {
            CHECK(id == 12);
            phase = EditorViewportImagePhase::Cancelled;
            publication.reset();
            return true;
        },
        });
        const EditorCommandMcpAdmission admission{"capture-client", "project-one", 3, {std::string{EditorDebugCaptureGrant}}};
        auto opened = EditorCommandMcpSession::Create({.debugCapture = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        auto &session = *opened.Value();
        const auto readSource = [&] {
            const auto result = Execute(session, Command("image-source", "viewport.image_source", Json::object()));
            REQUIRE(result["status"] == "succeeded");
            return result["result"];
        };
        Json crop{{"source", readSource()}, {"x", 1}, {"y", 2}, {"width", 256}, {"height", 3}};
        enum class Expiry {
            None,
            SourceRead,
            Start
        };
        const auto expiry = GENERATE(Expiry::None, Expiry::SourceRead, Expiry::Start);
        if (expiry != Expiry::None) {
            auto registrations = MakeEditorDebugCaptureMcpTools(endpoint);
            REQUIRE(registrations.HasValue());
            const auto tool = std::ranges::find_if(registrations.Value(), [](const auto &entry) {
                return entry.descriptor.id.value == "viewport.capture_image";
            });
            REQUIRE(tool != registrations.Value().end());
            auto context = Test::Context({.clientIdentity = "capture-client",
                                          .capabilities = {std::string{EditorDebugCaptureGrant}},
                                          .projectIdentity = "project-one",
                                          .authorizationRevision = 3});
            const auto expire = [&] {
                context.deadline = std::chrono::steady_clock::time_point::min();
            };
            if (expiry == Expiry::SourceRead) {
                duringSourceRead = expire;
            } else {
                duringStart = expire;
            }
            const auto result = tool->adapter->Invoke(crop, context);
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == McpErrors::RequestCancelled.code.Value());
            if (duringStart) {
                REQUIRE(authorized);
                CHECK_FALSE(authorized());
                CHECK(phase == EditorViewportImagePhase::Cancelled);
                CHECK_FALSE(publication);
            } else {
                CHECK_FALSE(authorized);
                CHECK(phase == EditorViewportImagePhase::Pending);
            }
            return;
        }
        const auto stale = Command("stale-image", "viewport.capture_image", crop);
        Approve(session, stale);
        ++source.viewportRevision;
        CHECK(Execute(session, stale)["status"] == "failed");
        CHECK_FALSE(authorized);

        crop["source"] = readSource();
        const auto start = Command("start-image", "viewport.capture_image", crop);
        CHECK(session.Client()->Call(start).HasError());
        Approve(session, start);
        const auto started = Execute(session, start);
        REQUIRE(started["status"] == "succeeded");
        const auto args = started["result"];
        const auto pending = Execute(session, Command("pending-image", "debug.get_image", args));
        CHECK(pending["result"]["phase"] == "pending");
        CHECK_FALSE(pending["result"].contains("data"));

        phase = EditorViewportImagePhase::Ready;
        SECTION("prepared pixels cannot be replayed or delivered once the source revokes them") {
            const auto client = session.Client();
            auto operation = QueueAndPump(session, Command("once", "debug.get_image", args));
            const auto poll = [&](std::string method) {
                return client->Call({.id = "status-image", .method = std::move(method), .params = operation});
            };
            CHECK(poll("operations/cancel").HasError());
            const auto result = poll("operations/get");
            REQUIRE(result.HasValue());
            CHECK(result.Value()["result"].contains("data"));
            CHECK(poll("operations/get").HasError());

            operation = QueueAndPump(session, Command("revoked", "debug.get_image", args));
            publication.reset();
            CHECK(poll("operations/get").HasError());
        }
        SECTION("expiry prevents publication") {
            expiresAt = std::chrono::steady_clock::now() - 1ms;
            CHECK(Execute(session, Command("expired", "debug.get_image", args))["status"] == "failed");
        }
        SECTION("approved chunks preserve offset, dimensions, and session ownership") {
            const auto first = Execute(session, Command("first-chunk", "debug.get_image", args));
            REQUIRE(first["status"] == "succeeded");
            CHECK(first["result"]["totalBytes"] == 3072);
            CHECK(first["result"]["encoding"] == "rgba8-hex");
            CHECK(first["result"]["data"].get<std::string>().size() == 4096);
            CHECK(first["result"]["data"].get<std::string>().starts_with("f0f0"));
            const auto next = first["result"]["nextOffset"];
            REQUIRE(next == 2048);
            const auto second = Execute(session, Command("second-chunk", "debug.get_image", {{"captureId", "12"}, {"offset", next}}));
            REQUIRE(second["status"] == "succeeded");
            CHECK(second["result"]["offset"] == 2048);
            CHECK(second["result"]["data"].get<std::string>().size() == 2048);
            CHECK_FALSE(second["result"].contains("nextOffset"));
            CHECK(Execute(session, Command("wrong-id", "debug.get_image", {{"captureId", "13"}}))["status"] != "succeeded");
            image->region.x = 3;
            CHECK(Execute(session, Command("wrong-region", "debug.get_image", args))["status"] != "succeeded");
            auto other = EditorCommandMcpSession::Create({.debugCapture = endpoint}, admission, Test::Authorization());
            REQUIRE(other.HasValue());
            CHECK(Execute(*other.Value(), Command("other-session", "debug.get_image", args))["status"] != "succeeded");

            const auto cancel = Command("cancel-image", "debug.cancel_image", args);
            CHECK(session.Client()->Call(cancel).HasError());
            Approve(session, cancel);
            CHECK(Execute(session, cancel)["result"]["cancelled"] == true);
            REQUIRE(authorized);
            CHECK(authorized());
            CHECK(session.Close().HasValue());
            CHECK_FALSE(authorized());
        }
    }

    TEST_CASE("Editor transform queries carry an exact numeric Scene fence across pages", "[unit][editor][mcp][inspection]") {
        std::vector<ObjectInspectionRequest> reads;
        const InspectionSceneRevision scene{7, 19};
        const auto reader = [&](const ObjectInspectionRequest &request) {
            reads.push_back(request);
            TransformInspectionPage page{.scene = scene};
            const auto end = std::min(request.objects.size(), request.offset + request.limit);
            for (std::size_t index = request.offset; index < end; ++index) {
                page.records.push_back({.local = {request.objects.at(index), {1, 2, 3}, {0, 0, 0, 1}, {1, 1, 1}},
                                        .localMatrixRowMajor = {1, 0, 0, 1, 0, 1, 0, 2, 0, 0, 1, 3, 0, 0, 0, 1},
                                        .worldMatrixRowMajor = {1, 0, 0, 4, 0, 1, 0, 2, 0, 0, 1, 3, 0, 0, 0, 1},
                                        .worldPivot = {4, 2, 3}});
            }
            if (end < request.objects.size())
                page.nextOffset = end;
            return Result<TransformInspectionPage>::Success(std::move(page));
        };
        const auto endpoint =
            std::make_shared<const EditorInspectionCommandEndpoint>(EditorInspectionCommandEndpoint{.project = "project-one",
                                                                                                    .authorizationRevision = 3,
                                                                                                    .owner = std::this_thread::get_id(),
                                                                                                    .readTransforms = reader});
        const auto policy = std::make_shared<McpAuthorization>(std::make_shared<Test::Entropy>());
        REQUIRE(policy->SetTrust("project-one", 3, true).HasValue());
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, policy);
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        const auto effect = session.ToolEffect("inspect.transforms");
        REQUIRE(effect.HasValue());
        CHECK(effect.Value() == McpToolEffect::Query);

        const auto first = Execute(session, Command("first", "inspect.transforms", {{"objects", {42, 9}}, {"limit", 1}}));
        REQUIRE(first.at("status") == "succeeded");
        CHECK(first["result"]["records"][0]["object"] == 42);
        CHECK(first["result"]["records"][0]["localMatrixRowMajor"].size() == 16);
        CHECK(first["result"]["records"][0]["localMatrixRowMajor"][3] == 1);
        CHECK(first["result"]["records"][0]["worldMatrixRowMajor"][3] == 4);
        CHECK(first["result"]["records"][0]["worldPivot"] == Json::array({4, 2, 3}));
        CHECK(first["result"]["nextOffset"] == 1);
        CHECK_FALSE(reads.front().expected);
        const auto missingFence = Execute(session, Command("no-fence", "inspect.transforms", {{"objects", {42, 9}}, {"offset", 1}}));
        CHECK(missingFence.at("status") == "failed");
        CHECK(reads.size() == 1);
        const auto second = Execute(session, Command("second", "inspect.transforms",
                                                     {{"objects", {42, 9}}, {"offset", 1}, {"scene", first["result"]["scene"]}}));
        REQUIRE(second.at("status") == "succeeded");
        CHECK(second["result"]["records"][0]["object"] == 9);
        CHECK_FALSE(second["result"].contains("nextOffset"));
        CHECK(reads.back().expected == scene);
        const auto oversize =
            Execute(session, Command("oversize", "inspect.transforms",
                                     {{"objects", std::vector<std::uint64_t>(ObjectInspectionRequest::MaximumObjects + 1, 42)}}));
        CHECK(oversize.at("status") == "failed");
        CHECK(reads.size() == 2);
        std::vector<std::uint64_t> ids(ObjectInspectionRequest::MaximumObjects);
        std::iota(ids.begin(), ids.end(), std::uint64_t{1});
        const auto full = Execute(session, Command("full", "inspect.transforms", {{"objects", ids}}));
        REQUIRE(full.at("status") == "succeeded");
        CHECK(full["result"]["records"].size() == ObjectInspectionRequest::MaximumObjects);
    }

    TEST_CASE("Grid inspection requires a positive step and reports signed world offsets", "[unit][editor][mcp][inspection]") {
        unsigned reads{};
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readGridOffsets = [&](const ObjectInspectionRequest &request) {
            ++reads;
            return Result<GridInspectionPage>::Success(
                {.scene = {7, 19}, .records = {MeasureInspectionGridOffset(request.objects.at(0), {1.25, -1.25, 2.0}, *request.gridStep)}});
        }});
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        const auto missing = Execute(session, Command("missing", "inspect.grid_offsets", {{"objects", {42}}}));
        CHECK(missing.at("status") == "failed");
        const auto zero = Execute(session, Command("zero", "inspect.grid_offsets", {{"objects", {42}}, {"gridStep", 0}}));
        CHECK(zero.at("status") == "failed");
        CHECK(reads == 0);
        const auto measured = Execute(session, Command("grid", "inspect.grid_offsets", {{"objects", {42}}, {"gridStep", 0.5}}));
        REQUIRE(measured.at("status") == "succeeded");
        const auto &row = measured["result"]["records"][0];
        CHECK(row["object"] == 42);
        CHECK(row["gridStep"] == 0.5);
        CHECK(row["snappedPosition"] == Json::array({1.5, -1.5, 2.0}));
        CHECK(row["offset"] == Json::array({0.25, -0.25, 0.0}));
        CHECK(reads == 1);
        const auto nearest = MeasureInspectionGridOffset(42, {1.4, -1.6, 0.1}, 1.0);
        CHECK((nearest.snappedPosition == std::array<double, 3>{1.0, -2.0, 0.0}));
    }

    TEST_CASE("Surface sampling preserves triangle winding and finite ray boundaries", "[unit][editor][mcp][inspection]") {
        const std::array<double, 3> a{0, 0, 0};
        const std::array<double, 3> b{0, 0, 2};
        const std::array<double, 3> c{2, 0, 0};
        InspectionSurfaceRay ray{{0.5, 3, 0.5}, {0, -1, 0}, 3};
        const auto hit = MeasureInspectionTriangle(ray, a, b, c);
        REQUIRE(hit);
        CHECK(hit->distance == 3.0);
        CHECK((hit->position == std::array<double, 3>{0.5, 0, 0.5}));
        CHECK((hit->normal == std::array<double, 3>{0, 1, 0}));
        CHECK(hit->slopeRadians == 0.0);
        const auto reverse = MeasureInspectionTriangle(ray, a, c, b);
        REQUIRE(reverse);
        CHECK((reverse->normal == std::array<double, 3>{0, -1, 0}));
        CHECK_FALSE(MeasureInspectionTriangle(ray, a, b, b));
        ray.maximumDistance = 2;
        CHECK_FALSE(MeasureInspectionTriangle(ray, a, b, c));
        ray.origin = {1.5, 1, 1.5};
        CHECK_FALSE(MeasureInspectionTriangle(ray, a, b, c));
        ray.origin = {0.5, 1, 0.5};
        ray.direction = {1, 0, 0};
        CHECK_FALSE(MeasureInspectionTriangle(ray, a, b, c));
    }

    TEST_CASE("Indexed surface sampling keeps the nearest hit and shares a strict triangle budget", "[unit][editor][mcp][inspection]") {
        using Point = std::array<double, 3>;
        const std::array<Point, 6> vertices{{{0, 0, 0}, {0, 0, 2}, {2, 0, 0}, {0, 1, 0}, {0, 1, 2}, {2, 1, 0}}};
        const std::array<std::uint32_t, 6> triangles{0, 1, 2, 3, 4, 5};
        const auto project = [&vertices](const std::uint32_t index) -> std::optional<Point> {
            if (index >= vertices.size())
                return std::nullopt;
            return vertices[index];
        };
        const InspectionSurfaceRay ray{{0.5, 3, 0.5}, {0, -1, 0}, 5};
        std::optional<InspectionSurfaceSample> nearest;
        std::size_t remaining = 1;
        CHECK(SampleInspectionTriangles(triangles, ray, project, nearest, remaining) == InspectionSurfaceScan::BudgetExceeded);
        CHECK(remaining == 1);
        CHECK_FALSE(nearest);
        remaining = 2;
        CHECK(SampleInspectionTriangles(triangles, ray, project, nearest, remaining) == InspectionSurfaceScan::Complete);
        CHECK(remaining == 0);
        REQUIRE(nearest);
        CHECK(nearest->distance == 2.0);
        const std::array<std::uint32_t, 3> malformed{0, 1, 6};
        remaining = 1;
        CHECK(SampleInspectionTriangles(malformed, ray, project, nearest, remaining) == InspectionSurfaceScan::GeometryUnavailable);
    }

    TEST_CASE("Surface inspection serializes a hit and a miss under the same Scene fence", "[unit][editor][mcp][inspection]") {
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readSurfaces = [](const ObjectInspectionRequest &request) {
            REQUIRE(request.surfaceRay);
            CHECK(request.surfaceRay->maximumDistance == 5.0);
            CHECK((request.surfaceRay->origin == std::array<double, 3>{0.5, 3, 0.5}));
            const auto sample = MeasureInspectionTriangle(*request.surfaceRay, {0, 0, 0}, {0, 0, 2}, {2, 0, 0});
            return Result<SurfaceInspectionPage>::Success(
                {.scene = {7, 19}, .records = {{request.objects.at(0), sample}, {request.objects.at(1), std::nullopt}}});
        }});
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        const auto missing = Execute(session, Command("missing", "inspect.surfaces", {{"objects", {42, 9}}}));
        CHECK(missing.at("status") == "failed");
        const Json ray{{"origin", {0.5, 3, 0.5}}, {"direction", {0, -1, 0}}, {"maximumDistance", 5}};
        const auto measured = Execute(session, Command("surface", "inspect.surfaces", {{"objects", {42, 9}}, {"ray", ray}}));
        REQUIRE(measured.at("status") == "succeeded");
        CHECK(measured["result"]["scene"]["revision"] == 19);
        const auto &rows = measured["result"]["records"];
        CHECK(rows[0]["object"] == 42);
        CHECK(rows[0]["sample"]["normal"] == Json::array({0, 1, 0}));
        CHECK(rows[1]["object"] == 9);
        CHECK_FALSE(rows[1].contains("sample"));
    }

    TEST_CASE("Collider inspection fences continuation and redacts asset-backed shapes", "[unit][editor][mcp][inspection]") {
        const InspectionSceneRevision scene{7, 19};
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readCollisions = [scene](const ObjectInspectionRequest &request) {
            InspectedCollider row{.object = request.objects.at(0),
                                  .slot = 1,
                                  .bodyObject = 9,
                                  .bodySlot = 4,
                                  .rotationXYZW = {0, 0, 0, 1},
                                  .scale = {1, 1, 1},
                                  .shape = InspectedColliderBox{{1, 2, 3}},
                                  .enabled = true};
            if (request.offset) {
                CHECK(request.expected == scene);
                CHECK(request.offset == 16);
                row.slot = 17;
                row.shape = InspectedColliderAsset{};
                return Result<CollisionInspectionPage>::Success({.scene = scene, .records = {row}});
            }
            CollisionInspectionPage page{.scene = scene, .records = std::vector<InspectedCollider>(16, row), .nextOffset = 16};
            page.records[1].shape = InspectedColliderSphere{2};
            page.records[2].shape = InspectedColliderCapsule{1, 2};
            page.records[3].shape = InspectedColliderPlane{{0, 1, 0}, -3};
            return Result<CollisionInspectionPage>::Success(std::move(page));
        }});
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        CHECK(Execute(session, Command("multiple", "inspect.collisions", {{"objects", {42, 9}}})).at("status") == "failed");
        CHECK(Execute(session, Command("unfenced", "inspect.collisions", {{"objects", {42}}, {"offset", 16}})).at("status") == "failed");
        const auto first = Execute(session, Command("colliders", "inspect.collisions", {{"objects", {42}}}));
        REQUIRE(first.at("status") == "succeeded");
        const auto &payload = first["result"];
        REQUIRE(payload["records"].size() == 16);
        CHECK(payload["records"][0]["shape"]["halfExtentsMeters"] == Json::array({1, 2, 3}));
        CHECK(payload["records"][1]["shape"]["radiusMeters"] == 2);
        CHECK(payload["records"][2]["shape"]["cylindricalHalfHeightMeters"] == 2);
        CHECK(payload["records"][3]["shape"]["signedDistanceMeters"] == -3);
        const auto second = Execute(session, Command("tail", "inspect.collisions",
                                                     {{"objects", {42}}, {"offset", payload["nextOffset"]}, {"scene", payload["scene"]}}));
        REQUIRE(second.at("status") == "succeeded");
        CHECK(second["result"]["records"][0]["bodyObject"] == 9);
        CHECK((second["result"]["records"][0]["shape"] == Json{{"kind", "asset"}}));
    }

    TEST_CASE("Penetration inspection accepts an exact body pair and a project channel", "[unit][editor][mcp][inspection]") {
        const std::string channel = "5d45c3ed-ffa0-447e-a44f-a700b729d2f1";
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readPenetrations = [&channel](const ObjectInspectionRequest &request) {
            CHECK(request.physicsChannel == channel);
            CHECK(request.objects.size() == 2);
            InspectedPenetration row{request.objects[0], request.objects[1], InspectionPenetrationSample{0.25F, {1, 2, 3}}};
            return Result<PenetrationInspectionPage>::Success({.scene = {7, 19}, .records = {row}});
        }});
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        CHECK(Execute(session, Command("missing", "inspect.penetrations", {{"objects", {42, 9}}})).at("status") == "failed");
        CHECK(Execute(session, Command("extra", "inspect.penetrations", {{"objects", {42, 9, 7}}, {"channel", channel}})).at("status") ==
              "failed");
        const auto measured =
            Execute(session, Command("penetration", "inspect.penetrations", {{"objects", {42, 9}}, {"channel", channel}}));
        REQUIRE(measured.at("status") == "succeeded");
        const auto &row = measured["result"]["records"][0];
        CHECK(row["object"] == 42);
        CHECK(row["referenceObject"] == 9);
        CHECK(row["sample"]["depthMeters"] == 0.25);
        CHECK(row["sample"]["originFramePositionMeters"] == Json::array({1, 2, 3}));
    }

    TEST_CASE("Oriented inspection bounds contain reflected scaled and sheared geometry", "[unit][editor][mcp][inspection]") {
        const std::array<InspectionVector, 3> columns{{{0, 2, 0}, {-3, 1, 0}, {0, 0, -4}}};
        const auto box = MeasureInspectionOrientedBounds({0, 0, 0}, {2, 4, 6}, columns, {10, 20, 30});
        REQUIRE(box);
        CHECK((box->center == InspectionVector{4, 24, 18}));
        CHECK((box->axes == std::array<InspectionVector, 3>{{{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}}}));
        CHECK((box->halfExtents == InspectionVector{4, 6, 12}));
        CHECK(box->volume == 2304);
        auto singular = columns;
        singular[1] = singular[0];
        CHECK_FALSE(MeasureInspectionOrientedBounds({0, 0, 0}, {2, 4, 6}, singular, {}));
    }

    TEST_CASE("A full bounds page includes both enclosures within the MCP result budget", "[unit][editor][mcp][inspection]") {
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readBounds = [](const ObjectInspectionRequest &request) {
            const std::array<InspectionVector, 3> identity{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
            BoundsInspectionPage page{.scene = {7, 19}};
            for (const auto id : request.objects)
                page.records.push_back({id, {-1, 0, 2}, {1, 4, 6}, MeasureInspectionOrientedBounds({-1, 0, 2}, {1, 4, 6}, identity, {})});
            return Result<BoundsInspectionPage>::Success(std::move(page));
        }});
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        std::vector<std::uint64_t> ids(ObjectInspectionRequest::MaximumObjects);
        std::iota(ids.begin(), ids.end(), std::uint64_t{1});
        const auto status = Execute(*opened.Value(), Command("full", "inspect.bounds", {{"objects", ids}}));
        REQUIRE(status.at("status") == "succeeded");
        const auto &rows = status["result"]["records"];
        REQUIRE(rows.size() == ids.size());
        CHECK(rows.back()["center"] == Json::array({0, 2, 4}));
        CHECK(rows.back()["oriented"]["halfExtents"] == Json::array({1, 2, 2}));
        CHECK(rows.back()["oriented"]["volume"] == 32);
    }

    TEST_CASE("Visual diagnostics clip before perspective division and measure projected overlap", "[unit][editor][mcp][inspection]") {
        std::array<InspectionClipPoint, 8> corners{};
        for (std::size_t index = 0; index < corners.size(); ++index) {
            corners[index] = {(index & 1U) ? 1.0 : -1.0, (index & 2U) ? 1.0 : -1.0, (index & 4U) ? 1.0 : -1.0, (index & 4U) ? 3.0 : 1.0};
        }
        auto crossing = MeasureInspectionViewport(1, corners, {});
        REQUIRE(crossing.regionBounds);
        CHECK(crossing.clipped);
        CHECK((crossing.regionBounds->minimum == std::array<double, 2>{0.25, 0.25}));
        CHECK((crossing.regionBounds->maximum == std::array<double, 2>{0.75, 0.75}));
        const auto cropped = MeasureInspectionViewport(1, corners, {{0.5, 0}, {1, 1}});
        REQUIRE(cropped.regionBounds);
        CHECK(cropped.regionBounds->minimum[0] == 0.5);
        auto outside = MeasureInspectionViewport(3, corners, {{0, 0}, {0.125, 0.125}});
        CHECK_FALSE(outside.regionBounds);
        const auto peer = InspectedVisualIssues{.object = 2, .regionBounds = InspectionViewportRect{{0.5, 0.25}, {1, 0.75}}};
        std::array rows{crossing, peer, outside};
        MeasureInspectionViewportOverlaps(rows);
        REQUIRE(rows[0].largestOverlap);
        CHECK(rows[0].largestOverlap->object == 2);
        CHECK(rows[0].largestOverlap->area == 0.125);
        CHECK_FALSE(rows[2].largestOverlap);
        for (auto &point : corners)
            point[2] = point[3] + 1.0;
        CHECK_FALSE(MeasureInspectionViewport(4, corners, {}).regionBounds);
    }

    TEST_CASE("Visual inspection requires one bounded region and serializes its evidence", "[unit][editor][mcp][inspection]") {
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readVisualIssues = [](const ObjectInspectionRequest &request) {
            REQUIRE(request.viewportRegion);
            CHECK(request.viewportRegion->aspect == 2.0F);
            CHECK(request.viewportRegion->rect.maximum[0] == 0.75);
            return Result<VisualInspectionPage>::Success(
                {.scene = {7, 19},
                 .records = {{.object = request.objects.at(0),
                              .regionBounds = request.viewportRegion->rect,
                              .clipped = true,
                              .largestOverlap = InspectionViewportOverlap{request.objects.at(1), 0.25}},
                             {.object = request.objects.at(1),
                              .regionBounds = InspectionViewportRect{{0.25, 0}, {0.5, 1}},
                              .largestOverlap = InspectionViewportOverlap{request.objects.at(0), 0.25}},
                             {.object = request.objects.at(2)}}});
        }});
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        CHECK(Execute(session, Command("missing", "inspect.visual_issues", {{"objects", {42, 9}}})).at("status") == "failed");
        const Json region{{"minimum", {0.25, 0}}, {"maximum", {0.75, 1}}, {"aspect", 2}};
        CHECK(Execute(session, Command("pages", "inspect.visual_issues", {{"objects", {42, 9}}, {"viewportRegion", region}, {"limit", 1}}))
                  .at("status") == "failed");
        const auto status =
            Execute(session, Command("visual", "inspect.visual_issues", {{"objects", {42, 9, 17}}, {"viewportRegion", region}}));
        REQUIRE(status.at("status") == "succeeded");
        const auto &rows = status["result"]["records"];
        CHECK(rows[0]["clipped"] == true);
        CHECK(rows[0]["largestOverlap"]["area"] == 0.25);
        CHECK(rows[0]["largestOverlap"]["object"] == 9);
        CHECK(rows[1]["largestOverlap"]["object"] == 42);
        CHECK_FALSE(rows[2].contains("regionBounds"));
    }

    TEST_CASE("Bounds pages and explicit unavailable errors match across MCP adapters", "[unit][editor][mcp][inspection]") {
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readBounds = [](const ObjectInspectionRequest &request) {
            using Output = Result<BoundsInspectionPage>;
            if (request.objects.front() == 9)
                return Output::Failure(MakeError(ErrorCodeDescriptor{.domain = ErrorDomainId{"editor.inspection"},
                                                                     .code = ErrorCode{"bounds_unavailable"},
                                                                     .defaultSeverity = ErrorSeverity::Warning}));
            const std::array<InspectionVector, 3> identity{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
            return Output::Success(
                {.scene = {7, 19},
                 .records = {{42, {-1, 0, 2}, {1, 4, 6}, MeasureInspectionOrientedBounds({-1, 0, 2}, {1, 4, 6}, identity, {})}}});
        }});
        const auto policy = Test::Authorization();
        auto registry = std::make_shared<McpToolRegistry>(policy);
        const std::vector<std::string> grants{std::string{EditorSceneInspectionGrant}};
        auto registrations = MakeEditorInspectionMcpTools(endpoint);
        REQUIRE(registrations.HasValue());
        const auto revision = registry->Publish(std::move(registrations).Value(), grants);
        REQUIRE(revision.HasValue());
        const auto controller = McpController::Create(registry, {}, policy);
        REQUIRE(controller.HasValue());
        REQUIRE(controller.Value()->BindOwner(McpOwnerContext::Editor).HasValue());
        const auto manager = McpSessionManager::Create(controller.Value(), {}, policy);
        REQUIRE(manager.HasValue());
        const auto admission = Test::Authenticate({.clientIdentity = "inspect-fixture",
                                                   .capabilities = grants,
                                                   .projectIdentity = "project-one",
                                                   .authorizationRevision = 3,
                                                   .registryRevision = revision.Value()},
                                                  policy);
        const auto embedded = McpInProcessAdapter::Start(manager.Value(), admission);
        const auto local = McpLocalTransport::Start(manager.Value(), admission);
        REQUIRE(embedded.HasValue());
        REQUIRE(local.HasValue());

        const auto framed = [&](const McpRequest &request) {
            const auto response = local.Value()->Feed(
                Json{{"jsonrpc", "2.0"}, {"id", request.id}, {"method", request.method}, {"params", request.params}}.dump() + "\n");
            REQUIRE(response.HasValue());
            REQUIRE(response.Value().size() == 1);
            return Json::parse(response.Value().front()).at("result");
        };
        for (const auto object : {42, 9}) {
            const auto request = Command("bounds", "inspect.bounds", {{"objects", {object}}});
            const auto first = embedded.Value()->Call(request);
            REQUIRE(first.HasValue());
            const auto second = framed(request);
            REQUIRE(controller.Value()->Pump(McpOwnerContext::Editor).Value() == 2);
            const auto result = embedded.Value()->Call(
                {.id = "result", .method = "operations/get", .params = {{"operationId", first.Value().at("operationId")}}});
            REQUIRE(result.HasValue());
            const auto peer = framed({.id = "result", .method = "operations/get", .params = {{"operationId", second.at("operationId")}}});
            CHECK(result.Value().at("result") == peer.at("result"));
            CHECK(result.Value().at("error") == peer.at("error"));
            if (object == 42) {
                CHECK(peer["status"] == "succeeded");
                CHECK(peer["result"]["records"][0]["maximum"] == Json::array({1, 4, 6}));
            } else {
                CHECK(peer["status"] == "failed");
                CHECK(peer["error"]["code"] == "bounds_unavailable");
            }
        }
    }

    TEST_CASE("Component counts and committed viewport counts are separately discovered and read-only", "[unit][editor][mcp][inspection]") {
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readComponents =
                                                [](const ObjectInspectionRequest &request) {
            InspectedComponents record{.object = request.objects.front()};
            record.counts.front() = 1;
            record.counts.back() = 3;
            return Result<ComponentInspectionPage>::Success({.scene = {7, 19}, .records = {record}});
        },
                                            .readGeometry = [](const ObjectInspectionRequest &request) {
            return Result<GeometryInspectionPage>::Success(
                {.scene = {7, 19}, .records = {{.object = request.objects.front(), .instances = 2, .vertices = 30, .triangles = 14}}});
        }});
        const EditorCommandMcpAdmission admission{"numeric-reader", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        REQUIRE(session.ToolEffect("inspect.components").HasValue());
        REQUIRE(session.ToolEffect("inspect.rendering").HasValue());
        CHECK(session.ToolEffect("inspect.components").Value() == McpToolEffect::Query);
        CHECK(session.ToolEffect("inspect.rendering").Value() == McpToolEffect::Query);
        CHECK(session.ToolEffect("inspect.bounds").HasError());
        const auto components = Execute(session, Command("components", "inspect.components", {{"objects", {42}}}));
        REQUIRE(components["status"] == "succeeded");
        const auto &counts = components["result"]["records"][0]["counts"];
        CHECK(counts.size() == InspectedComponents::Names.size());
        CHECK(counts["camera"] == 1);
        CHECK(counts["colliders"] == 0);
        CHECK(counts["navigationSources"] == 3);
        const auto rendering = Execute(session, Command("geometry", "inspect.rendering", {{"objects", {42}}}));
        REQUIRE(rendering["status"] == "succeeded");
        CHECK(rendering["result"]["records"][0] == Json({{"object", 42}, {"instances", 2}, {"vertices", 30}, {"triangles", 14}}));
    }

    TEST_CASE("Bounds measurements distinguish disjoint, intersecting and touching axes", "[unit][editor][mcp][inspection]") {
        const InspectedBounds reference{17, {0, 0, 0}, {2, 2, 2}};
        const auto separated = MeasureInspectionDistance(reference, {42, {5, -6, 1}, {6, -4, 3}}, 0.5);
        CHECK(separated.gap == 5);
        CHECK((separated.nearestReference == std::array<double, 3>{2, 0, 1}));
        CHECK((separated.nearestTarget == std::array<double, 3>{5, -4, 1}));
        CHECK((separated.overlapDepth == std::array<double, 3>{0, 0, 1}));
        CHECK(separated.forwardAngleRadians == 0.5);
        const auto overlap = MeasureInspectionDistance(reference, {42, {1, 1, 1}, {3, 3, 3}}, 0);
        CHECK(overlap.gap == 0);
        CHECK(overlap.nearestReference == overlap.nearestTarget);
        CHECK((overlap.overlapDepth == std::array<double, 3>{1, 1, 1}));
        const auto contact = MeasureInspectionDistance(reference, {42, {2, 2, 2}, {4, 4, 4}}, 0);
        CHECK(contact.gap == 0);
        CHECK((contact.overlapDepth == std::array<double, 3>{0, 0, 0}));
    }

    TEST_CASE("Distance inspection requires an exact reference ID before dispatch", "[unit][editor][mcp][inspection]") {
        unsigned reads{};
        const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
            EditorInspectionCommandEndpoint{.project = "project-one",
                                            .authorizationRevision = 3,
                                            .owner = std::this_thread::get_id(),
                                            .readDistances = [&](const ObjectInspectionRequest &request) {
            ++reads;
            REQUIRE(request.referenceObject == 17);
            const InspectedBounds reference{*request.referenceObject, {0, 0, 0}, {2, 2, 2}};
            const InspectedBounds target{request.objects.front(), {5, -6, 1}, {6, -4, 3}};
            return Result<DistanceInspectionPage>::Success(
                {.scene = {7, 19}, .records = {MeasureInspectionDistance(reference, target, 0.5)}});
        }});
        const EditorCommandMcpAdmission admission{"distance-reader", "project-one", 3, {std::string{EditorSceneInspectionGrant}}};
        const auto opened = EditorCommandMcpSession::Create({.inspection = endpoint}, admission, Test::Authorization());
        REQUIRE(opened.HasValue());
        const auto &session = *opened.Value();
        const auto denied = Execute(session, Command("missing-reference", "inspect.distances", {{"objects", {42}}}));
        CHECK(denied["status"] == "failed");
        CHECK(reads == 0);
        const auto result = Execute(session, Command("measure", "inspect.distances", {{"objects", {42}}, {"referenceObject", 17}}));
        REQUIRE(result["status"] == "succeeded");
        const auto &record = result["result"]["records"][0];
        CHECK(record["referenceObject"] == 17);
        CHECK(record["object"] == 42);
        CHECK(record["gap"] == 5);
        CHECK(record["forwardAngleRadians"] == 0.5);
        CHECK(reads == 1);
    }

    TEST_CASE("Editor command sessions bind grants and approvals to one active workspace", "[unit][editor][mcp]") {
        int presentations{};
        const auto source = std::make_shared<EditorSourceCommandEndpoint>(
            EditorSourceCommandEndpoint{"project-one", 3, std::this_thread::get_id(),
                                        [&](const SourceDocumentId &, std::optional<EditorSourceCommandPosition>, const auto &) {
            ++presentations;
            return Result<void>::Success();
        }});
        const EditorCommandMcpAdmission admission{"local-client", "project-one", 3, {std::string{EditorSourcePresentationGrant}}};
        const auto policy = std::make_shared<McpAuthorization>(std::make_shared<Test::Entropy>());
        CHECK(EditorCommandMcpSession::Create({.source = source}, admission, policy).HasError());
        REQUIRE(policy->SetTrust("project-one", 3, true).HasValue());
        CHECK(EditorCommandMcpSession::Create({}, admission, policy).HasError());
        auto foreign = admission;
        foreign.project = "other-project";
        CHECK(EditorCommandMcpSession::Create({.source = source}, foreign, policy).HasError());

        auto opened = EditorCommandMcpSession::Create({.source = source}, admission, policy);
        REQUIRE(opened.HasValue());
        auto &session = *opened.Value();
        const auto client = session.Client();
        const auto open = Command("request", "editor.source.open", {{"path", "main.cpp"}});
        CHECK(client->Call(open).HasError());
        const auto denied = session.RequestApproval(open);
        REQUIRE(denied.HasValue());
        CHECK(session.Decide(denied.Value(), false).HasValue());
        CHECK(session.Decide(denied.Value(), true).HasError());
        CHECK(client->Call(open).HasError());

        Approve(session, open);
        auto changed = open;
        changed.params["arguments"]["path"] = "other.cpp";
        CHECK(client->Call(changed).HasError());
        CHECK(Execute(session, open).at("status") == "succeeded");
        CHECK(client->Call(open).HasError());

        const auto queued = Command("queued", "editor.source.open", {{"path", "main.cpp"}});
        Approve(session, queued);
        REQUIRE(client->Call(queued).HasValue());
        REQUIRE(policy->SetTrust("project-one", 4, false).HasValue());
        REQUIRE(session.Pump().HasValue());
        CHECK(presentations == 1);
        CHECK(session.RequestApproval(queued).HasError());
        CHECK(session.Close().HasValue());
        CHECK(client->Call(queued).HasError());
    }

    /** @brief Owns the source leases published and revoked by the test workspace host. */
    struct SourceWorkspace {
        int presentations{};
        std::vector<std::uint64_t> revisions;
        std::shared_ptr<const EditorSourceCommandEndpoint> endpoint;
        const std::vector<std::string> grants{std::string{EditorSourcePresentationGrant}};
        EditorMcpWorkspaceHost host{std::make_shared<Test::Entropy>()};

        EditorWorkspaceCommandAccess Workspace(const std::string &project) {
            return EditorWorkspaceCommandAccess{
                .projectIdentity = project,
                .bind =
                    [this, project](const std::uint64_t revision) {
                revisions.push_back(revision);
                endpoint = std::make_shared<EditorSourceCommandEndpoint>(
                    EditorSourceCommandEndpoint{project, revision, std::this_thread::get_id(),
                                                [this](const SourceDocumentId &, std::optional<EditorSourceCommandPosition>, const auto &) {
                    ++presentations;
                    return Result<void>::Success();
                }});
                return EditorWorkspaceCommandEndpoints{.source = endpoint};
            },
                .revoke =
                    [this] {
                endpoint.reset();
            },
            };
        }
    };

    TEST_CASE_METHOD(SourceWorkspace, "The editor MCP host exposes and cancels the live request", "[unit][editor][mcp]") {
        CHECK_FALSE(host.ReadMcpStatus({}));
        CHECK(host.Open("operator", grants).HasError());
        REQUIRE(host.Attach(Workspace("first")).HasValue());
        CHECK(revisions.empty());
        auto old = host.Open("operator", grants);
        REQUIRE(old.HasValue());
        const auto initial = host.ReadMcpStatus({});
        REQUIRE(initial);
        CHECK(initial->capabilities == grants);
        CHECK(initial->requests.empty());
        CHECK_FALSE(host.ReadMcpStatus(initial->revision));
        CHECK(host.Open("second-client", grants).HasError());
        const auto command = Command("first-request", "editor.source.open", {{"path", "main.cpp"}});
        Approve(*host.ActiveSession(), command);
        const auto accepted = old.Value()->Call(command);
        REQUIRE(accepted.HasValue());
        const auto id = accepted.Value().at("operationId").get<std::uint64_t>();
        const auto active = host.ReadMcpStatus(initial->revision);
        REQUIRE(active);
        REQUIRE(active->requests.size() == 1);
        CHECK(active->requests.front().id == id);
        CHECK(active->requests.front().tool == "editor.source.open");
        CHECK_FALSE(active->requests.front().running);
        REQUIRE(host.CancelMcpRequest(active->revision.session, id).HasValue());
        const auto cancelled = old.Value()->Call({.id = "cancelled-status", .method = "operations/get", .params = {{"operationId", id}}});
        REQUIRE(cancelled.HasValue());
        CHECK(cancelled.Value().at("status") == "cancelled");
        const auto afterCancel = host.ReadMcpStatus(active->revision);
        REQUIRE(afterCancel);
        CHECK(afterCancel->requests.empty());
        REQUIRE(host.PumpWorkspaceCommands().HasValue());
        CHECK(presentations == 0);
    }

    TEST_CASE_METHOD(SourceWorkspace, "The editor MCP host retires command authority on a workspace switch", "[unit][editor][mcp]") {
        REQUIRE(host.Attach(Workspace("first")).HasValue());
        auto old = host.Open("operator", grants);
        REQUIRE(old.HasValue());
        const auto initial = host.ReadMcpStatus({});
        REQUIRE(initial);
        const auto command = Command("first-request", "editor.source.open", {{"path", "main.cpp"}});
        Approve(*host.ActiveSession(), command);
        REQUIRE(old.Value()->Call(command).HasValue());
        REQUIRE(host.Detach().HasValue());
        const auto retired = host.ReadMcpStatus(initial->revision);
        REQUIRE(retired);
        CHECK(retired->revision.session.principal == 0);
        CHECK_FALSE(endpoint);
        CHECK(old.Value()->Call(command).HasError());
        CHECK(presentations == 0);

        REQUIRE(host.Attach(Workspace("replacement")).HasValue());
        auto current = host.Open("operator", grants);
        REQUIRE(current.HasValue());
        REQUIRE(revisions.size() == 2);
        CHECK(revisions[1] > revisions[0]);
        CHECK(current.Value()->Call(command).HasError());
        Approve(*host.ActiveSession(), command);
        const auto replacement = current.Value()->Call(command);
        REQUIRE(replacement.HasValue());
        const auto replacementId = replacement.Value().at("operationId").get<std::uint64_t>();
        CHECK(host.CancelMcpRequest(initial->revision.session, replacementId).HasError());
        CHECK(host.RevokeMcpSession(initial->revision.session).HasError());
        REQUIRE(host.PumpWorkspaceCommands().HasValue());
        CHECK(presentations == 1);
        const auto live = host.ReadMcpStatus({});
        REQUIRE(live);
        REQUIRE(host.RevokeMcpSession(live->revision.session).HasValue());
        CHECK_FALSE(endpoint);
        CHECK(current.Value()->Call(command).HasError());
    }
}  // namespace
