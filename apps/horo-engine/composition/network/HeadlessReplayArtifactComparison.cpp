#include "HeadlessReplayArtifact.h"
#include "HeadlessReplayManifest.h"
#include "HeadlessReplayTimeline.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/PerceptionMemory.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Foundation/Utf8.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <new>
#include <nlohmann/json.hpp>
#include <ostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace Horo::Application::Internal {
    /** @copydoc ReadHeadlessReplayWord */
    std::uint64_t ReadHeadlessReplayWord(const nlohmann::json &field) {
        const auto &text = field.get_ref<const std::string &>();
        std::uint64_t value{};
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || (text.size() > 1 && text.front() == '0'))
            throw InvalidHeadlessReplayEvidence{};
        return value;
    }

    /** @copydoc ReadHeadlessReplayDigest */
    Sha256Digest ReadHeadlessReplayDigest(const nlohmann::json &field) {
        const auto digest = ParseSha256(field.get_ref<const std::string &>());
        if (digest.HasError() || digest.Value() == Sha256Digest{})
            throw InvalidHeadlessReplayEvidence{};
        return digest.Value();
    }

    /** @copydoc ReadHeadlessReplayDecisionRecord */
    nlohmann::json ReadHeadlessReplayDecisionRecord(const nlohmann::json &record) {
        constexpr std::array stableIds{"graphId", "callerId", "nodeId", "taskId", "transitionId", "keyId"};
        constexpr std::array ordinals{"kind", "occurrence", "parentOccurrence", "state", "transitionOrdinalOrCount"};
        auto normalized = nlohmann::json::object();
        for (const auto *key : stableIds)
            normalized[key] = std::to_string(ReadHeadlessReplayWord(record.at(key)));
        for (const auto *key : ordinals) {
            const auto &value = record.at(key);
            if (!value.is_number_unsigned() || value > std::numeric_limits<std::uint32_t>::max())
                throw InvalidHeadlessReplayEvidence{};
            normalized[key] = value;
        }
        const auto &activeTask = record.at("hasActiveTaskHandle");
        const auto &score = record.at("utilityScore");
        if (normalized.at("kind") > static_cast<unsigned>(AI::DecisionStepRecordKind::StateMachineTransition) ||
            normalized.at("state") > static_cast<unsigned>(AI::AiTaskState::Cancelled) || !activeTask.is_boolean() ||
            (!score.is_null() && !score.is_number()))
            throw InvalidHeadlessReplayEvidence{};
        normalized["hasActiveTaskHandle"] = activeTask;
        normalized["utilityScore"] = nullptr;
        if (!score.is_null()) {
            const auto value = score.get<double>();
            if (!std::isfinite(value) || value < 0 || value > 1)
                throw InvalidHeadlessReplayEvidence{};
            normalized["utilityScore"] = value == 0 ? 0.0 : value;
        }
        return normalized;
    }

    namespace {
        using Json = nlohmann::json;
        using Comparison = Result<std::optional<AI::AiReplayDivergence>>;
        using ApprovedReplayDigests = std::array<Sha256Digest, 2>;
        using enum AI::AiReplayBoundary;
        using InvalidEvidence = InvalidHeadlessReplayEvidence;

        struct PortableBoundary final {
            AI::AiReplayBoundaryProfile profile;
            AI::AiReplayObservation observation;
        };

        struct PortableReplay final {
            std::uint64_t tick{};
            std::uint64_t agent{};
            std::array<PortableBoundary, AI::AiReplayBoundaryCount> boundaries;

            PortableBoundary &At(AI::AiReplayBoundary boundary) noexcept {
                return boundaries[static_cast<std::size_t>(boundary)];
            }
        };

        /** @brief JSON numeric equality alone accepts floating-point spellings of integer wire versions. */
        std::uint64_t ReadVersion(const Json &section, const char *key = "schemaVersion") {
            const auto &version = section.at(key);
            if (!version.is_number_unsigned())
                throw InvalidEvidence{};
            return version.get<std::uint64_t>();
        }

        /** @brief Reads a required nonzero owner identity or publication revision. */
        std::uint64_t ReadIdentity(const Json &field) {
            if (const auto value = ReadHeadlessReplayWord(field); value != 0)
                return value;
            throw InvalidEvidence{};
        }

        /** @brief Recomputes exact hashes for portable records retained in the file. */
        Sha256Digest HashJson(const Json &value) {
            const auto text = value.dump();
            return ComputeSha256(std::as_bytes(std::span{text}));
        }

        /** @brief Requires the format's recorded coverage to match exactly the sections supplied. */
        void ValidateCoverage(const Json &file, const PortableReplay &replay) {
            HeadlessReplayCoverage coverage;
            std::ranges::transform(replay.boundaries, coverage.begin(), [](const PortableBoundary &boundary) {
                return boundary.profile.coverage;
            });
            const auto expected = EncodeHeadlessReplayManifest(coverage);
            if (!file.at("manifest").at("version").is_number_unsigned() || file.at("manifest") != expected.manifest ||
                file.at("recordedBoundaries") != expected.recordedBoundaries)
                throw InvalidEvidence{};
        }

        /** @brief Verifies the preorder address emitted by the cooked closure without requiring parents to appear first in the trace. */
        void ValidateOccurrence(const Json &record, const Json &root) {
            const auto &index = record.at("occurrence");
            const auto &parent = record.at("parentOccurrence");
            const auto &graph = record.at("graphId");
            const bool hasCaller = record.at("callerId") != "0";
            if (index == 0) {
                if (parent != 0 || hasCaller || graph != root)
                    throw InvalidEvidence{};
            } else if (parent >= index || !hasCaller || graph == "0" || graph == root) {
                throw InvalidEvidence{};
            }
        }

        /** @brief Builds Decision compatibility and tick evidence from declared v4 fields. */
        PortableBoundary ReadDecision(const Json &decision) {
            const auto &records = decision.at("records");
            const auto &blackboard = decision.at("blackboard");
            const auto &schemaVersion = blackboard.at("schemaVersion");
            const auto &instance = blackboard.at("instanceGeneration");
            const auto &outcome = decision.at("outcome");
            if (ReadVersion(decision, "traceVersion") != AI::DecisionTraceHeader::CurrentVersion || !records.is_array() ||
                records.size() > AI::DecisionStepTrace::MaximumRecords || !outcome.is_number_unsigned() ||
                outcome > static_cast<unsigned>(AI::AiTaskState::Cancelled) || !schemaVersion.is_number_unsigned() || schemaVersion == 0 ||
                schemaVersion > std::numeric_limits<std::uint32_t>::max() || !instance.is_number_unsigned() || instance == 0 ||
                instance > std::numeric_limits<std::uint32_t>::max())
                throw InvalidEvidence{};
            const auto plan = ReadHeadlessReplayDigest(decision.at("planDigest"));
            const auto profile = HashJson(Json::array(
                {FormatSha256(plan), ReadIdentity(decision.at("rootGraphId")), ReadIdentity(blackboard.at("schemaId")), schemaVersion}));
            auto normalized = Json::array();
            for (const auto &record : records) {
                normalized.push_back(ReadHeadlessReplayDecisionRecord(record));
                ValidateOccurrence(normalized.back(), decision.at("rootGraphId"));
            }
            return {{AI::AiReplayCoverage::Deterministic, AI::DecisionTraceHeader::CurrentVersion, profile},
                    {{ReadIdentity(blackboard.at("schemaGeneration")), ReadIdentity(blackboard.at("revision"))},
                     HashJson(Json::array({outcome, instance, std::move(normalized)}))}};
        }

        /** @brief Reads scene, decision and canonical AI evidence with their original identifiers and revisions. */
        PortableReplay ReadRequired(const Json &file) {
            constexpr auto deterministic = AI::AiReplayCoverage::Deterministic;
            const auto sceneId = ReadIdentity(file.at("sceneDefinitionId"));
            const auto &scene = file.at("sceneInput");
            const auto &canonical = file.at("canonicalAi");
            if (ReadVersion(scene) != HeadlessSceneInputSchemaVersion ||
                ReadVersion(canonical, "recordVersion") != AI::AiCanonicalReferenceRecordVersion)
                throw InvalidEvidence{};
            const auto sceneDigest = ReadHeadlessReplayDigest(scene.at("digest"));
            PortableReplay result{ReadIdentity(file.at("tick")), ReadIdentity(file.at("agentId")), {}};
            result.At(SceneInput) = {{deterministic, HeadlessSceneInputSchemaVersion, sceneDigest},
                                     {{sceneId, ReadIdentity(scene.at("revision"))}, sceneDigest}};
            result.At(CanonicalAi) = {{deterministic, AI::AiCanonicalReferenceRecordVersion, sceneDigest},
                                      {{sceneId, ReadIdentity(canonical.at("sceneStructureRevision"))},
                                       ReadHeadlessReplayDigest(canonical.at("digest"))}};
            result.At(Decision) = ReadDecision(file.at("decision"));
            return result;
        }

        /** @brief Bounds and verifies a native body or Character projection before it can participate in comparison. */
        PortableBoundary ReadMotion(const Json &section, const std::string_view recordsKey, AI::AiReplayStamp stamp,
                                    const std::size_t maximum, const std::uint32_t schema = 1) {
            const auto &records = section.at(recordsKey);
            if (ReadVersion(section) != schema || !records.is_array() || records.size() > maximum)
                throw InvalidEvidence{};
            const auto hash = HashJson(records);
            if (hash != ReadHeadlessReplayDigest(section.at("digest")))
                throw InvalidEvidence{};
            return {{AI::AiReplayCoverage::Deterministic, schema, ReadHeadlessReplayDigest(section.at("settingsDigest"))}, {stamp, hash}};
        }

        /** @brief Reconstructs and checks the solver-owned compatibility digest carried by a portable artifact. */
        Sha256Digest ReadPhysicsConfiguration(const Json &section) {
            const auto &fp = section.at("floatingPoint");
            const auto &architecture = fp.at("architecture");
            if (!architecture.is_number_unsigned() || architecture == 0 ||
                architecture > static_cast<unsigned>(Physics::PhysicsStateFpArchitecture::ArmFpcr))
                throw InvalidEvidence{};
            const Physics::PhysicsReplayConfiguration configuration{ReadHeadlessReplayDigest(section.at("buildDigest")),
                                                                    ReadHeadlessReplayDigest(section.at("solverDigest")),
                                                                    ReadHeadlessReplayDigest(section.at("platformDigest")),
                                                                    ReadHeadlessReplayDigest(section.at("filtersDigest")),
                                                                    ReadHeadlessReplayDigest(section.at("surfacesDigest")),
                                                                    {ReadHeadlessReplayDigest(section.at("settingsDigest"))},
                                                                    {architecture.get<Physics::PhysicsStateFpArchitecture>(),
                                                                     ReadHeadlessReplayWord(fp.at("value"))}};
            const auto profile = configuration.Fingerprint();
            if (profile != ReadHeadlessReplayDigest(section.at("profile")))
                throw InvalidEvidence{};
            return profile;
        }

        /** @brief Binds terminal query evidence and Blackboard writes to their declared commit owners. */
        PortableBoundary ReadQueryBoundary(const Json &section, const AI::AiReplayStamp owner, const std::uint64_t tick,
                                           const AI::AiReplayBoundary boundary) {
            const auto &records = section.at("records");
            if (ReadVersion(section) != 1 || !records.is_array() || records.size() > 32 ||
                ReadIdentity(section.at("revision")) != owner.revision)
                throw InvalidEvidence{};
            for (const auto &record : records) {
                const auto publicationTick = ReadIdentity(record.at("publicationTick"));
                if (boundary == BlackboardSync ? publicationTick >= tick : publicationTick != tick)
                    throw InvalidEvidence{};
            }
            const auto hash = HashJson(records);
            if (hash != ReadHeadlessReplayDigest(section.at("digest")))
                throw InvalidEvidence{};
            return {{AI::AiReplayCoverage::Deterministic, 1, ReadHeadlessReplayDigest(section.at("profile"))}, {owner, hash}};
        }

        /** @brief Validates both published path schemas and projects fixed-owner output as an observation. */
        PortableBoundary ReadNavigationBoundary(const Json &section, const std::uint64_t tick) {
            const auto &records = section.at("results");
            const auto version = ReadVersion(section);
            const auto &scope = section.at("scope").get_ref<const std::string &>();
            const bool fixedOwner = version == HeadlessFixedOwnerNavigationSchemaVersion && scope == HeadlessFixedOwnerNavigationScope;
            if (!fixedOwner && (version != HeadlessBestEffortNavigationSchemaVersion || scope != HeadlessBestEffortNavigationScope))
                throw InvalidEvidence{};
            if (!records.is_array() || records.size() > 32 || ReadIdentity(section.at("tick")) != tick)
                throw InvalidEvidence{};
            const auto hash = HashJson(records);
            if (hash != ReadHeadlessReplayDigest(section.at("digest")))
                throw InvalidEvidence{};
            const auto topology = ReadIdentity(section.at("topology"));
            const auto profile = ReadHeadlessReplayDigest(section.at("profile"));
            return fixedOwner
                       ? PortableBoundary{{AI::AiReplayCoverage::Deterministic, HeadlessFixedOwnerNavigationSchemaVersion, profile},
                                          {{tick, topology}, hash}}
                       : PortableBoundary{{AI::AiReplayCoverage::Nondeterministic, HeadlessBestEffortNavigationSchemaVersion, profile}, {}};
        }

        /** @brief Projects one unchanged version-one frame onto the ordered portable observations. */
        PortableReplay ReadReplayFrame(const Json &file) {
            if (file.at("format") != "horo-ai-replay-evidence" || !file.at("version").is_number_integer() || file.at("version") != 1)
                throw InvalidEvidence{};
            auto result = ReadRequired(file);
            if (const auto stimuli = file.find("perceptionStimuli"); stimuli != file.end()) {
                const auto &records = stimuli->at("records");
                const auto &available = stimuli->at("available");
                const auto &unresolved = stimuli->at("unresolvedSources");
                if (ReadVersion(*stimuli) != HeadlessStimuliSchemaVersion || !records.is_array() ||
                    records.size() > AI::MaximumPerceptionMemoryEntries || !available.is_boolean() || !unresolved.is_number_unsigned() ||
                    unresolved > AI::MaximumPerceptionMemoryEntries - records.size() ||
                    (available == false && (!records.empty() || unresolved != 0)))
                    throw InvalidEvidence{};
            }
            if (const auto navigation = file.find("navigation"); navigation != file.end())
                result.At(Navigation) = ReadNavigationBoundary(*navigation, result.tick);
            if (file.contains("gameplay")) {
                const auto &gameplay = file.at("gameplay");
                const auto &records = gameplay.at("records");
                const auto &transforms = records.at("transforms");
                const auto &source = gameplay.at("source");
                if (ReadVersion(gameplay) != 2 || gameplay.at("scope") != "fixed-transform-submissions" ||
                    (source != "native" && source != "lua") || !transforms.is_array() || transforms.size() > 64 ||
                    !records.at("callbacks").is_number_unsigned() || !records.at("sceneCommandsQueued").is_boolean())
                    throw InvalidEvidence{};
                const auto digest = HashJson(records);
                if (digest != ReadHeadlessReplayDigest(gameplay.at("digest")))
                    throw InvalidEvidence{};
                const auto image = ReadHeadlessReplayDigest(gameplay.at("sourceDigest"));
                const auto profile = ReadHeadlessReplayDigest(gameplay.at("profile"));
                const std::array<std::span<const std::byte>, 2> parts{std::as_bytes(std::span{image.bytes}),
                                                                      std::as_bytes(std::span{profile.bytes})};
                result.At(Gameplay) = {{AI::AiReplayCoverage::Deterministic, 2, ComputeSha256Fragments(parts)},
                                       {{ReadIdentity(gameplay.at("revision")), result.tick}, digest}};
            }
            if (file.contains("queryPublication") || file.contains("blackboardSync")) {
                const auto blackboardRevision = result.At(Decision).observation.stamp.revision;
                result.At(QueryPublication) =
                    ReadQueryBoundary(file.at("queryPublication"), {result.agent, result.tick}, result.tick, QueryPublication);
                result.At(BlackboardSync) =
                    ReadQueryBoundary(file.at("blackboardSync"), {result.agent, blackboardRevision}, result.tick, BlackboardSync);
                if (result.At(QueryPublication).profile != result.At(BlackboardSync).profile)
                    throw InvalidEvidence{};
            }
            if (file.contains("perceptionInput")) {
                const auto &input = file.at("perceptionInput");
                if (ReadVersion(input) != 1 || input.at("scope") != "spatial-publication")
                    throw InvalidEvidence{};
                const auto &scene = result.At(SceneInput);
                result.At(PerceptionInput) = {{AI::AiReplayCoverage::Deterministic, 1, scene.profile.content},
                                              {{scene.observation.stamp.generation, ReadIdentity(input.at("revision"))},
                                               ReadHeadlessReplayDigest(input.at("digest"))}};
            }
            if (file.contains("physics")) {
                const auto &physics = file.at("physics");
                if (physics.at("scope") != "authored-rigid-body-motion")
                    throw InvalidEvidence{};
                const AI::AiReplayStamp stamp{ReadIdentity(physics.at("physicsTick")), ReadIdentity(physics.at("publicationRevision"))};
                auto bodyMotion = ReadMotion(physics, "bodies", stamp, 128, 2);
                bodyMotion.profile.content = ReadPhysicsConfiguration(physics);
                result.At(Physics) = bodyMotion;
                if (file.contains("characterMotion"))
                    result.At(AchievedCharacterMotion) = ReadMotion(file.at("characterMotion"), "records", stamp, 256);
            } else if (file.contains("characterMotion")) {
                throw InvalidEvidence{};
            }
            ValidateCoverage(file, result);
            return result;
        }

        /** @brief Rejects ambiguous object members throughout the bounded portable evidence document. */
        Json ParseReplay(std::span<const std::uint8_t> bytes) {
            std::vector<std::set<std::string>> objectKeys;
            return Json::parse(bytes.begin(), bytes.end(), [&](int depth, Json::parse_event_t event, Json &parsed) {
                using enum Json::parse_event_t;
                if (depth > 18)
                    throw InvalidEvidence{};
                if (event == object_start)
                    objectKeys.emplace_back();
                else if (event == object_end)
                    objectKeys.pop_back();
                else if (event == key && !objectKeys.back().insert(parsed.get_ref<const std::string &>()).second)
                    throw InvalidEvidence{};
                return true;
            });
        }

        /** @brief Reads a bounded regular file, preserving the legacy one-tick representation. */
        Result<std::vector<PortableReplay>> ReadReplay(const std::filesystem::path &path, Json *source = nullptr,
                                                       const Sha256Digest *approved = nullptr) {
            using Outcome = Result<std::vector<PortableReplay>>;
            const auto bytes = NativeDurableFileSystem{}.ReadFileBounded(path, MaximumHeadlessReplayWindowBytes);
            if (bytes.HasError())
                return Outcome::Failure(bytes.ErrorValue());
            if (approved && ComputeSha256(std::as_bytes(std::span{bytes.Value()})) != *approved)
                return Outcome::Failure(MakeError(AI::AIErrors::CanonicalStateInvalid, "Replay does not match its approved digest."));
            auto file = ParseReplay(bytes.Value());
            const auto &version = file.at("version");
            if (file.at("format") != "horo-ai-replay-evidence" || !version.is_number_integer())
                return Outcome::Failure(MakeError(AI::AIErrors::CanonicalSchemaUnsupported));
            if (version == 1 && bytes.Value().size() <= MaximumHeadlessReplayEvidenceBytes) {
                auto frame = ReadReplayFrame(file);
                if (source)
                    *source = std::move(file);
                return Outcome::Success({std::move(frame)});
            }
            if (version != 2 || file.size() != 3)
                return Outcome::Failure(MakeError(AI::AIErrors::CanonicalSchemaUnsupported));
            const auto &frames = file.at("frames");
            if (!frames.is_array() || frames.size() < 2 || frames.size() > MaximumHeadlessReplayTicks)
                throw InvalidEvidence{};
            std::vector<PortableReplay> result;
            result.reserve(frames.size());
            for (const auto &encoded : frames) {
                // Portable capture reserves one byte for the trailing newline.
                if (encoded.dump().size() >= MaximumHeadlessReplayEvidenceBytes)
                    throw InvalidEvidence{};
                auto frame = ReadReplayFrame(encoded);
                if (!result.empty() &&
                    (frame.agent != result.front().agent ||
                     frame.At(SceneInput).observation.stamp.generation != result.front().At(SceneInput).observation.stamp.generation ||
                     frame.tick <= result.back().tick || frame.tick - result.back().tick != 1))
                    throw InvalidEvidence{};
                result.push_back(std::move(frame));
            }
            if (source)
                *source = std::move(file);
            return Outcome::Success(std::move(result));
        }

        /** @brief Tests the original subject and each boundary's schema and content identities. */
        bool Compatible(const PortableReplay &left, const PortableReplay &right) {
            if (left.agent != right.agent)
                return false;
            for (std::size_t index = 0; index < left.boundaries.size(); ++index)
                if (left.boundaries[index].profile != right.boundaries[index].profile)
                    return false;
            return true;
        }

        /** @brief Finds the earliest differing observation in the original fixed boundary order. */
        std::optional<AI::AiReplayDivergence> CompareFrame(const PortableReplay &left, const PortableReplay &right) {
            if (left.tick != right.tick)
                return AI::AiReplayDivergence{std::min(left.tick, right.tick)};
            for (std::size_t index = 0; index < left.boundaries.size(); ++index) {
                const auto &a = left.boundaries[index].observation;
                const auto &b = right.boundaries[index].observation;
                if (a != b)
                    return AI::AiReplayDivergence{left.tick, static_cast<AI::AiReplayBoundary>(index), a.stamp, b.stamp};
            }
            return std::nullopt;
        }

        /** @brief Rejects incompatible profiles before returning the first gap or different boundary. */
        Comparison ComparePortable(std::span<const PortableReplay> left, std::span<const PortableReplay> right) {
            if (left.front().tick != right.front().tick) {
                if (!Compatible(left.front(), right.front()))
                    return Comparison::Failure(MakeError(AI::AIErrors::CanonicalSchemaUnsupported));
                return Comparison::Success(AI::AiReplayDivergence{std::min(left.front().tick, right.front().tick)});
            }
            const auto common = std::min(left.size(), right.size());
            for (std::size_t index = 0; index < common; ++index)
                if (!Compatible(left[index], right[index]))
                    return Comparison::Failure(MakeError(AI::AIErrors::CanonicalSchemaUnsupported));
            for (std::size_t index = 0; index < common; ++index)
                if (const auto divergence = CompareFrame(left[index], right[index]))
                    return Comparison::Success(divergence);
            if (left.size() != right.size())
                return Comparison::Success(AI::AiReplayDivergence{(left.size() > common ? left : right)[common].tick});
            return Comparison::Success(std::nullopt);
        }

        /** @brief Decodes one explicitly provided UTF-8 filename without probing other paths. */
        std::filesystem::path InputPath(const std::string_view text) {
            if (text.empty() || !IsValidUtf8ScalarSequence(text))
                throw InvalidEvidence{};
            const std::filesystem::path path{std::u8string{text.begin(), text.end()}};
            return std::filesystem::absolute(path).lexically_normal();
        }

        /** @brief Borrows one source frame using the same admitted position as the numeric replay window. */
        const Json &SourceFrame(const Json &source, const std::size_t position) {
            return source.at("version") == 2 ? source.at("frames").at(position) : source;
        }

        /** @brief Compares both admitted inputs and optionally attaches a safe link into the timeline. */
        Comparison CompareFiles(const std::filesystem::path &recorded, const std::filesystem::path &replayed, Json *location = nullptr,
                                const ApprovedReplayDigests *approved = nullptr) {
            try {
                Json recordedSource, replayedSource;
                const auto baseline = ReadReplay(recorded, location ? &recordedSource : nullptr, approved ? &(*approved)[0] : nullptr);
                if (baseline.HasError())
                    return Comparison::Failure(baseline.ErrorValue());
                const auto candidate = ReadReplay(replayed, location ? &replayedSource : nullptr, approved ? &(*approved)[1] : nullptr);
                if (candidate.HasError())
                    return Comparison::Failure(candidate.ErrorValue());
                const auto result = ComparePortable(baseline.Value(), candidate.Value());
                if (location && result.HasValue() && result.Value() && result.Value()->boundary) {
                    const auto &difference = *result.Value();
                    const auto &first = baseline.Value().front();
                    const auto position = static_cast<std::size_t>(difference.tick - first.tick);
                    *location =
                        LocateHeadlessReplayDifference(*difference.boundary, difference.tick, first.agent,
                                                       SourceFrame(recordedSource, position), SourceFrame(replayedSource, position));
                }
                return result;
            } catch (const InvalidEvidence &) {
                return Comparison::Failure(MakeError(AI::AIErrors::CanonicalStateInvalid));
            } catch (const Json::exception &) {
                return Comparison::Failure(MakeError(AI::AIErrors::CanonicalStateInvalid));
            } catch (const std::bad_alloc &) {
                return Comparison::Failure(MakeError(AI::AIErrors::DecisionAssetStorageUnavailable));
            }
        }

        /** @brief Compares approved bytes without producing timeline locations or exposing native diagnostics. */
        int CompareApprovedFiles(const std::filesystem::path &recorded, const std::filesystem::path &replayed,
                                 const std::span<char *> hashes, std::ostream &out, std::ostream &err) {
            const auto left = ParseSha256(hashes[0]);
            const auto right = ParseSha256(hashes[1]);
            if (left.HasError() || right.HasError() || left.Value() == Sha256Digest{} || right.Value() == Sha256Digest{}) {
                err << "Approved replay digests are invalid.\n";
                return 2;
            }
            const ApprovedReplayDigests digests{left.Value(), right.Value()};
            const auto result = CompareFiles(recorded, replayed, nullptr, &digests);
            if (result.HasError()) {
                err << "Approved replay comparison could not be completed.\n";
                return 2;
            }
            const bool diverged = result.Value().has_value();
            out << (diverged ? "approved-replay-v1 diverged\n" : "approved-replay-v1 matched\n");
            return diverged ? 1 : 0;
        }
    }  // namespace

    /** @copydoc CompareHeadlessReplayArtifacts */
    Comparison CompareHeadlessReplayArtifacts(const std::filesystem::path &recorded, const std::filesystem::path &replayed) {
        return CompareFiles(recorded, replayed);
    }

    /** @copydoc RunHeadlessReplayComparison */
    int RunHeadlessReplayComparison(const std::span<char *> arguments, std::ostream &out, std::ostream &err) {
        const bool approved = arguments.size() == 5 && std::string_view{arguments[2]} == "--approved-digests";
        if (arguments.size() != 2 && !approved) {
            err << "Usage: horo-engine --compare-ai-replay <recorded evidence.json> <replayed evidence.json>"
                   " [--approved-digests <recorded sha256> <replayed sha256>]\n";
            return 2;
        }
        try {
            const auto recorded = InputPath(arguments[0]);
            const auto replayed = InputPath(arguments[1]);
            if (approved)
                return CompareApprovedFiles(recorded, replayed, arguments.subspan(3), out, err);
            Json location;
            const auto result = CompareFiles(recorded, replayed, &location);
            if (result.HasError()) {
                err << result.ErrorValue().code.Value() << ": " << result.ErrorValue().message << '\n';
                return 2;
            }
            if (const auto &difference = result.Value()) {
                out << "Divergence at tick " << difference->tick;
                if (difference->boundary) {
                    out << " in " << HeadlessReplayBoundaryNames[static_cast<std::size_t>(*difference->boundary)] << " (recorded "
                        << difference->recorded->generation << '/' << difference->recorded->revision << ", replayed "
                        << difference->replayed->generation << '/' << difference->replayed->revision << ')';
                } else {
                    out << " (one recording has no matching tick)";
                }
                out << '\n';
                if (!location.is_null())
                    out << location.dump() << '\n';
                return 1;
            }
            out << "Replay evidence matches within the recorded coverage.\n";
            return 0;
        } catch (const InvalidEvidence &) {
            err << "Replay evidence paths must be valid UTF-8 filenames.\n";
            return 2;
        } catch (const std::filesystem::filesystem_error &) {
            err << "Replay evidence path could not be opened.\n";
            return 2;
        }
    }

    /** @copydoc RunHeadlessReplayTimeline */
    int RunHeadlessReplayTimeline(const std::span<char *> arguments, std::ostream &out, std::ostream &err) {
        if (arguments.empty() || arguments.size() > 2) {
            err << "Usage: horo-engine --ai-replay-timeline <evidence.json> [max-events]\n";
            return 2;
        }
        auto limit = HeadlessReplayTimeline::DefaultEvents;
        if (arguments.size() == 2) {
            const std::string_view text{arguments[1]};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), limit);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || limit == 0 ||
                limit > HeadlessReplayTimeline::MaximumEvents) {
                err << "Timeline event limit is out of range.\n";
                return 2;
            }
        }
        try {
            HeadlessReplayTimeline timeline{limit};
            Json source;
            const auto admitted = ReadReplay(InputPath(arguments[0]), &source);
            if (admitted.HasError()) {
                err << admitted.ErrorValue().code.Value() << ": could not read replay evidence.\n";
                return 2;
            }
            const auto &frames = admitted.Value();
            for (std::size_t position = 0; position < frames.size(); ++position)
                timeline.Append(SourceFrame(source, position), frames[position].tick, frames[position].agent);
            out << std::move(timeline).Finish().dump() << '\n';
            return out ? 0 : 2;
        } catch (const InvalidEvidence &) {
            err << "Invalid replay evidence or path.\n";
        } catch (const Json::exception &) {
            err << "Invalid replay evidence.\n";
        } catch (const std::filesystem::filesystem_error &) {
            err << "Replay evidence path could not be opened.\n";
        } catch (const std::bad_alloc &) {
            err << "Insufficient storage for the replay timeline.\n";
        }
        return 2;
    }
}  // namespace Horo::Application::Internal
