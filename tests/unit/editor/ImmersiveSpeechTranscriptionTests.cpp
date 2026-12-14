#include "AgentTurnMcp.h"
#include "EditorInspectionMcpTools.h"
#include "Horo/Audio/AudioErrors.h"
#include "Horo/XR/XRSpatialHitTest.h"
#include "ImmersiveSpeechTestSupport.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>

namespace Horo::Editor {
    namespace {
        using namespace Tests::ImmersiveSpeech;

        TEST_CASE("Immersive listening preserves permission loss and missing input from the capture owner", "[agent][immersive][speech]") {
            using enum SpeechTranscriptionStatus;
            namespace CaptureErrors = Audio::AudioErrors;
            CHECK(ClassifySpeechCaptureFailure(MakeError(CaptureErrors::CapturePermissionDenied)) == CapturePermissionDenied);
            CHECK(ClassifySpeechCaptureFailure(MakeError(CaptureErrors::CaptureDeviceLost)) == CaptureDeviceLost);
            CHECK(ClassifySpeechCaptureFailure(MakeError(CaptureErrors::DeviceUnavailable)) == CaptureDeviceLost);
            CHECK(ClassifySpeechCaptureFailure(WrapError(CaptureErrors::BackendFailed, MakeError(CaptureErrors::CaptureDeviceLost))) ==
                  CaptureDeviceLost);
            CHECK(ClassifySpeechCaptureFailure(MakeError(CaptureErrors::OperationCancelled)) == CaptureInterrupted);
            CHECK(ClassifySpeechCaptureFailure(MakeError(EditorSpeechCaptureDurationLimit)) == CaptureLimitExceeded);
        }

        TEST_CASE("Immersive replay binds speech and pointing to an inert registered Scene draft", "[agent][immersive][replay]") {
            using enum Agent::AgentTurnStatus;
            SpeechFixture fixture;
            fixture.mode = ImmersiveAuthoringMode::Simulate;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            const auto &identity = context.Identity();
            auto ray = SpatialObservation(context, 1, 1'010'000, 1'012'000);
            ray.candidate.shape = Math::Ray{{}, {0, 0, -1}, 0, 5};
            ray.controllerPress = ImmersiveControllerPress{{5, 1'009'000}, {5, 1'012'000}};
            ray.pointing = ImmersivePointingHits{.worldGeneration = identity.worldGeneration,
                                                 .structuralRevision = 9,
                                                 .hits = {{{{42}, 2, {0, 0, -2}}}},
                                                 .count = 1};
            const auto aligned =
                ImmersiveCommandEnvelope::Assemble(context, speech, ImmersiveSpatialHistoryView{context, ray.cutoff, std::span{&ray, 1}});
            REQUIRE(aligned.status == ImmersiveCommandStatus::Aligned);
            REQUIRE(aligned.envelope);
            const auto pointing =
                CollectImmersivePointingHits(aligned.envelope->Spatial(), identity.worldGeneration, ImmersivePointingReviewKind::Objects);
            REQUIRE(pointing);
            REQUIRE(pointing->count == 1);
            const auto object = pointing->hits.front().object.value;
            REQUIRE(object == 42);

            std::size_t staged{};
            const auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(
                EditorInspectionCommandEndpoint{.project = "replay-project",
                                                .authorizationRevision = 1,
                                                .owner = std::this_thread::get_id(),
                                                .proposeEdits = [&](auto, auto, auto, auto, auto, auto, auto) {
                ++staged;
                return Result<std::uint64_t>::Success(1);
            }});
            auto registrations = MakeEditorInspectionMcpTools(endpoint);
            REQUIRE(registrations.HasValue());
            const std::array grants{std::string{EditorSceneProposalGrant}};
            const std::array tools{std::string{"scene.propose_edits"}};
            auto registry = std::make_shared<Mcp::McpToolRegistry>();
            REQUIRE(registry->Publish(std::move(registrations).Value(), grants).HasValue());
            CancellationSource toolApproval;
            const auto catalog = fixture.owner.CaptureMcpCatalog(context, registry, grants, tools, toolApproval.Token());
            REQUIRE(catalog);
            Agent::ModelRequest prompt{.model = "replay",
                                       .messages = {
                                           {.role = Agent::ModelRole::User, .text = std::string{speech.PreviewText(Kind::Final)}}}};
            auto stagedRequest = fixture.owner.CaptureMcpPlan(context, std::move(prompt), *catalog);
            REQUIRE(stagedRequest);

            ReplayModel model;
            const nlohmann::json transform{{"object", object},
                                           {"translation", {1, 2, 3}},
                                           {"rotationXYZW", {0, 0, 0, 1}},
                                           {"scale", {1, 1, 1}}};
            nlohmann::json arguments{{"scene", {{"epoch", identity.documentOpening}, {"revision", identity.documentRevision}}},
                                     {"renames", {{{"object", object}, {"name", "Reviewed object"}}}}};
            auto expected = Completed;
            std::stop_source cancellation;
            SECTION("valid simulated context reaches read-only review") {}
            SECTION("different properties on the same object share one review target") {
                arguments["transforms"] = nlohmann::json::array({transform});
                arguments["lights"] = nlohmann::json::array({{{"object", object}, {"enabled", false}}});
            }
            SECTION("conflicting transforms fail before a review can be shown") {
                auto conflicting = transform;
                conflicting["translation"][0] = 5;
                arguments["transforms"] = nlohmann::json::array({transform, conflicting});
                expected = InvalidModelResponse;
            }
            SECTION("conflicting names fail before a review can be shown") {
                arguments["renames"].push_back({{"object", object}, {"name", "Other name"}});
                expected = InvalidModelResponse;
            }
            SECTION("conflicting light states fail before a review can be shown") {
                arguments["lights"] =
                    nlohmann::json::array({{{"object", object}, {"enabled", false}}, {{"object", object}, {"enabled", true}}});
                expected = InvalidModelResponse;
            }
            SECTION("a zero quaternion cannot produce a scene review") {
                auto invalid = transform;
                invalid["rotationXYZW"] = {0, 0, 0, 0};
                arguments["transforms"] = nlohmann::json::array({invalid});
                expected = InvalidModelResponse;
            }
            SECTION("stale proposal revision drops the model tool") {
                arguments["scene"]["revision"] = identity.documentRevision + 1;
                expected = ContextDenied;
            }
            SECTION("unclassified model arguments fail the registered schema") {
                arguments["unexpected"] = true;
                expected = InvalidModelResponse;
            }
            SECTION("XR context retirement stops provider dispatch") {
                fixture.owner.Revoke();
                expected = ContextDenied;
            }
            SECTION("a cancelled replay never dispatches the provider") {
                cancellation.request_stop();
                expected = Cancelled;
            }
            SECTION("a provider failure leaves the Scene draft empty") {
                model.unavailable = true;
                expected = ProviderFailed;
            }
            model.intent = {"replay-rename", tools.front(), arguments.dump()};
            const auto review = stagedRequest->Plan(model, 1, {}, {}, cancellation.get_token());
            REQUIRE(review.Status() == expected);
            CHECK(staged == 0);
            if (expected != Completed) {
                CHECK_FALSE(review.Read(context));
                CHECK(model.calls == (context.IsCurrent() && !cancellation.stop_requested() ? 1 : 0));
                return;
            }
            std::size_t inspections{};
            const auto inspect = [&](const Agent::AgentPlanObjectScope &scope) {
                ++inspections;
                return scope.opening == identity.documentOpening && scope.revision == identity.documentRevision &&
                       scope.objects == std::vector{object};
            };
            REQUIRE(review.Read(context, inspect));
            CHECK(inspections == 1);
            REQUIRE(registry->Publish({}).HasValue());
            CHECK_FALSE(review.Read(context, inspect));
            CHECK(inspections == 1);
            CHECK(staged == 0);
        }

        TEST_CASE("Immersive provider deadline requests stop while a provider call is blocked", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto context = fixture.Context();
            auto &provider = fixture.provider;
            auto prepared = ImmersiveSpeechTranscription::Prepare(fixture.owner, context, fixture.source, "tr-TR", 0.5F,
                                                                  fixture.stop.get_token(), std::chrono::milliseconds(150));
            REQUIRE(prepared.stream);
            auto &stream = *prepared.stream;
            auto expected = Status::ProviderTimedOut;

            SECTION("Open") {
                provider.waitDuring = SpeechOperation::Open;
                CHECK(stream.Start(provider) == expected);
            }
            SECTION("Append") {
                REQUIRE(stream.Start(provider) == Status::Accepted);
                provider.waitDuring = SpeechOperation::Append;
                CHECK(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == expected);
            }
            SECTION("Finish input") {
                REQUIRE(stream.Start(provider) == Status::Accepted);
                REQUIRE(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Accepted);
                provider.waitDuring = SpeechOperation::FinishInput;
                CHECK(stream.FinishInput() == expected);
            }
            SECTION("Poll discards a late final transcript") {
                REQUIRE(stream.Start(provider) == Status::Accepted);
                REQUIRE(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Accepted);
                REQUIRE(stream.FinishInput() == Status::Accepted);
                provider.waitDuring = SpeechOperation::Poll;
                provider.next = Transcript(Kind::Final);
                SECTION("Deadline") {}
                SECTION("Host cancellation") {
                    provider.beforeWait = [&] {
                        fixture.stop.request_stop();
                    };
                    expected = Status::Cancelled;
                }
                const auto update = stream.Poll();
                CHECK(update.status == expected);
                CHECK_FALSE(update.evidence);
            }
            SECTION("Deadline withdraws retained draft evidence before a blocked poll returns") {
                REQUIRE(stream.Start(provider) == Status::Accepted);
                REQUIRE(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Accepted);
                provider.next = Transcript(Kind::Partial);
                const auto draft = stream.Poll();
                REQUIRE(draft.evidence);
                REQUIRE(draft.evidence->IsCurrent());
                const auto retained = *draft.evidence;
                std::promise<bool> withdrawn;
                const auto check = std::stop_callback{provider.admittedStop, [&] {
                    withdrawn.set_value(!retained.IsCurrent() && retained.PreviewText(Kind::Partial).empty() &&
                                        !retained.AdmittedAudioDuration());
                }};
                provider.waitDuring = SpeechOperation::Poll;
                CHECK(stream.Poll().status == Status::ProviderTimedOut);
                CHECK(withdrawn.get_future().get());
                CHECK_FALSE(fixture.stop.stop_requested());
            }
            CHECK(provider.observedStop);
            CHECK(fixture.stop.stop_requested() == (expected == Status::Cancelled));
            CHECK(provider.cancelled == 1);
            const auto operationCounts = std::array{provider.opens, provider.blocks, provider.finished, provider.polls};
            CHECK(stream.Start(provider) == expected);
            CHECK(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == expected);
            CHECK(stream.FinishInput() == expected);
            const auto expired = stream.Poll();
            CHECK(expired.status == expected);
            CHECK_FALSE(expired.evidence);
            CHECK((std::array{provider.opens, provider.blocks, provider.finished, provider.polls}) == operationCounts);
            CHECK(provider.cancelled == 1);
        }

        TEST_CASE("Immersive speech stops a quiet recognizer when its authoring context is retired", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            CancellationSource document;
            auto prepared = ImmersiveSpeechTranscription::Prepare(fixture.owner, fixture.Context(document.Token()), fixture.source, "tr-TR",
                                                                  0.5F, fixture.stop.get_token(), std::chrono::seconds(5));
            REQUIRE(prepared.stream);
            auto &stream = *prepared.stream;
            auto &provider = fixture.provider;
            REQUIRE(stream.Start(provider) == Status::Accepted);
            REQUIRE(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Accepted);
            REQUIRE(stream.FinishInput() == Status::Accepted);
            provider.waitDuring = SpeechOperation::Poll;
            provider.next = Transcript(Kind::Final);
            SECTION("document lifetime is withdrawn") {
                provider.beforeWait = [&] {
                    document.RequestCancellation();
                };
            }
            SECTION("editor context owner retires its generation") {
                provider.beforeWait = [&] {
                    fixture.owner.Revoke();
                };
            }
            const auto update = stream.Poll();
            CHECK(update.status == Status::StaleContext);
            CHECK_FALSE(update.evidence);
            CHECK(provider.observedStop);
            CHECK_FALSE(fixture.stop.stop_requested());
            CHECK(provider.cancelled == 1);
        }

        TEST_CASE("Capture cancellation signals the speech provider off the control lane", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            const auto controlThread = std::this_thread::get_id();
            std::promise<std::thread::id> callbackThread;
            auto observedThread = callbackThread.get_future();
            std::stop_callback callback{fixture.provider.admittedStop, [&] {
                callbackThread.set_value(std::this_thread::get_id());
            }};

            fixture.stop.request_stop();

            REQUIRE(observedThread.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
            CHECK(observedThread.get() != controlThread);
            const auto update = fixture.stream->Poll();
            CHECK(update.status == Status::Cancelled);
            CHECK_FALSE(update.evidence);
        }

        TEST_CASE("Cancelling during speech provider open retires the late stream before Start returns", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.Prepare();
            auto &stream = *fixture.stream;
            auto &provider = fixture.provider;
            SpeechTranscriptionUpdate nested{};
            provider.waitDuring = SpeechOperation::Open;
            provider.beforeWait = [&] {
                if (!stream.IsActive())
                    nested = stream.Poll();
                stream.Cancel();
            };
            CHECK(stream.Start(provider) == Status::Cancelled);
            CHECK(nested.status == Status::Closed);
            CHECK_FALSE(nested.evidence);
            CHECK(provider.observedStop);
            CHECK(provider.stopRequestedAtCancel);
            CHECK(provider.cancelled == 1);
            CHECK(stream.Start(provider) == Status::Cancelled);
            CHECK(stream.Poll().status == Status::Cancelled);
            stream.Cancel();
            CHECK(provider.opens == 1);
            CHECK(provider.polls == 0);
            CHECK(provider.cancelled == 1);
        }

        TEST_CASE("Speech cancellation retains the provider until its active call returns", "[agent][immersive][speech]") {
            bool closed{};
            bool retiredDuringCall{};
            SpeechTranscriptionUpdate nested{};
            SpeechFixture fixture;
            fixture.Prepare();
            auto &stream = *fixture.stream;
            auto &provider = fixture.provider;
            REQUIRE(stream.Start(provider) == Status::Accepted);
            provider.onClose = [&](std::stop_token) {
                closed = true;
            };
            provider.beforeWait = [&] {
                if (!stream.IsActive())
                    nested = stream.Poll();
                stream.Cancel();
                retiredDuringCall = closed || provider.cancelled != 0;
            };

            SECTION("append") {
                provider.waitDuring = SpeechOperation::Append;
                CHECK(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Cancelled);
            }
            SECTION("finish") {
                REQUIRE(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Accepted);
                provider.waitDuring = SpeechOperation::FinishInput;
                CHECK(stream.FinishInput() == Status::Cancelled);
            }
            SECTION("poll cannot publish a final transcript after cancellation") {
                REQUIRE(stream.Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Accepted);
                REQUIRE(stream.FinishInput() == Status::Accepted);
                provider.waitDuring = SpeechOperation::Poll;
                provider.next = Transcript(Kind::Final);
                const auto update = stream.Poll();
                CHECK(update.status == Status::Cancelled);
                CHECK_FALSE(update.evidence);
            }
            CHECK(nested.status == Status::Closed);
            CHECK_FALSE(nested.evidence);
            CHECK_FALSE(retiredDuringCall);
            CHECK(provider.observedStop);
            CHECK(provider.stopRequestedAtCancel);
            CHECK(closed);
            CHECK(stream.Poll().status == Status::Cancelled);
            CHECK(provider.cancelled == 1);
        }

        TEST_CASE("Final recognition closes polling before worker and provider callbacks", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
            fixture.provider.next = Transcript(Kind::Final);
            bool activeDuringNotification{};
            SpeechTranscriptionUpdate nested{};
            SpeechTranscriptionStatus atClose{};
            auto expected = Status::Finished;
            SECTION("the first final remains the only issued evidence") {}
            SECTION("the worker cancels during recognition") {
                expected = Status::Cancelled;
            }
            fixture.provider.onClose = [&](std::stop_token) {
                if (!fixture.stream->IsActive())
                    atClose = fixture.stream->Poll().status;
            };
            const auto update = fixture.stream->Poll([&]() noexcept {
                activeDuringNotification = fixture.stream->IsActive();
                nested = fixture.stream->Poll();
                if (expected == Status::Cancelled)
                    fixture.stream->Cancel();
            });
            CHECK_FALSE(activeDuringNotification);
            CHECK(nested.status == Status::Closed);
            CHECK_FALSE(nested.evidence);
            CHECK(atClose == (expected == Status::Cancelled ? Status::Cancelled : Status::Closed));
            CHECK(fixture.provider.polls == 1);
            CHECK(fixture.provider.cancelled == 1);
            CHECK(update.status == expected);
            REQUIRE(update.evidence.has_value() == (expected == Status::Finished));
            if (update.evidence)
                CHECK(update.evidence->IsCurrent());
        }

        TEST_CASE("Provider teardown cannot publish a final transcript after revocation", "[agent][immersive][speech]") {
            auto expected = Status::Cancelled;
            bool relayedDuringClose{};
            SpeechFixture fixture;
            fixture.StartWithAudio();
            REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
            fixture.provider.next = Transcript(Kind::Final);

            SECTION("capture permission is withdrawn during teardown") {
                fixture.provider.onClose = [&](std::stop_token providerStop) {
                    fixture.stop.request_stop();
                    std::mutex mutex;
                    std::condition_variable_any wake;
                    std::unique_lock lock{mutex};
                    wake.wait_for(lock, providerStop, std::chrono::seconds(2), [] {
                        return false;
                    });
                    relayedDuringClose = providerStop.stop_requested();
                };
            }
            SECTION("the authoring context is retired during teardown") {
                fixture.provider.onClose = [&](std::stop_token) {
                    fixture.owner.Revoke();
                };
                expected = Status::StaleContext;
            }

            const auto final = fixture.stream->Poll();
            CHECK(relayedDuringClose == (expected == Status::Cancelled));
            CHECK(final.status == expected);
            CHECK_FALSE(final.evidence);
            const auto retired = fixture.stream->Poll();
            CHECK(retired.status == expected);
            CHECK_FALSE(retired.evidence);
        }

        TEST_CASE("Immersive speech signals provider stop before abandoning its stream", "[agent][immersive][speech]") {
            bool stoppedAtClose{};
            SpeechFixture fixture;
            fixture.StartWithAudio();
            fixture.provider.onClose = [&](std::stop_token stop) {
                stoppedAtClose = stop.stop_requested();
            };

            SECTION("explicit cancellation") {
                fixture.stream->Cancel();
            }
            SECTION("interrupted capture") {
                CHECK(fixture.stream->Append(fixture.source, fixture.FirstBlock(), SpeechFixture::Samples) == Status::CaptureInterrupted);
            }

            CHECK_FALSE(fixture.stop.stop_requested());
            CHECK(fixture.provider.cancelled == 1);
            CHECK(fixture.provider.stopRequestedAtCancel);
            CHECK(stoppedAtClose);
        }

        TEST_CASE("A final transcript retires the provider without revoking the transcript", "[agent][immersive][speech]") {
            bool stoppedAtClose{};
            SpeechFixture fixture;
            fixture.StartWithAudio();
            fixture.provider.onClose = [&](std::stop_token stop) {
                stoppedAtClose = stop.stop_requested();
            };
            REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
            fixture.provider.next = Transcript(Kind::Final);

            const auto final = fixture.stream->Poll();
            REQUIRE(final.status == Status::Finished);
            REQUIRE(final.evidence);
            CHECK(fixture.provider.cancelled == 1);
            CHECK(fixture.provider.stopRequestedAtCancel);
            CHECK(stoppedAtClose);
            CHECK_FALSE(fixture.stop.stop_requested());
            CHECK(final.evidence->IsCurrent());
            fixture.stream.reset();
            CHECK(final.evidence->IsCurrent());
            fixture.stop.request_stop();
            CHECK_FALSE(final.evidence->IsCurrent());
        }

        TEST_CASE("Speech usage counts admitted PCM frames and revokes with the transcript", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto transcript = FinalEvidence(fixture);
            CHECK(transcript.AdmittedAudioDuration() == std::chrono::nanoseconds{41'666});
            fixture.stop.request_stop();
            CHECK_FALSE(transcript.AdmittedAudioDuration());
        }

        TEST_CASE("Immersive evidence clears the transcript bytes it owns on release", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto final = FinalEvidence(fixture);
            alignas(ImmersiveSpeechEvidence) std::array<std::byte, sizeof(ImmersiveSpeechEvidence)> memory{};
            auto *const copy = std::construct_at(reinterpret_cast<ImmersiveSpeechEvidence *>(memory.data()), final);
            const auto text = copy->PreviewText(Kind::Final);
            const auto offset = reinterpret_cast<std::uintptr_t>(text.data()) - reinterpret_cast<std::uintptr_t>(memory.data());
            const auto length = text.size();
            const bool exactCopy = text == final.PreviewText(Kind::Final);
            std::destroy_at(copy);
            REQUIRE(length > 0);
            REQUIRE(exactCopy);
            REQUIRE(offset <= memory.size() - length);
            CHECK(std::ranges::all_of(std::span{memory}.subspan(offset, length), [](const std::byte value) {
                return value == std::byte{};
            }));
            CHECK(final.PreviewText(Kind::Final) == Transcript().text);
        }

        TEST_CASE("Immersive speech can produce a local Play diagnostics preview without model authority", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto edit = fixture.Context();
            auto identity = edit.Identity();
            identity.mode = ImmersiveAuthoringMode::Play;
            identity.worldGeneration = 1;
            identity.user = 0;
            identity.conversation = 0;
            identity.toolContext = 0;
            identity.planningAllowed = false;
            identity.localSpeechOnly = true;
            const auto context = fixture.owner.Publish(identity, {});
            REQUIRE(context);
            auto capture =
                ImmersiveSpeechTranscription::Prepare(fixture.owner, *context, fixture.source, "tr-TR", 0.5F, fixture.stop.get_token());
            REQUIRE(capture.status == Status::Accepted);
            REQUIRE(capture.stream->Start(fixture.provider) == Status::Accepted);
            REQUIRE(capture.stream->Append(fixture.source, fixture.FirstBlock(), fixture.Samples) == Status::Accepted);
            REQUIRE(capture.stream->FinishInput() == Status::Accepted);
            fixture.provider.next = Transcript(Kind::Final);
            const auto update = capture.stream->Poll();
            REQUIRE(update.status == Status::Finished);
            REQUIRE(update.evidence);
            const auto assembled = ImmersiveCommandEnvelope::Assemble(*context, *update.evidence);
            CHECK(assembled.status == ImmersiveCommandStatus::SpeechOnly);
            REQUIRE(assembled.envelope);
            CHECK(assembled.envelope->Speech().Hypothesis().text == "Seçili nesne");
        }

        TEST_CASE("Immersive commands retain only spatial evidence aligned with final speech", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            std::array samples{SpatialObservation(context, 1, 970'000, 990'000), SpatialObservation(context, 2, 1'005'000, 1'010'000),
                               SpatialObservation(context, 3, 1'020'000, 1'030'000), SpatialObservation(context, 4, 1'050'000, 1'060'000)};
            const auto cutoff = samples.back().cutoff;
            const auto assembled =
                ImmersiveCommandEnvelope::Assemble(context, speech, ImmersiveSpatialHistoryView{context, cutoff, samples});
            REQUIRE(assembled.status == Aligned);
            REQUIRE(assembled.envelope);
            samples[1].earliest.nanoseconds = 0;
            REQUIRE(assembled.envelope->Spatial().size() == 2);
            CHECK(assembled.envelope->Spatial().front().earliest.nanoseconds == 1'005'000);
            CHECK(assembled.envelope->Spatial().back().cutoff.tracking.Value() == 3);
            CHECK(assembled.envelope->Speech().Hypothesis().text == "Seçili nesne");
            CHECK(assembled.envelope->IsCurrent(cutoff));
            CHECK_FALSE(assembled.envelope->IsCurrent(samples[2].cutoff));
            auto inconsistentCutoff = cutoff;
            inconsistentCutoff.sampledAt = samples[2].cutoff.sampledAt;
            CHECK_FALSE(assembled.envelope->IsCurrent(inconsistentCutoff));
            auto rebound = cutoff;
            ++rebound.bindingRevision;
            CHECK_FALSE(assembled.envelope->IsCurrent(rebound));
            const auto speechOnly = ImmersiveCommandEnvelope::Assemble(context, speech);
            REQUIRE(speechOnly.status == SpeechOnly);
            REQUIRE(speechOnly.envelope);
            CHECK(speechOnly.envelope->Spatial().empty());
            CHECK(speechOnly.envelope->IsCurrent());
            CHECK(speechOnly.envelope->IsCurrent(cutoff));
            auto foreign = cutoff;
            ++foreign.session.slot.generation;
            CHECK_FALSE(speechOnly.envelope->IsCurrent(foreign));
            auto missingOrigin = cutoff;
            missingOrigin.origin = {};
            auto missingTracking = cutoff;
            missingTracking.tracking = {};
            auto missingTimestamp = cutoff;
            missingTimestamp.sampledAt = {};
            ImmersiveSpatialCapture emptyCapture;
            emptyCapture.Begin(context);
            emptyCapture.Seal();
            CHECK(emptyCapture.Assemble(speech, cutoff).status == SpeechOnly);
            CHECK(emptyCapture.Assemble(speech, {}).status == SpeechOnly);
            CHECK_FALSE(emptyCapture.AssemblePreview(speech, {}).envelope);
            for (const auto invalid : {foreign, missingOrigin, missingTracking, missingTimestamp}) {
                CHECK_FALSE(speechOnly.envelope->IsCurrent(invalid));
                const auto rejected = emptyCapture.Assemble(speech, invalid);
                CHECK(rejected.status == StaleEvidence);
                CHECK_FALSE(rejected.envelope);
                CHECK_FALSE(emptyCapture.AssemblePreview(speech, invalid).envelope);
                CHECK_FALSE(
                    ImmersiveCommandEnvelope::Assemble(context, speech, ImmersiveSpatialHistoryView{context, invalid, {}}).envelope);
            }
            fixture.stop.request_stop();
            CHECK_FALSE(assembled.envelope->IsCurrent(cutoff));
            CHECK(assembled.envelope->Spatial().empty());
            CHECK_FALSE(speechOnly.envelope->IsCurrent());
        }

        TEST_CASE("Pointing press edges preserve unresolved routing without admitting geometry", "[agent][immersive][speech]") {
            using enum ImmersivePointingPressEdge::Outcome;
            ImmersivePointingPressEdge edge;
            using Route = ImmersivePointingPressEdge::Route;
            constexpr auto scene = Route::Scene;
            CHECK(edge.Observe(8, false, scene) == Ignored);
            SECTION("World UI reserves the press") {
                CHECK(edge.Observe(8, true, Route::WorldUi) == Ignored);
            }
            SECTION("World UI is waiting for presentation") {
                CHECK(edge.Observe(8, true, Route::Unresolved) == Unresolved);
                CHECK(edge.Observe(8, true, Route::Unresolved) == Ignored);
            }
            CHECK(edge.Observe(8, true, scene) == Ignored);
            CHECK(edge.Observe(8, false, scene) == Ignored);
            CHECK(edge.Observe(8, true, scene) == Scene);
            CHECK(edge.Observe(8, true, scene) == Ignored);
            edge.Reset();
            CHECK(edge.Observe(8, true, scene) == Ignored);
            CHECK(edge.Observe(9, true, scene) == Ignored);
            CHECK(edge.Observe(9, false, scene) == Ignored);
            CHECK(edge.Observe(9, true, scene) == Scene);
        }

        TEST_CASE("Pointing review preserves distinct locations on the same object", "[agent][immersive][speech]") {
            constexpr std::uint64_t World = 9;
            ImmersiveSpatialObservation first{.controllerPress = ImmersiveControllerPress{},
                                              .pointing =
                                                  ImmersivePointingHits{.worldGeneration = World, .structuralRevision = 1, .count = 1}};
            first.candidate.shape = Math::Ray{{1, 2, 1}, {0, 0, 1}, 0, 5};
            first.pointing->hits[0] = {{17}, 2, {1, 2, 3}};
            auto second = first;
            second.pointing->hits[0].worldPosition = {1, 2, 4};
            second.pointing->hits[0].distanceMeters = 3;
            std::array observations{first, second, first};

            using enum ImmersivePointingReviewKind;
            const auto objects = CollectImmersivePointingHits(observations, World, Objects);
            REQUIRE(objects);
            CHECK(objects->count == 1);
            const auto locations = CollectImmersivePointingHits(observations, World, Locations);
            REQUIRE(locations);
            REQUIRE(locations->count == 2);
            CHECK(locations->hits[0].worldPosition == first.pointing->hits[0].worldPosition);
            CHECK(locations->hits[1].worldPosition == second.pointing->hits[0].worldPosition);
            ++observations[1].pointing->worldGeneration;
            CHECK_FALSE(CollectImmersivePointingHits(observations, World, Locations));
            observations[1].pointing->worldGeneration = World;
            observations[1].pointing->structuralRevision = 2;
            CHECK_FALSE(CollectImmersivePointingHits(observations, World, Locations));
            for (auto &observation : observations)
                observation.pointing->structuralRevision = 2;
            observations[1].pointing->mounted = true;
            CHECK_FALSE(CollectImmersivePointingHits(observations, World, Locations));
            for (auto &observation : observations)
                observation.pointing->mounted = true;
            const auto mounted = CollectImmersivePointingHits(observations, World, Locations);
            REQUIRE(mounted);
            CHECK(mounted->structuralRevision == 2);
            CHECK(mounted->mounted);
        }

        TEST_CASE("Pointing review keeps verified misses alongside object and location candidates", "[agent][immersive][speech]") {
            constexpr std::uint64_t World = 9;
            using Hit = ImmersivePointingHits::Hit;
            ImmersiveSpatialObservation press{.controllerPress = ImmersiveControllerPress{},
                                              .pointing = ImmersivePointingHits{.worldGeneration = World,
                                                                                .structuralRevision = 1,
                                                                                .hits = {Hit{{17}, 2, {1, 2, 3}}},
                                                                                .count = 1}};
            press.candidate.shape = Math::Ray{{1, 2, 1}, {0, 0, 1}, 0, 5};
            auto miss = press;
            miss.pointing->count = 0;
            ImmersiveSpatialObservation poseOnly;
            poseOnly.candidate.shape = Math::Ray{};
            const std::array mixed{miss, poseOnly, press, press};
            using enum ImmersivePointingReviewKind;
            for (const auto kind : {Objects, Locations}) {
                const auto hits = CollectImmersivePointingHits(mixed, World, kind);
                REQUIRE(hits);
                REQUIRE(hits->count == 1);
                CHECK(hits->hasMissedPress);
                CHECK(hits->hits[0].object.value == 17);

                const auto empty = CollectImmersivePointingHits(std::span{&miss, 1}, World, kind);
                REQUIRE(empty);
                CHECK(empty->count == 0);
                CHECK(empty->hasMissedPress);

                auto unverified = press;
                unverified.controllerPress.reset();
                CHECK_FALSE(CollectImmersivePointingHits(std::array{press, unverified}, World, kind));
                auto incomplete = press;
                incomplete.pointing.reset();
                CHECK_FALSE(CollectImmersivePointingHits(std::array{press, incomplete}, World, kind));
                auto combined = press;
                combined.pointing->hasMissedPress = true;
                CHECK_FALSE(CollectImmersivePointingHits(std::array{press, combined}, World, kind));
            }
        }

        TEST_CASE("Pointing review rejects malformed evidence even from a repeated object", "[agent][immersive][speech]") {
            constexpr std::uint64_t World = 9;
            constexpr float Invalid = std::numeric_limits<float>::quiet_NaN();
            using Hit = ImmersivePointingHits::Hit;
            ImmersiveSpatialObservation valid{.controllerPress = ImmersiveControllerPress{},
                                              .pointing = ImmersivePointingHits{.worldGeneration = World,
                                                                                .structuralRevision = 1,
                                                                                .hits = {Hit{{17}, 2, {1, 2, 3}}},
                                                                                .count = 1}};
            valid.candidate.shape = Math::Ray{{1, 2, 1}, {0, 0, 1}, 0, 5};
            auto observations = std::array{valid, valid};
            const auto review = [&] {
                return CollectImmersivePointingHits(observations, World, ImmersivePointingReviewKind::Objects);
            };
            REQUIRE(review());
            for (const auto &hit :
                 {Hit{{}, 2, {1, 2, 3}}, Hit{{17}, -1, {1, 2, 3}}, Hit{{17}, Invalid, {1, 2, 3}}, Hit{{17}, 2, {1, Invalid, 3}},
                  Hit{{17}, 2, {2, 2, 3}}, Hit{{17}, 2, {1, 2, 4}}, Hit{{17}, 6, {1, 2, 7}}}) {
                observations[1].pointing->hits[0] = hit;
                CHECK_FALSE(review());
            }
            observations[1] = valid;
            observations[1].pointing->count = 0;
            std::get<Math::Ray>(observations[1].candidate.shape).maximumDistance = 0;
            CHECK_FALSE(review());
        }

        TEST_CASE("Physical surface review requires its original grant and current geometric support", "[agent][immersive][speech]") {
            constexpr std::uint64_t World = 7;
            SpeechFixture fixture;
            const auto context = fixture.Context();
            const auto &identity = context.Identity();
            const XR::XRPlaneScope scope{identity.xrSession,
                                         {identity.referenceSpace, XR::XRSpaceKind::World, XR::XRWorldOriginRevision::Create(1).Value()},
                                         XR::XRPlaneGrant::Create(1).Value()};
            XR::XRPlanePublication publication;
            const XR::XRPlaneLimits limits{2, Duration::FromNanoseconds(1), Duration::FromNanoseconds(100)};
            REQUIRE(publication.Activate(scope, limits).HasValue());
            const auto now = XR::XRRuntimeTime::Create(100).Value();
            const XR::XRPlaneObservation wall{.id = {scope.session, {1, 1}},
                                              .extentMeters = {2, 3},
                                              .classification = XR::XRPlaneClassification::Wall,
                                              .confidence = XR::XRTrackingConfidence::High};
            REQUIRE(publication.Publish(scope, now, std::span{&wall, 1}).HasValue());
            const auto live = publication.Read(scope, now);
            REQUIRE(live.HasValue());
            ImmersiveSpatialObservation press{.controllerPress = ImmersiveControllerPress{},
                                              .surfaces = ImmersiveSurfaceHits{.scope = scope,
                                                                               .sampledAt = now,
                                                                               .worldGeneration = World,
                                                                               .count = 1}};
            press.cutoff.session = scope.session;
            press.cutoff.sampledAt = now;
            press.candidate.shape = Math::Ray{{1, 2, 1}, {0, -1, 0}, 0, 3};
            press.candidate.space = scope.space;
            press.surfaces->hits[0] = {wall.id, wall.classification, 2, {1, 0, 1}};
            ImmersiveSpatialObservation poseOnly;
            poseOnly.candidate = press.candidate;
            const std::array repeated{press, poseOnly, press};
            const auto candidates = CollectImmersiveSurfaceHits(repeated, World, live.Value());
            REQUIRE(candidates);
            REQUIRE(candidates->count == 1);
            CHECK_FALSE(candidates->hasMissedPress);
            CHECK(candidates->hits[0].classification == wall.classification);
            auto unverified = press;
            unverified.controllerPress.reset();
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::array{press, unverified}, World, live.Value()));
            auto incomplete = press;
            incomplete.surfaces.reset();
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::array{press, incomplete}, World, live.Value()));
            auto miss = press;
            miss.surfaces->count = 0;
            std::get<Math::Ray>(miss.candidate.shape).origin.x = 4.0F;
            const std::array mixedWithMiss{press, miss};
            const auto mixedCandidates = CollectImmersiveSurfaceHits(mixedWithMiss, World, live.Value());
            REQUIRE(mixedCandidates);
            REQUIRE(mixedCandidates->count == 1);
            CHECK(mixedCandidates->hasMissedPress);
            const auto empty = CollectImmersiveSurfaceHits(std::span{&miss, 1}, World, live.Value());
            REQUIRE(empty);
            CHECK(empty->count == 0);
            CHECK(empty->hasMissedPress);
            CHECK_FALSE(CollectImmersiveSurfaceHits(repeated, World + 1, live.Value()));
            auto foreignRay = press;
            ++foreignRay.candidate.space.id.slot.index;
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&foreignRay, 1}, World, live.Value()));
            const std::array mixed{press, foreignRay};
            CHECK_FALSE(CollectImmersiveSurfaceHits(mixed, World, live.Value()));

            auto offRay = press;
            offRay.surfaces->hits[0].worldPosition.x = 0;
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::array{press, offRay}, World, live.Value()));

            std::array malformed{press, press};
            auto &hit = malformed[1].surfaces->hits[0];
            hit.worldPosition.x = std::numeric_limits<float>::infinity();
            CHECK_FALSE(CollectImmersiveSurfaceHits(malformed, World, live.Value()));
            hit = press.surfaces->hits[0];
            hit.classification = XR::XRPlaneClassification::Count;
            CHECK_FALSE(CollectImmersiveSurfaceHits(malformed, World, live.Value()));

            auto moved = wall;
            moved.centerMeters.x = 0.5F;
            const auto movedAt = XR::XRRuntimeTime::Create(101).Value();
            REQUIRE(publication.Publish(scope, movedAt, std::span{&moved, 1}).HasValue());
            const auto compatible = publication.Read(scope, movedAt);
            REQUIRE(compatible.HasValue());
            const auto unchanged = CollectImmersiveSurfaceHits(repeated, World, compatible.Value());
            REQUIRE(unchanged);
            CHECK(unchanged->hits[0].worldPosition == press.surfaces->hits[0].worldPosition);
            const auto stillMissed = CollectImmersiveSurfaceHits(mixedWithMiss, World, compatible.Value());
            REQUIRE(stillMissed);
            CHECK(stillMissed->hasMissedPress);
            enum class SurfaceChange {
                NewHit,
                AmbiguousHit,
                WithdrawAll,
                WithdrawReferenced
            };
            const auto change =
                GENERATE(SurfaceChange::NewHit, SurfaceChange::AmbiguousHit, SurfaceChange::WithdrawAll, SurfaceChange::WithdrawReferenced);
            CAPTURE(change);
            if (change == SurfaceChange::NewHit) {
                auto incoming = wall;
                ++incoming.id.slot.index;
                incoming.centerMeters.x = 4.0F;
                const auto expandedAt = XR::XRRuntimeTime::Create(102).Value();
                REQUIRE(publication.Publish(scope, expandedAt, std::array{moved, incoming}).HasValue());
                const auto expanded = publication.Read(scope, expandedAt);
                REQUIRE(expanded.HasValue());
                CHECK(live.Value().IsRetained());
                CHECK(CollectImmersiveSurfaceHits(repeated, World, expanded.Value()));
                CHECK_FALSE(CollectImmersiveSurfaceHits(mixedWithMiss, World, expanded.Value()));
                CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&miss, 1}, World, expanded.Value()));
                return;
            }
            if (change == SurfaceChange::AmbiguousHit) {
                auto nearer = moved;
                ++nearer.id.slot.index;
                nearer.centerMeters.y = 1.0F;
                const auto expandedAt = XR::XRRuntimeTime::Create(102).Value();
                REQUIRE(publication.Publish(scope, expandedAt, std::array{moved, nearer}).HasValue());
                const auto expanded = publication.Read(scope, expandedAt);
                REQUIRE(expanded.HasValue());
                CHECK(live.Value().IsRetained());
                CHECK_FALSE(CollectImmersiveSurfaceHits(repeated, World, expanded.Value()));

                auto renewed = press;
                renewed.cutoff.sampledAt = expandedAt;
                renewed.surfaces->sampledAt = expandedAt;
                // The original point is still on the wall, but a fresh timestamp cannot make its hit list complete.
                CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&renewed, 1}, World, expanded.Value()));
                renewed.surfaces->count = 0;
                CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&renewed, 1}, World, expanded.Value()));
                renewed.surfaces->count = 2;
                renewed.surfaces->hits[1] = press.surfaces->hits[0];
                renewed.surfaces->hits[0] = {nearer.id, nearer.classification, 1, {1, 1, 1}};
                const auto review = CollectImmersiveSurfaceHits(std::span{&renewed, 1}, World, expanded.Value());
                REQUIRE(review);
                REQUIRE(review->count == 2);
                CHECK(review->hits[0].plane == nearer.id);
                CHECK(review->hits[1].plane == moved.id);
                return;
            }
            auto futureReceipt = press;
            futureReceipt.surfaces->sampledAt = movedAt;
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&futureReceipt, 1}, World, compatible.Value()));

            auto narrowed = moved;
            narrowed.extentMeters.x = 0.5F;
            auto shifted = moved;
            shifted.centerMeters.y = 0.1F;
            auto changedTime = 102;
            for (const auto &changed : {narrowed, shifted}) {
                const auto changedAt = XR::XRRuntimeTime::Create(changedTime++).Value();
                REQUIRE(publication.Publish(scope, changedAt, std::span{&changed, 1}).HasValue());
                const auto incompatible = publication.Read(scope, changedAt);
                REQUIRE(incompatible.HasValue());
                CHECK_FALSE(CollectImmersiveSurfaceHits(repeated, World, incompatible.Value()));
            }

            const auto correctedAt = XR::XRRuntimeTime::Create(changedTime++).Value();
            auto floor = wall;
            floor.classification = XR::XRPlaneClassification::Floor;
            REQUIRE(publication.Publish(scope, correctedAt, std::span{&floor, 1}).HasValue());
            const auto corrected = publication.Read(scope, correctedAt);
            REQUIRE(corrected.HasValue());
            CHECK_FALSE(CollectImmersiveSurfaceHits(repeated, World, corrected.Value()));
            auto fresh = press;
            fresh.cutoff.sampledAt = correctedAt;
            fresh.surfaces->sampledAt = correctedAt;
            fresh.surfaces->hits[0].classification = floor.classification;
            const auto freshReview = CollectImmersiveSurfaceHits(std::span{&fresh, 1}, World, corrected.Value());
            REQUIRE(freshReview);
            CHECK(freshReview->hits[0].classification == floor.classification);

            const auto later = XR::XRRuntimeTime::Create(changedTime).Value();
            if (change == SurfaceChange::WithdrawAll) {
                REQUIRE(publication.Publish(scope, later, {}).HasValue());
            } else {
                auto other = wall;
                ++other.id.slot.index;
                other.centerMeters.x = 10;
                REQUIRE(publication.Publish(scope, later, std::span{&other, 1}).HasValue());
            }
            const auto missing = publication.Read(scope, later);
            REQUIRE(missing.HasValue());
            CHECK_FALSE(CollectImmersiveSurfaceHits(repeated, World, missing.Value()));
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&miss, 1}, World, live.Value()));
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&miss, 1}, World, missing.Value()));
            auto emptyBatchMiss = miss;
            emptyBatchMiss.cutoff.sampledAt = later;
            emptyBatchMiss.surfaces->sampledAt = later;
            const auto verifiedMiss = CollectImmersiveSurfaceHits(std::span{&emptyBatchMiss, 1}, World, missing.Value());
            REQUIRE(verifiedMiss);
            CHECK(verifiedMiss->count == 0);
            CHECK(verifiedMiss->hasMissedPress);
            const auto returnedAt = XR::XRRuntimeTime::Create(changedTime + 1).Value();
            REQUIRE(publication.Publish(scope, returnedAt, std::span{&wall, 1}).HasValue());
            const auto returned = publication.Read(scope, returnedAt);
            REQUIRE(returned.HasValue());
            CHECK_FALSE(CollectImmersiveSurfaceHits(repeated, World, returned.Value()));
            auto newPress = press;
            newPress.cutoff.sampledAt = returnedAt;
            newPress.surfaces->sampledAt = returnedAt;
            CHECK(CollectImmersiveSurfaceHits(std::span{&newPress, 1}, World, returned.Value()));
            publication.Revoke();
            CHECK_FALSE(CollectImmersiveSurfaceHits(std::span{&miss, 1}, World, live.Value()));
            auto replacement = scope;
            replacement.grant = XR::XRPlaneGrant::Create(2).Value();
            REQUIRE(publication.Activate(replacement, limits).HasValue());
            REQUIRE(publication.Publish(replacement, later, std::span{&wall, 1}).HasValue());
            const auto regranted = publication.Read(replacement, later);
            REQUIRE(regranted.HasValue());
            CHECK_FALSE(CollectImmersiveSurfaceHits(repeated, World, regranted.Value()));
        }

        TEST_CASE("Immersive replay retains a measured oblique room hit far from the World origin", "[agent][immersive][replay]") {
            SpeechFixture fixture;
            fixture.mode = ImmersiveAuthoringMode::Simulate;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            const Math::Ray ray{{1000, 2, 1000}, {0.31F, -1.0F, 0.27F}, 0, 5};
            sample.candidate.shape = ray;
            sample.controllerPress = ImmersiveControllerPress{sample.earliest, sample.latest};

            const XR::XRPlaneScope scope{sample.cutoff.session, sample.candidate.space, XR::XRPlaneGrant::Create(1).Value()};
            const auto now = sample.cutoff.sampledAt;
            const XR::XRPlaneObservation floor{.id = {scope.session, {1, 1}},
                                               .centerMeters = {1000, 0, 1000},
                                               .extentMeters = {4, 4},
                                               .classification = XR::XRPlaneClassification::Floor,
                                               .confidence = XR::XRTrackingConfidence::High};
            constexpr auto age = Duration::FromNanoseconds(100);
            XR::XRPlanePublication publication;
            REQUIRE(publication.Activate(scope, {1, Duration::FromNanoseconds(1), age}).HasValue());
            REQUIRE(publication.Publish(scope, now, std::span{&floor, 1}).HasValue());
            const auto planes = publication.Read(scope, now);
            REQUIRE(planes.HasValue());
            const auto hits = XR::QueryXRPlaneHits(planes.Value(), {scope, ray, now, age, 1});
            REQUIRE(hits.HasValue());
            REQUIRE(hits.Value().Hits().size() == 1);
            const auto &hit = hits.Value().Hits().front();
            const auto world = context.Identity().worldGeneration;
            sample.surfaces = ImmersiveSurfaceHits{.scope = scope, .sampledAt = now, .worldGeneration = world, .count = 1};
            sample.surfaces->hits[0] = {hit.plane, hit.classification, hit.intersection.distance, hit.intersection.position};

            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            REQUIRE(capture.RecordPointing(sample) == ImmersiveSpatialCaptureStatus::Recorded);
            capture.Seal();
            const auto preview = capture.AssemblePreview(speech, sample.cutoff);
            REQUIRE(preview.envelope);
            CHECK(preview.status == ImmersiveCommandStatus::Aligned);
            const auto review = CollectImmersiveSurfaceHits(preview.envelope->Spatial(), world, planes.Value());
            REQUIRE(review);
            REQUIRE(review->count == 1);
            CHECK(review->hits.front().worldPosition == hit.intersection.position);
            CHECK(review->hits.front().distanceMeters == hit.intersection.distance);
        }

        TEST_CASE("Immersive commands reject uncertain timing and mismatched provenance", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            std::array samples{SpatialObservation(context, 1, 1'005'000, 1'015'000), SpatialObservation(context, 2, 1'020'000, 1'030'000)};
            auto history = ImmersiveSpatialHistoryView{context, samples.back().cutoff, samples};
            auto expected = AmbiguousTiming;
            SECTION("measurement crosses the phrase boundary") {
                samples[0].earliest.nanoseconds = 990'000;
            }
            SECTION("measurement may land exactly at the exclusive phrase end") {
                samples.back().latest.nanoseconds = Transcript().end.nanoseconds;
            }
            SECTION("two measurement intervals overlap") {
                samples[0].latest.nanoseconds = samples[1].earliest.nanoseconds;
            }
            SECTION("XR sequence disagrees with capture time") {
                std::swap(samples[0].cutoff, samples[1].cutoff);
            }
            SECTION("sample belongs to another clock domain") {
                ++samples[0].latest.clockDomain;
                expected = InvalidSpatialEvidence;
            }
            SECTION("XR origin changed") {
                history.cutoff.origin = XR::XRWorldOriginRevision::Create(2).Value();
                expected = StaleEvidence;
            }
            SECTION("XR session changed") {
                ++history.cutoff.session.slot.generation;
                expected = StaleEvidence;
            }
            const auto result = ImmersiveCommandEnvelope::Assemble(context, speech, history);
            CHECK(result.status == expected);
            CHECK_FALSE(result.envelope);
        }

        TEST_CASE("Immersive commands reject geometry outside the measured World space", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            SECTION("local reference space uses the same session and origin") {
                sample.candidate.space.kind = XR::XRSpaceKind::Local;
            }
            SECTION("nonfinite direct point") {
                sample.candidate.shape = Math::Vec3{std::numeric_limits<float>::infinity(), 0, 0};
            }
            SECTION("nonfinite proximity radius") {
                sample.candidate.shape = Math::BoundingSphere{{}, std::numeric_limits<float>::infinity()};
            }
            SECTION("degenerate ray direction") {
                sample.candidate.shape = Math::Ray{{}, {}, 0, 4};
            }
            SECTION("empty ray segment") {
                sample.candidate.shape = Math::Ray{{}, {0, 0, -1}, 0, 0};
            }
            const auto result =
                ImmersiveCommandEnvelope::Assemble(context, speech, ImmersiveSpatialHistoryView{context, sample.cutoff, {&sample, 1}});
            CHECK(result.status == ImmersiveCommandStatus::InvalidSpatialEvidence);
            CHECK_FALSE(result.envelope);
        }

        TEST_CASE("Immersive commands admit only lookup receipts owned by their measured press", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.mode = ImmersiveAuthoringMode::Simulate;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            const auto world = context.Identity().worldGeneration;
            auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            sample.candidate.shape = Math::Ray{{}, {0, 0, -1}, 0, 5};
            sample.controllerPress = ImmersiveControllerPress{sample.earliest, sample.latest};
            sample.pointing = ImmersivePointingHits{.worldGeneration = world, .structuralRevision = 1};
            sample.surfaces =
                ImmersiveSurfaceHits{.scope = {sample.cutoff.session, sample.candidate.space, XR::XRPlaneGrant::Create(1).Value()},
                                     .sampledAt = sample.cutoff.sampledAt,
                                     .worldGeneration = world};
            bool admitted = false;
            SECTION("a valid pressed ray can carry verified misses") {
                admitted = true;
            }
            SECTION("a valid Scene hit uses the measured segment and its reported distance") {
                sample.candidate.shape = Math::Ray{{1, 2, 3}, {0, 0, -1}, 1, 5};
                sample.pointing->hits[0] = {{42}, 2, {1, 2, 1}};
                sample.pointing->count = 1;
                admitted = true;
            }
            SECTION("a pose without a press carries Scene results") {
                sample.controllerPress.reset();
            }
            SECTION("a direct point carries ray lookup results") {
                sample.candidate.shape = Math::Vec3{};
            }
            SECTION("a hand pose carries a controller press") {
                sample.candidate.pose = XR::XRHandJoint::IndexTip;
            }
            SECTION("an invalid hand joint cannot be admitted as pose-only evidence") {
                sample.candidate.pose = XR::XRHandJoint::Count;
                sample.controllerPress.reset();
                sample.pointing.reset();
                sample.surfaces.reset();
            }
            SECTION("the Scene receipt belongs to another World") {
                ++sample.pointing->worldGeneration;
            }
            SECTION("the Scene receipt has no structural revision") {
                sample.pointing->structuralRevision = 0;
            }
            SECTION("the Scene receipt exceeds its capacity") {
                sample.pointing->count = sample.pointing->hits.size() + 1;
            }
            SECTION("an aggregated Scene result cannot serve as a single-press receipt") {
                sample.pointing->hasMissedPress = true;
            }
            SECTION("the Scene receipt cites a position off the measured ray") {
                sample.pointing->hits[0] = {{42}, 2, {1, 0, -2}};
                sample.pointing->count = 1;
            }
            SECTION("the Scene receipt cites a hit beyond the measured segment") {
                sample.pointing->hits[0] = {{42}, 6, {0, 0, -6}};
                sample.pointing->count = 1;
            }
            SECTION("the Scene receipt cites a distance for a different point on the ray") {
                sample.pointing->hits[0] = {{42}, 2, {0, 0, -3}};
                sample.pointing->count = 1;
            }
            SECTION("the room receipt belongs to another World") {
                ++sample.surfaces->worldGeneration;
            }
            SECTION("the room receipt has no plane grant") {
                sample.surfaces->scope.grant = {};
            }
            SECTION("the room receipt cites a different reference space") {
                ++sample.surfaces->scope.space.id.slot.generation;
            }
            SECTION("the room receipt exceeds its capacity") {
                sample.surfaces->count = sample.surfaces->hits.size() + 1;
            }
            SECTION("the room receipt has no plane sample time") {
                sample.surfaces->sampledAt = {};
            }
            SECTION("the room receipt uses a plane batch newer than the press") {
                sample.surfaces->sampledAt = XR::XRRuntimeTime::Create(sample.cutoff.sampledAt.Nanoseconds() + 1).Value();
            }
            SECTION("a valid room hit lies on the measured segment") {
                sample.surfaces->hits[0] = {{sample.cutoff.session, {1, 1}}, XR::XRPlaneClassification::Wall, 2, {0, 0, -2}};
                sample.surfaces->count = 1;
                admitted = true;
            }
            SECTION("the room hit cites an invalid plane") {
                sample.surfaces->hits[0] = {{}, XR::XRPlaneClassification::Wall, 2, {0, 0, -2}};
                sample.surfaces->count = 1;
            }
            SECTION("the room hit cites a plane from another session") {
                auto foreign = sample.cutoff.session;
                ++foreign.slot.generation;
                sample.surfaces->hits[0] = {{foreign, {1, 1}}, XR::XRPlaneClassification::Wall, 2, {0, 0, -2}};
                sample.surfaces->count = 1;
            }
            SECTION("the room hit cites an invalid classification value") {
                sample.surfaces->hits[0] = {{sample.cutoff.session, {1, 1}}, XR::XRPlaneClassification::Count, 2, {0, 0, -2}};
                sample.surfaces->count = 1;
            }
            SECTION("an aggregated room result cannot serve as a single-press receipt") {
                sample.surfaces->hasMissedPress = true;
            }
            SECTION("the room receipt cites a point off the measured ray") {
                sample.surfaces->hits[0] = {{sample.cutoff.session, {1, 1}}, XR::XRPlaneClassification::Wall, 2, {1, 0, -2}};
                sample.surfaces->count = 1;
            }
            SECTION("the room receipt cites a point beyond the measured segment") {
                sample.surfaces->hits[0] = {{sample.cutoff.session, {1, 1}}, XR::XRPlaneClassification::Wall, 6, {0, 0, -6}};
                sample.surfaces->count = 1;
            }
            SECTION("the room receipt reports a distance for a different point on the ray") {
                sample.surfaces->hits[0] = {{sample.cutoff.session, {1, 1}}, XR::XRPlaneClassification::Wall, 1, {0, 0, -2}};
                sample.surfaces->count = 1;
            }
            SECTION("the room receipt reports a nonfinite distance") {
                sample.surfaces->hits[0] = {{sample.cutoff.session, {1, 1}},
                                            XR::XRPlaneClassification::Wall,
                                            std::numeric_limits<float>::quiet_NaN(),
                                            {0, 0, -2}};
                sample.surfaces->count = 1;
            }

            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            REQUIRE(capture.Record(context, {&sample, 1}) == ImmersiveSpatialCaptureStatus::Recorded);
            capture.Seal();
            const auto assembled = capture.Assemble(speech, sample.cutoff);
            CHECK(assembled.status == (admitted ? ImmersiveCommandStatus::Aligned : ImmersiveCommandStatus::InvalidSpatialEvidence));
            CHECK(assembled.envelope.has_value() == admitted);
            const auto preview = capture.AssemblePreview(speech, sample.cutoff);
            REQUIRE(preview.envelope);
            CHECK(preview.status == (admitted ? ImmersiveCommandStatus::Aligned : ImmersiveCommandStatus::SpeechOnlySpatialRejected));
            CHECK(preview.envelope->Spatial().size() == (admitted ? 1U : 0U));
            CHECK_FALSE(preview.envelope->Speech().PreviewText(Kind::Final).empty());
        }

        TEST_CASE("Immersive commands order press intervals independently of pose publications", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            std::array samples{SpatialObservation(context, 1, 1'005'000, 1'010'000), SpatialObservation(context, 2, 1'012'000, 1'015'000),
                               SpatialObservation(context, 3, 1'025'000, 1'029'000)};
            samples[0].controllerPress = ImmersiveControllerPress{{5, 1'006'000}, {5, 1'018'000}};
            samples[2].controllerPress = ImmersiveControllerPress{{5, 1'020'000}, {5, 1'024'000}};
            for (auto &sample : samples)
                sample.candidate.shape = Math::Ray{{}, {0, 0, -1}, 0, 5};
            auto expected = Aligned;
            SECTION("a pose between two ordered presses does not erase the first press") {}
            SECTION("closed press intervals for one device cannot touch") {
                samples[2].controllerPress->earliest = samples[0].controllerPress->latest;
                expected = AmbiguousTiming;
            }
            SECTION("ordered poses cannot admit reversed press updates") {
                std::swap(samples[0].controllerPress, samples[2].controllerPress);
                expected = AmbiguousTiming;
            }
            SECTION("a press outside the phrase still constrains its device's next press") {
                samples[0].earliest.nanoseconds = 970'000;
                samples[0].latest.nanoseconds = 990'000;
                samples[2].controllerPress->earliest = samples[0].controllerPress->latest;
                expected = AmbiguousTiming;
            }
            SECTION("different devices can contribute independent overlapping presses") {
                samples[2].controllerPress = samples[0].controllerPress;
                ++samples[2].candidate.device.slot.index;
            }
            SECTION("one cutoff can associate the same press with multiple candidates from the device") {
                samples[1] = samples[0];
            }
            SECTION("one cutoff cannot associate conflicting press intervals with the same device") {
                samples[1] = samples[0];
                ++samples[1].controllerPress->latest.nanoseconds;
                expected = AmbiguousTiming;
            }
            const auto result =
                ImmersiveCommandEnvelope::Assemble(context, speech, ImmersiveSpatialHistoryView{context, samples.back().cutoff, samples});
            CHECK(result.status == expected);
            CHECK(result.envelope.has_value() == (expected == Aligned));
        }

        TEST_CASE("Immersive commands can retain multiple candidates from a single measured cutoff", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            const auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            const auto outside = SpatialObservation(context, 2, Transcript().end.nanoseconds, Transcript().end.nanoseconds);
            std::array samples{sample, sample, outside};
            ++samples[1].candidate.device.slot.index;
            using enum ImmersiveCommandStatus;
            auto expected = Aligned;
            SECTION("one World space can contain multiple devices") {}
            SECTION("a consistently different World space does not belong to this listening context") {
                for (auto &observation : samples)
                    ++observation.candidate.space.id.slot.index;
                expected = InvalidSpatialEvidence;
            }
            SECTION("a different World space in the same cutoff rejects the capture") {
                ++samples[1].candidate.space.id.slot.index;
                expected = InvalidSpatialEvidence;
            }
            SECTION("a different World space outside the phrase still rejects the capture") {
                ++samples[2].candidate.space.id.slot.index;
                expected = InvalidSpatialEvidence;
            }
            const auto result =
                ImmersiveCommandEnvelope::Assemble(context, speech, ImmersiveSpatialHistoryView{context, outside.cutoff, samples});
            REQUIRE(result.status == expected);
            if (expected != Aligned) {
                CHECK_FALSE(result.envelope);
                return;
            }
            REQUIRE(result.envelope);
            REQUIRE(result.envelope->Spatial().size() == 2);
            CHECK(result.envelope->Spatial()[1].candidate.device != result.envelope->Spatial()[0].candidate.device);
        }

        TEST_CASE("Immersive commands fence history ownership, partial speech and maximum observations", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            fixture.StartWithAudio();
            fixture.provider.next = Transcript();
            const auto partial = fixture.stream->Poll();
            REQUIRE(partial.evidence);
            const auto context = fixture.Context();
            CHECK(ImmersiveCommandEnvelope::Assemble(context, *partial.evidence).status == PartialSpeech);

            SpeechFixture finalFixture;
            const auto speech = FinalEvidence(finalFixture);
            const auto finalContext = finalFixture.Context();
            const auto sample = SpatialObservation(finalContext, 1, 1'005'000, 1'015'000);
            CHECK(
                ImmersiveCommandEnvelope::Assemble(finalContext, speech, ImmersiveSpatialHistoryView{context, sample.cutoff, {&sample, 1}})
                    .status == StaleEvidence);
            const std::array<ImmersiveSpatialObservation, ImmersiveCommandEnvelope::MaximumObservations + 1> oversized{};
            CHECK(ImmersiveCommandEnvelope::Assemble(finalContext, speech,
                                                     ImmersiveSpatialHistoryView{finalContext, sample.cutoff, oversized})
                      .status == CapacityExceeded);
        }

        TEST_CASE("Immersive commands distinguish a measured pose from the observed press range", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto sample = SpatialObservation(context, 1, 1'010'000, 1'015'000);
            sample.controllerPress = ImmersiveControllerPress{{5, 1'005'000}, {5, 1'025'000}};
            auto expected = Aligned;
            SECTION("both independently measured ranges stay inside the phrase") {}
            SECTION("the action transition can be separate from the pose measurement") {
                sample.controllerPress->earliest.nanoseconds = 1'016'000;
            }
            SECTION("the pose alone cannot align a press outside the phrase") {
                sample.controllerPress = ImmersiveControllerPress{Transcript().end, Transcript().end};
                expected = SpeechOnly;
            }
            SECTION("the press alone cannot align an earlier pose outside the phrase") {
                sample.earliest.nanoseconds = 990'000;
                sample.latest.nanoseconds = 995'000;
                expected = AmbiguousTiming;
            }
            SECTION("a pose inside the phrase cannot disambiguate the earlier press") {
                sample.controllerPress->earliest.nanoseconds = 995'000;
                expected = AmbiguousTiming;
            }
            SECTION("a pose inside the phrase cannot disambiguate the later press") {
                sample.controllerPress->latest.nanoseconds = Transcript().end.nanoseconds;
                expected = AmbiguousTiming;
            }
            SECTION("a press from a different clock cannot be combined") {
                ++sample.controllerPress->latest.clockDomain;
                expected = InvalidSpatialEvidence;
            }
            SECTION("an inverted press interval cannot be combined") {
                sample.controllerPress->earliest.nanoseconds = 1'026'000;
                expected = InvalidSpatialEvidence;
            }
            const auto assembled =
                ImmersiveCommandEnvelope::Assemble(context, speech, ImmersiveSpatialHistoryView{context, sample.cutoff, {&sample, 1}});
            CHECK(assembled.status == expected);
            REQUIRE(assembled.envelope.has_value() == (expected == Aligned || expected == SpeechOnly));
            if (!assembled.envelope)
                return;
            const auto spatial = assembled.envelope->Spatial();
            REQUIRE(spatial.size() == (expected == Aligned ? 1U : 0U));
            if (spatial.empty())
                return;
            REQUIRE(spatial.front().controllerPress);
            CHECK(spatial.front().controllerPress->earliest.nanoseconds == sample.controllerPress->earliest.nanoseconds);
            CHECK(spatial.front().controllerPress->latest.nanoseconds == sample.controllerPress->latest.nanoseconds);
        }

        TEST_CASE("Immersive commands require a binding for controller presses but can align pose-only evidence",
                  "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            sample.cutoff.bindingRevision = 0;
            const ImmersiveSpatialHistoryView history{context, sample.cutoff, {&sample, 1}};
            const auto pose = ImmersiveCommandEnvelope::Assemble(context, speech, history);
            REQUIRE(pose.status == Aligned);
            REQUIRE(pose.envelope);
            CHECK(pose.envelope->Spatial().size() == 1);

            sample.controllerPress = ImmersiveControllerPress{sample.earliest, sample.latest};
            const auto pressed = ImmersiveCommandEnvelope::Assemble(context, speech, history);
            CHECK(pressed.status == InvalidSpatialEvidence);
            CHECK_FALSE(pressed.envelope);

            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            REQUIRE(capture.RecordPointing(sample) == ImmersiveSpatialCaptureStatus::Recorded);
            capture.Seal();
            const auto preview = capture.AssemblePreview(speech, sample.cutoff);
            REQUIRE(preview.status == SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Spatial().empty());
        }

        TEST_CASE("Immersive listening freezes one context's spatial history at seal", "[agent][immersive][speech]") {
            using RecordStatus = ImmersiveSpatialCaptureStatus;
            using CommandStatus = ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            ImmersiveSpatialCapture capture;
            auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            sample.controllerPress = ImmersiveControllerPress{sample.earliest, sample.latest};
            const std::span observation{&sample, 1};
            CHECK(capture.Record(context, observation) == RecordStatus::Closed);
            capture.Begin(context);
            CHECK(capture.Assemble(speech, sample.cutoff).status == CommandStatus::SpatialCaptureOpen);
            SpeechFixture foreign;
            CHECK(capture.Record(foreign.Context(), observation) == RecordStatus::StaleContext);
            auto foreignPointer = sample;
            ++foreignPointer.cutoff.session.slot.generation;
            CHECK(capture.RecordPointing(foreignPointer) == RecordStatus::StaleContext);
            REQUIRE(capture.RecordPointing(sample) == RecordStatus::Recorded);
            capture.Seal();
            CHECK(capture.RecordPointing(sample) == RecordStatus::Closed);
            const auto command = capture.Assemble(speech, sample.cutoff);
            REQUIRE(command.status == CommandStatus::Aligned);
            REQUIRE(command.envelope);
            REQUIRE(command.envelope->Spatial().size() == 1);
            CHECK(command.envelope->Spatial().front().cutoff == sample.cutoff);
            fixture.owner.Revoke();
            CHECK(capture.Assemble(speech, sample.cutoff).status == CommandStatus::StaleEvidence);
        }

        TEST_CASE("Retiring an XR pointer withdraws its points while retaining the local transcript", "[agent][immersive][speech]") {
            using RecordStatus = ImmersiveSpatialCaptureStatus;
            using CommandStatus = ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            sample.controllerPress = ImmersiveControllerPress{sample.earliest, sample.latest};
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            capture.RetirePointingSource();
            CHECK_FALSE(capture.PointingSourceRetired());
            REQUIRE(capture.RecordPointing(sample) == RecordStatus::Recorded);

            SECTION("tracking is lost during capture") {
                capture.RetirePointingSource();
                CHECK(capture.RecordPointing(sample) == RecordStatus::PointingSourceRetired);
                capture.Seal();
            }
            SECTION("the pointer is replaced after the panel receives the final result") {
                capture.Seal();
                auto aligned = capture.AssemblePreview(speech, sample.cutoff);
                REQUIRE(aligned.status == CommandStatus::Aligned);
                REQUIRE(aligned.envelope);
                REQUIRE(aligned.envelope->Spatial().size() == 1);
                const auto reviewLifetime = aligned.envelope->SpatialLifetime();
                CHECK_FALSE(reviewLifetime.IsCancellationRequested());
                aligned.envelope->DiscardRetiredSpatial();
                CHECK(aligned.envelope->Spatial().size() == 1);
                capture.RetirePointingSource();
                CHECK(reviewLifetime.IsCancellationRequested());
                CHECK_FALSE(aligned.envelope->IsCurrent(sample.cutoff));
                aligned.envelope->DiscardRetiredSpatial();
                CHECK(aligned.envelope->Spatial().empty());
                CHECK(aligned.envelope->IsCurrent());
                CHECK(aligned.envelope->IsCurrent(sample.cutoff));
                CHECK(aligned.envelope->Speech().Hypothesis().text == Transcript().text);
            }
            CHECK(capture.PointingSourceRetired());
            const auto preview = capture.AssemblePreview(speech, sample.cutoff);
            REQUIRE(preview.status == CommandStatus::SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Speech().Hypothesis().text == Transcript().text);
            CHECK(preview.envelope->Spatial().empty());

            capture.Begin(context);
            CHECK_FALSE(capture.PointingSourceRetired());
            CHECK(capture.RecordPointing(sample) == RecordStatus::Recorded);
        }

        TEST_CASE("A fresh or destroyed spatial capture withdraws derived evidence", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto sample = SpatialObservation(context, 1, 1'005'000, 1'015'000);
            sample.controllerPress = ImmersiveControllerPress{sample.earliest, sample.latest};
            std::optional<ImmersiveCommandEnvelope> retained;
            {
                ImmersiveSpatialCapture capture;
                capture.Begin(context);
                REQUIRE(capture.RecordPointing(sample) == ImmersiveSpatialCaptureStatus::Recorded);
                capture.Seal();
                retained = capture.Assemble(speech, sample.cutoff).envelope;
                REQUIRE(retained);
                const auto prior = retained->SpatialLifetime();

                capture.Begin(context);
                CHECK(prior.IsCancellationRequested());
                CHECK(retained->Spatial().empty());
                REQUIRE(capture.RecordPointing(sample) == ImmersiveSpatialCaptureStatus::Recorded);
                capture.Seal();
                retained = capture.Assemble(speech, sample.cutoff).envelope;
                REQUIRE(retained);
                CHECK(retained->Spatial().size() == 1);
                CHECK_FALSE(retained->SpatialLifetime().IsCancellationRequested());
            }
            CHECK(retained->SpatialLifetime().IsCancellationRequested());
            CHECK(retained->Spatial().empty());
            CHECK(retained->Speech().Hypothesis().text == Transcript().text);
        }

        TEST_CASE("Immersive listening never assembles a truncated spatial history", "[agent][immersive][speech]") {
            using RecordStatus = ImmersiveSpatialCaptureStatus;
            using CommandStatus = ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            std::array<ImmersiveSpatialObservation, ImmersiveCommandEnvelope::MaximumObservations> samples;
            for (std::size_t index = 0; index < samples.size(); ++index) {
                const auto timestamp = 1'000'000 + index * 1'000;
                samples[index] = SpatialObservation(context, index + 1, timestamp, timestamp);
            }
            CHECK(capture.Record(context, samples) == RecordStatus::Recorded);
            CHECK(capture.Record(context, std::span{samples}.first(1)) == RecordStatus::CapacityExceeded);
            capture.Seal();
            const auto overflow = capture.Assemble(speech, samples.back().cutoff);
            CHECK(overflow.status == CommandStatus::CapacityExceeded);
            CHECK_FALSE(overflow.envelope);
            const auto preview = capture.AssemblePreview(speech, samples.back().cutoff);
            REQUIRE(preview.status == CommandStatus::SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Spatial().empty());

            capture.Reset();
            CHECK(capture.Assemble(speech, samples.back().cutoff).status == CommandStatus::StaleEvidence);
            capture.Begin(context);
            capture.Seal();
            const auto restarted = capture.Assemble(speech, {});
            REQUIRE(restarted.status == CommandStatus::SpeechOnly);
            REQUIRE(restarted.envelope);
            CHECK(restarted.envelope->Spatial().empty());
        }

        TEST_CASE("Immersive local preview keeps speech only when optional XR evidence is rejected", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto sample = SpatialObservation(context, 1, 995'000, 1'005'000);
            const auto currentCutoff = sample.cutoff;
            SECTION("measurement straddles the phrase start") {}
            SECTION("measurement belongs to a different clock domain") {
                ++sample.latest.clockDomain;
            }
            SECTION("retained observation belongs to an old origin") {
                sample.cutoff.origin = XR::XRWorldOriginRevision::Create(2).Value();
                sample.candidate.space.worldOriginRevision = sample.cutoff.origin;
            }
            SECTION("retained observation belongs to a different session") {
                ++sample.cutoff.session.slot.generation;
            }
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            REQUIRE(capture.Record(context, {&sample, 1}) == ImmersiveSpatialCaptureStatus::Recorded);
            CHECK(capture.AssemblePreview(speech, currentCutoff).status == SpatialCaptureOpen);
            capture.Seal();
            const auto preview = capture.AssemblePreview(speech, currentCutoff);
            REQUIRE(preview.status == SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Speech().Hypothesis().text == Transcript().text);
            CHECK(preview.envelope->Spatial().empty());

            SpeechFixture otherCapture;
            const auto otherSpeech = FinalEvidence(otherCapture);
            CHECK(capture.AssemblePreview(otherSpeech, currentCutoff).status == StaleEvidence);
            CHECK_FALSE(capture.AssemblePreview(otherSpeech, currentCutoff).envelope);

            auto foreign = currentCutoff;
            ++foreign.session.slot.generation;
            CHECK_FALSE(capture.AssemblePreview(speech, foreign).envelope);
            fixture.owner.Revoke();
            CHECK_FALSE(preview.envelope->IsCurrent(currentCutoff));
            CHECK_FALSE(capture.AssemblePreview(speech, currentCutoff).envelope);
        }

        TEST_CASE("An unmeasured controller press withdraws the complete spatial review", "[agent][immersive][speech]") {
            using RecordStatus = ImmersiveSpatialCaptureStatus;
            using CommandStatus = ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto measured = SpatialObservation(context, 1, 1'005'000, 1'010'000);
            measured.controllerPress = ImmersiveControllerPress{measured.earliest, measured.latest};
            const auto unmeasured = SpatialObservation(context, 2, 1'012'000, 1'015'000);
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            REQUIRE(capture.RecordPointing(measured) == RecordStatus::Recorded);
            REQUIRE(capture.RecordPointing(unmeasured) == RecordStatus::UnmeasuredPress);
            CHECK(capture.RecordPointing(measured) == RecordStatus::UnmeasuredPress);
            capture.Seal();
            const auto assembled = capture.Assemble(speech, unmeasured.cutoff);
            CHECK(assembled.status == CommandStatus::AmbiguousTiming);
            CHECK_FALSE(assembled.envelope);
            const auto preview = capture.AssemblePreview(speech, unmeasured.cutoff);
            REQUIRE(preview.status == CommandStatus::SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Spatial().empty());
            CHECK(preview.envelope->Speech().Hypothesis().text == Transcript().text);
        }

        TEST_CASE("A timed press with no pose invalidates only the spatial review of an overlapping phrase", "[agent][immersive][speech]") {
            using Record = ImmersiveSpatialCaptureStatus;
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto first = SpatialObservation(context, 1, 1'005'000, 1'010'000);
            first.controllerPress = ImmersiveControllerPress{first.earliest, first.latest};
            const auto second = SpatialObservation(context, 2, 1'025'000, 1'030'000).cutoff;
            const auto device = first.candidate.device;
            ImmersiveControllerPress interval{{5, 1'025'000}, {5, 1'030'000}};
            auto expected = SpeechOnlySpatialRejected;
            SECTION("the measured action is wholly inside speech") {}
            SECTION("the measured action straddles the end of speech") {
                interval.latest = Transcript().end;
            }
            SECTION("the measured action is wholly outside speech") {
                interval = {Transcript().end, Transcript().end};
                expected = Aligned;
            }
            SECTION("an action outside speech conflicts with the recorded controller order") {
                const Audio::AudioMonotonicTimestamp beforeSpeech{Transcript().start.clockDomain, Transcript().start.nanoseconds - 1};
                interval = {beforeSpeech, beforeSpeech};
            }
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            REQUIRE(capture.RecordPointing(first) == Record::Recorded);
            auto retired = second;
            ++retired.session.slot.generation;
            CHECK(capture.RecordUnlocatedPress(retired, device, interval) == Record::StaleContext);
            REQUIRE(capture.RecordUnlocatedPress(second, device, interval) == Record::Recorded);
            capture.Seal();
            CHECK(capture.RecordUnlocatedPress(second, device, interval) == Record::Closed);
            const auto preview = capture.AssemblePreview(speech, second);
            REQUIRE(preview.status == expected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Spatial().size() == (expected == Aligned ? 1 : 0));
            CHECK(preview.envelope->Speech().Hypothesis().text == Transcript().text);
        }

        TEST_CASE("Immersive capture preserves publication order across pose and timing-only records", "[agent][immersive][speech]") {
            using Record = ImmersiveSpatialCaptureStatus;
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            const auto pose = SpatialObservation(context, 2, 1'005'000, 1'010'000);
            const auto earlier = SpatialObservation(context, 1, 0, 0).cutoff;
            const auto current = SpatialObservation(context, 3, 0, 0).cutoff;
            const ImmersiveControllerPress outside{Transcript().end, Transcript().end};
            auto other = pose.candidate.device;
            ++other.slot.index;
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            SECTION("a late timing-only record cannot leave a newer pose eligible") {
                REQUIRE(capture.Record(context, std::span{&pose, 1}) == Record::Recorded);
                CHECK(capture.RecordUnlocatedPress(earlier, other, outside) == Record::OutOfOrder);
            }
            SECTION("a late pose cannot be inserted before a timing-only record") {
                REQUIRE(capture.RecordUnlocatedPress(current, other, outside) == Record::Recorded);
                CHECK(capture.Record(context, std::span{&pose, 1}) == Record::OutOfOrder);
            }
            SECTION("both controllers may contribute to the same publication") {
                REQUIRE(capture.RecordUnlocatedPress(pose.cutoff, other, outside) == Record::Recorded);
                REQUIRE(capture.Record(context, std::span{&pose, 1}) == Record::Recorded);
                capture.Seal();
                CHECK(capture.Assemble(speech, current).status == Aligned);
                return;
            }
            CHECK(capture.RecordUnlocatedPress(current, other, outside) == Record::OutOfOrder);
            capture.Seal();
            CHECK(capture.Assemble(speech, current).status == AmbiguousTiming);
            const auto preview = capture.AssemblePreview(speech, current);
            REQUIRE(preview.status == SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Spatial().empty());
            CHECK(preview.envelope->Speech().Hypothesis().text == Transcript().text);
        }

        TEST_CASE("Timing-only presses share the XR publication timeline across controllers", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto pose = SpatialObservation(context, 1, 1'005'000, 1'010'000);
            const auto second = SpatialObservation(context, 2, 0, 0).cutoff;
            const auto third = SpatialObservation(context, 3, 0, 0).cutoff;
            const auto current = SpatialObservation(context, 4, 0, 0).cutoff;
            const ImmersiveControllerPress outside{Transcript().end, Transcript().end};
            std::array presses{ImmersiveUnlocatedPress{second, pose.candidate.device, outside},
                               ImmersiveUnlocatedPress{third, pose.candidate.device, outside}};
            ++presses[1].device.slot.index;
            auto expected = AmbiguousTiming;
            SECTION("distinct controllers can have overlapping press times") {
                expected = Aligned;
            }
            SECTION("independent presses can share the exact same tracking publication") {
                presses[1].cutoff = second;
                expected = Aligned;
            }
            SECTION("a pose without a press still fixes the timestamp of its tracking revision") {
                presses[0].cutoff.tracking = pose.cutoff.tracking;
            }
            SECTION("different tracking revisions cannot reuse a timestamp across devices") {
                presses[1].cutoff.sampledAt = second.sampledAt;
            }
            SECTION("a later revision cannot predate another controller's located press") {
                pose.controllerPress = ImmersiveControllerPress{pose.earliest, pose.latest};
                pose.candidate.device.slot.index += 2;
                pose.cutoff.sampledAt = XR::XRRuntimeTime::Create(40).Value();
            }
            SECTION("timing-only records remain in publication order") {
                std::swap(presses[0], presses[1]);
            }
            const ImmersiveSpatialHistoryView history{context, current, {&pose, 1}, {}, presses};
            const auto assembled = ImmersiveCommandEnvelope::Assemble(context, speech, history);
            CHECK(assembled.status == expected);
            CHECK(assembled.envelope.has_value() == (expected == Aligned));
        }

        TEST_CASE("Pose observations and presses without poses share one immersive capture budget", "[agent][immersive][speech]") {
            using Record = ImmersiveSpatialCaptureStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            const auto observation = SpatialObservation(context, 1, 1'005'000, 1'010'000);
            const ImmersiveControllerPress interval{observation.earliest, observation.latest};
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            for (std::size_t i = 1; i < ImmersiveCommandEnvelope::MaximumObservations; ++i)
                REQUIRE(capture.RecordUnlocatedPress(observation.cutoff, observation.candidate.device, interval) == Record::Recorded);
            REQUIRE(capture.Record(context, std::span{&observation, 1}) == Record::Recorded);
            CHECK(capture.RecordUnlocatedPress(observation.cutoff, observation.candidate.device, interval) == Record::CapacityExceeded);
            capture.Seal();
            const auto preview = capture.AssemblePreview(speech, observation.cutoff);
            REQUIRE(preview.status == ImmersiveCommandStatus::SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Spatial().empty());
        }

        TEST_CASE("A press during speech with an out-of-window pose withdraws earlier spatial evidence", "[agent][immersive][speech]") {
            using enum ImmersiveCommandStatus;
            SpeechFixture fixture;
            const auto speech = FinalEvidence(fixture);
            const auto context = fixture.Context();
            auto first = SpatialObservation(context, 1, 1'005'000, 1'010'000);
            first.controllerPress = ImmersiveControllerPress{first.earliest, first.latest};
            const auto phraseEnd = Transcript().end;
            auto later = SpatialObservation(context, 2, phraseEnd.nanoseconds, phraseEnd.nanoseconds);
            later.controllerPress = ImmersiveControllerPress{{5, 1'025'000}, {5, 1'030'000}};
            SECTION("the second press is inside speech") {}
            SECTION("the second press straddles the end of speech") {
                later.controllerPress->latest = phraseEnd;
            }
            ImmersiveSpatialCapture capture;
            capture.Begin(context);
            REQUIRE(capture.RecordPointing(first) == ImmersiveSpatialCaptureStatus::Recorded);
            REQUIRE(capture.RecordPointing(later) == ImmersiveSpatialCaptureStatus::Recorded);
            capture.Seal();
            const auto preview = capture.AssemblePreview(speech, later.cutoff);
            REQUIRE(preview.status == SpeechOnlySpatialRejected);
            REQUIRE(preview.envelope);
            CHECK(preview.envelope->Spatial().empty());
            CHECK(preview.envelope->Speech().Hypothesis().text == Transcript().text);
        }

        TEST_CASE("Immersive speech issues owned partial and final evidence after sealing PCM", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            CHECK(fixture.stream->Poll().status == Status::Pending);
            std::string recognizerText{"Seçili nesne"};
            auto transcript = Transcript();
            transcript.text = recognizerText;
            fixture.provider.next = transcript;
            const auto partial = fixture.stream->Poll();
            REQUIRE(partial.evidence);
            recognizerText.front() = 'X';
            CHECK(partial.evidence->Hypothesis().text == "Seçili nesne");
            CHECK(partial.evidence->Locale() == "tr-TR");
            CHECK(partial.evidence->Context().Generation() == fixture.Context().Generation());

            REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
            REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
            CHECK(fixture.provider.finished == 1);
            fixture.provider.next = Transcript(Kind::Final);
            const auto completed = fixture.stream->Poll();
            REQUIRE(completed.status == Status::Finished);
            REQUIRE(completed.evidence);
            CHECK(completed.evidence->Hypothesis().kind == Kind::Final);
            CHECK_FALSE(fixture.stream->Poll().evidence);
            fixture.stream.reset();
            CHECK(completed.evidence->IsCurrent());
            fixture.owner.Revoke();
            CHECK_FALSE(completed.evidence->IsCurrent());
        }

        TEST_CASE("Immersive speech ends on a changed capture or revoked context", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            fixture.provider.next = Transcript();
            const auto partial = fixture.stream->Poll();
            REQUIRE(partial.evidence);
            auto expected = Status::CaptureInterrupted;
            auto source = fixture.source;
            auto block = Capture::AudioCapturedBlock{.start = {5, 1'041'666}, .firstFrame = 2, .sequence = 2, .frames = 2};
            SECTION("device generation changed") {
                ++source.generation;
            }
            SECTION("source discontinuity") {
                block.missingSourceFramesBefore = 1;
            }
            SECTION("ring dropped PCM") {
                block.droppedFramesBefore = 2;
            }
            SECTION("editor context revoked") {
                fixture.owner.Revoke();
                expected = Status::StaleContext;
            }
            SECTION("host muted or withdrew capture permission") {
                fixture.stop.request_stop();
                expected = Status::Cancelled;
            }
            CHECK(fixture.stream->Append(source, block, fixture.Samples) == expected);
            CHECK(fixture.provider.blocks == 1);
            CHECK(fixture.provider.cancelled == 1);
            CHECK_FALSE(partial.evidence->IsCurrent());
        }

        TEST_CASE("Immersive speech admits capture rounding and rejects discontinuous PCM", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            fixture.provider.next = Transcript();
            const auto partial = fixture.stream->Poll();
            REQUIRE(partial.evidence);
            auto block = Capture::AudioCapturedBlock{.start = {5, 1'041'666}, .firstFrame = 2, .sequence = 2, .frames = 2};
            auto expected = Status::Accepted;
            SECTION("next block starts at the floor of the previous frame boundary") {}
            SECTION("next block starts at the ceiling of the previous frame boundary") {
                ++block.start.nanoseconds;
            }
            SECTION("next block starts before the rounded boundary") {
                --block.start.nanoseconds;
                expected = Status::CaptureInterrupted;
            }
            SECTION("next block starts after the rounded boundary without reporting dropped frames") {
                block.start.nanoseconds += 2;
                expected = Status::CaptureInterrupted;
            }
            CHECK(fixture.stream->Append(fixture.source, block, fixture.Samples) == expected);
            CHECK(fixture.provider.blocks == (expected == Status::Accepted ? 2 : 1));
            CHECK(partial.evidence->IsCurrent() == (expected == Status::Accepted));
        }

        TEST_CASE("Immersive speech measures each block against the original capture clock", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            Capture::AudioCapturedBlock block{.start = {5, 1'041'667}, .firstFrame = 2, .sequence = 2, .frames = 2};
            REQUIRE(fixture.stream->Append(fixture.source, block, fixture.Samples) == Status::Accepted);
            block = {.start = {5, 1'083'334}, .firstFrame = 4, .sequence = 3, .frames = 2};
            REQUIRE(fixture.stream->Append(fixture.source, block, fixture.Samples) == Status::Accepted);
            block = {.start = {5, 1'125'001}, .firstFrame = 6, .sequence = 4, .frames = 2};
            CHECK(fixture.stream->Append(fixture.source, block, fixture.Samples) == Status::CaptureInterrupted);
            CHECK(fixture.provider.blocks == 3);
        }

        TEST_CASE("Immersive speech rejects stale, malformed and low confidence updates", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            auto transcript = Transcript();
            auto expected = Status::InvalidTranscript;
            const std::string oversized(ImmersiveSpeechEvidence::MaximumTextBytes + 1, 'x');
            SECTION("future transcript") {
                transcript.end.nanoseconds += 100'000;
            }
            SECTION("foreign clock") {
                ++transcript.start.clockDomain;
            }
            SECTION("invalid UTF-8") {
                transcript.text = "\xff";
            }
            SECTION("text exceeds budget") {
                transcript.text = oversized;
            }
            SECTION("unsealed final") {
                transcript.kind = Kind::Final;
            }
            SECTION("missing confidence") {
                transcript.confidence = std::numeric_limits<float>::quiet_NaN();
            }
            SECTION("low confidence partial") {
                transcript.confidence = 0.2F;
                expected = Status::DraftWithdrawn;
            }
            SECTION("revoked while provider was polling") {
                fixture.provider.stopDuringPoll = &fixture.stop;
                expected = Status::Cancelled;
            }
            fixture.provider.next = transcript;
            const auto update = fixture.stream->Poll();
            CHECK(update.status == expected);
            CHECK_FALSE(update.evidence);
        }

        TEST_CASE("New speech hypotheses revoke all copies of the previous draft", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            fixture.provider.next = Transcript();
            const auto old = fixture.stream->Poll();
            REQUIRE(old.evidence);
            const auto retained = *old.evidence;
            REQUIRE_FALSE(retained.PreviewText(Kind::Partial).empty());

            auto next = Transcript();
            next.text = "Updated text";
            auto status = Status::Accepted;
            SECTION("a corrected draft") {}
            SECTION("a withdrawal under the confidence threshold") {
                next.confidence = 0.2F;
                status = Status::DraftWithdrawn;
            }
            SECTION("the accepted final") {
                REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
                next.kind = Kind::Final;
                status = Status::Finished;
            }
            fixture.provider.next = next;
            const auto current = fixture.stream->Poll();
            REQUIRE(current.status == status);
            CHECK_FALSE(retained.IsCurrent());
            CHECK(retained.PreviewText(Kind::Partial).empty());
            CHECK(retained.Hypothesis().text.empty());
            if (status == Status::DraftWithdrawn) {
                CHECK_FALSE(current.evidence);
            } else {
                REQUIRE(current.evidence);
                CHECK(current.evidence->PreviewText(next.kind) == next.text);
            }
        }

        TEST_CASE("Speech evidence cannot carry invisible control formatting into review", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            auto readable = Transcript();
            readable.text = "I\u0307\u015f\u0131k\u00a0\u0645\u06cc\u200c\u0631\u0648\u0645 \U0001f469\u200d\U0001f4bb";
            fixture.provider.next = readable;
            const auto draft = fixture.stream->Poll();
            REQUIRE(draft.evidence);
            CHECK(draft.evidence->PreviewText(Kind::Partial) == readable.text);

            const auto kind = GENERATE(Kind::Partial, Kind::Final);
            if (kind == Kind::Final)
                REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
            auto unsafe = Transcript(kind);
            SECTION("blank transcript") {
                unsafe.text = " \t\n ";
            }
            SECTION("Unicode whitespace without display content") {
                unsafe.text = "\u00a0\u202f\u3000";
            }
            SECTION("default-ignorable characters without display content") {
                unsafe.text = "\u00a0\u200d\u2060\ufeff\U000e0100";
            }
            SECTION("ASCII control") {
                unsafe.text = "preview\x1b hidden";
            }
            SECTION("Unicode control") {
                unsafe.text = "preview\u0085 hidden";
            }
            SECTION("directional mark") {
                unsafe.text = "preview \u061c\u200f hidden";
            }
            SECTION("directional override") {
                unsafe.text = "preview \u202e hidden";
            }
            SECTION("directional isolate") {
                unsafe.text = "preview \u2067 hidden";
            }
            fixture.provider.next = unsafe;
            const auto update = fixture.stream->Poll();
            CHECK(update.status == Status::InvalidTranscript);
            CHECK_FALSE(update.evidence);
            CHECK_FALSE(draft.evidence->IsCurrent());
            CHECK(draft.evidence->PreviewText(Kind::Partial).empty());
        }

        TEST_CASE("Immersive speech distinguishes adapter-reported malformed output from unavailability", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            fixture.StartWithAudio();
            fixture.provider.next = Transcript();
            const auto draft = fixture.stream->Poll();
            REQUIRE(draft.evidence);
            auto expected = Status::InvalidTranscript;
            SECTION("invalid transcript") {
                fixture.provider.next = SpeechProviderInvalidTranscript{};
            }
            SECTION("provider unavailable") {
                fixture.provider.next = SpeechProviderUnavailable{};
                expected = Status::ProviderUnavailable;
            }
            const auto update = fixture.stream->Poll();
            CHECK(update.status == expected);
            CHECK_FALSE(update.evidence);
            CHECK_FALSE(draft.evidence->IsCurrent());
            CHECK(draft.evidence->PreviewText(Kind::Partial).empty());
            CHECK(fixture.provider.cancelled == 1);
        }

        TEST_CASE("Speech locale admission rejects malformed language tags before provider selection", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            const auto context = fixture.Context();
            const auto prepare = [&](const std::string_view locale) {
                return ImmersiveSpeechTranscription::Prepare(fixture.owner, context, fixture.source, locale, 0.5F,
                                                             fixture.stop.get_token());
            };
            for (const auto *locale : {"123", "e1-US", "a", "abcdefghi", "en-123456789", "en--US", "en-US-", "tr_TR"}) {
                CAPTURE(locale);
                const auto rejected = prepare(locale);
                CHECK(rejected.status == Status::InvalidRequest);
                CHECK_FALSE(rejected.stream);
            }
            for (const auto *locale : {"tr-TR", "zh-Hant-TW", "es-419", "de-DE-u-co-phonebk"}) {
                CAPTURE(locale);
                const auto admitted = prepare(locale);
                CHECK(admitted.status == Status::Accepted);
                CHECK(admitted.stream);
            }
        }

        TEST_CASE("Immersive speech bounds provider attempts, hypotheses and audio time", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            SECTION("provider unavailable") {
                fixture.Prepare();
                fixture.provider.available = false;
                CHECK(fixture.stream->Start(fixture.provider) == Status::ProviderUnavailable);
                CHECK(fixture.stream->Start(fixture.provider) == Status::ProviderUnavailable);
                CHECK(fixture.provider.opens == 1);
            }
            SECTION("update flood") {
                fixture.StartWithAudio();
                fixture.provider.next = Transcript();
                for (unsigned update = 0; update < 64; ++update)
                    REQUIRE(fixture.stream->Poll().evidence.has_value());
                const auto exhausted = fixture.stream->Poll();
                CHECK(exhausted.status == Status::HypothesisLimitExceeded);
                CHECK_FALSE(exhausted.evidence);
                CHECK(fixture.stream->Start(fixture.provider) == Status::HypothesisLimitExceeded);
                CHECK(fixture.provider.opens == 1);
            }
            SECTION("PCM window exceeded") {
                fixture.StartWithAudio();
                const Capture::AudioCapturedBlock late{.start = {5, 16'000'000'000}, .firstFrame = 2, .sequence = 2, .frames = 2};
                CHECK(fixture.stream->Append(fixture.source, late, fixture.Samples) == Status::CaptureLimitExceeded);
                CHECK(fixture.provider.blocks == 1);
            }
        }

        TEST_CASE("Immersive speech never sends PCM beyond the capture deadline", "[agent][immersive][speech]") {
            SpeechFixture fixture;
            constexpr std::uint32_t FramesPerBlock = 4'000;
            constexpr std::uint64_t NanosecondsPerSecond = 1'000'000'000;
            auto source = fixture.source;
            source.maximumFrames = FramesPerBlock;
            const auto start = SpeechFixture::FirstBlock().start;
            auto prepared =
                ImmersiveSpeechTranscription::Prepare(fixture.owner, fixture.Context(), source, "tr-TR", 0.5F, fixture.stop.get_token());
            REQUIRE(prepared.status == Status::Accepted);
            auto &stream = *prepared.stream;
            REQUIRE(stream.Start(fixture.provider) == Status::Accepted);
            const std::array<Audio::AudioSample, FramesPerBlock> samples{};
            const auto seconds = static_cast<std::uint64_t>(ImmersiveSpeechTranscription::MaximumInputDuration.count());
            const auto limit = seconds * source.format.sampleRate;
            REQUIRE(limit % FramesPerBlock == 0);
            auto block = Capture::AudioCapturedBlock{.start = start, .sequence = 1, .frames = FramesPerBlock};
            for (; block.firstFrame + FramesPerBlock < limit; ++block.sequence) {
                REQUIRE(stream.Append(source, block, samples) == Status::Accepted);
                block.firstFrame += FramesPerBlock;
                block.start.nanoseconds = start.nanoseconds + block.firstFrame * NanosecondsPerSecond / source.format.sampleRate;
            }
            const auto accepted = fixture.provider.blocks;
            auto expected = Status::Accepted;
            SECTION("the last block uses the floor of the exact sample boundary") {}
            SECTION("the last block uses the ceiling of the exact sample boundary") {
                ++block.start.nanoseconds;
            }
            SECTION("the last block starts outside both permitted roundings") {
                block.start.nanoseconds += 2;
                expected = Status::CaptureInterrupted;
            }
            CHECK(stream.Append(source, block, samples) == expected);
            CHECK(fixture.provider.blocks == accepted + (expected == Status::Accepted ? 1U : 0U));
            if (expected == Status::Accepted) {
                const auto acceptedFrames = fixture.provider.blocks;
                const Capture::AudioCapturedBlock beyond{.start = {start.clockDomain, start.nanoseconds + NanosecondsPerSecond * seconds},
                                                         .firstFrame = limit,
                                                         .sequence = block.sequence + 1,
                                                         .frames = 1};
                CHECK(stream.Append(source, beyond, std::span{samples}.first(1)) == Status::CaptureLimitExceeded);
                CHECK(fixture.provider.blocks == acceptedFrames);
            }
        }
    }  // namespace
}  // namespace Horo::Editor
