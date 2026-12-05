#include "ProjectScenePerception.h"

#include "Horo/AI/AIErrors.h"
#include "Horo/AI/PerceptionEventRouting.h"
#include "Horo/AI/PerceptionSpatialBroadphase.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        using Json = nlohmann::json;
        constexpr std::size_t MaximumPolicyBytes = 64U * 1024U;
        constexpr std::size_t MaximumControllers = 128;
        constexpr std::size_t MaximumAncestors = 128;
        using Positions = Result<std::vector<AI::AiScenePerceptionPosition>>;

        /** @brief Engine-owned Gameplay route metadata. These senses do not instantiate native providers. */
        struct GameplayEventDescriptor final {
            AI::SenseTypeId sense;
            AI::StimulusTypeId stimulus;
            const char *senseName;
            const char *stimulusName;
        };

        const std::array GameplayEventDescriptors{
            GameplayEventDescriptor{AI::SenseTypeIds::Damage, AI::StimulusTypeIds::Damage, "Gameplay damage", "Committed Gameplay damage"},
            GameplayEventDescriptor{AI::SenseTypeIds::Touch, AI::StimulusTypeIds::Contact, "Gameplay contact",
                                    "Committed Gameplay contact"},
            GameplayEventDescriptor{AI::SenseTypeIds::Team, AI::StimulusTypeIds::Team, "Gameplay team message",
                                    "Committed Gameplay team message"},
            GameplayEventDescriptor{AI::SenseTypeIds::Hearing, AI::StimulusTypeIds::Sound, "Gameplay hearing", "Committed Gameplay sound"},
        };

        /** @brief Copies native metadata and refuses claims on engine-owned Gameplay event routes. */
        Result<void> AddNativeContract(const AI::PerceptionSenseContract &contract, std::vector<AI::SenseTypeDescriptor> &senses,
                                        std::vector<AI::StimulusTypeDescriptor> &stimuli) {
            if (AI::IsGameplayEventSense(contract.sense.identity) ||
                std::ranges::find(GameplayEventDescriptors, contract.stimulus.identity, &GameplayEventDescriptor::stimulus) !=
                    GameplayEventDescriptors.end())
                return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionDescriptorConflict));
            senses.push_back(contract.sense);
            const auto existing = std::ranges::find(stimuli, contract.stimulus.identity, &AI::StimulusTypeDescriptor::identity);
            if (existing == stimuli.end())
                stimuli.push_back(contract.stimulus);
            else if (*existing != contract.stimulus)
                return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionDescriptorConflict));
            return Result<void>::Success();
        }

        /** @brief Binds one authored listener to its admitted sense and compatible payload. */
        AI::PerceptionListenerDescriptor BindListener(AI::PerceptionListenerTypeId identity, const AI::SenseTypeDescriptor &sense,
                                                       const AI::StimulusTypeDescriptor &stimulus) {
            return {.identity = identity,
                    .origin = sense.origin,
                    .displayName = sense.displayName,
                    .sense = sense.identity,
                    .stimuli = {{stimulus.identity}},
                    .stimulusCount = 1};
        }

        /** @brief Reads a closed, bounded shape with duplicate object keys rejected before insertion. */
        Json ParsePolicy(const std::string &text) {
            std::array<std::set<std::string, std::less<>>, 6> keys;
            const auto callback = [&](const int depth, const Json::parse_event_t event, const Json &value) {
                if (depth < 0 || static_cast<std::size_t>(depth) >= keys.size())
                    throw std::invalid_argument("Perception policy nesting exceeded");
                const auto index = static_cast<std::size_t>(depth);
                if (event == Json::parse_event_t::object_start) {
                    if (index + 1 >= keys.size())
                        throw std::invalid_argument("Perception policy object nesting exceeded");
                    keys[index + 1].clear();
                }
                if (event == Json::parse_event_t::key && !keys[index].insert(value.get<std::string>()).second)
                    throw std::invalid_argument("Duplicate Perception policy key");
                return true;
            };
            return Json::parse(text, callback);
        }

        /** @brief Requires the complete closed wire shape. */
        void RequireFields(const Json &object, std::initializer_list<std::string_view> fields,
                           std::initializer_list<std::string_view> optional = {}) {
            const auto contains = [&](const auto field) {
                return object.contains(field);
            };
            const auto present = static_cast<std::size_t>(std::ranges::count_if(optional, contains));
            if (!object.is_object() || object.size() != fields.size() + present || !std::ranges::all_of(fields, contains))
                throw std::invalid_argument("Incomplete Perception policy object");
        }

        /** @brief Reads only lossless unsigned integer representations. */
        std::uint64_t Unsigned(const Json &value) {
            if (!value.is_number_unsigned() && (!value.is_number_integer() || value.get<std::int64_t>() < 0))
                throw std::invalid_argument("Unsigned Perception value required");
            return value.get<std::uint64_t>();
        }

        /** @brief Reads only lossless signed millimeter coordinates. */
        std::int64_t SignedMillimeters(const Json &value) {
            if (!value.is_number_integer() ||
                (value.is_number_unsigned() && value.get<std::uint64_t>() > static_cast<std::uint64_t>(INT64_MAX)))
                throw std::invalid_argument("Signed Perception coordinate required");
            return value.get<std::int64_t>();
        }

        /** @brief Admits ordered unique stable selectors, independent of policy declaration order. */
        template <typename Id> std::vector<Id> ReadSelectors(const Json &array) {
            if (!array.is_array() || array.size() > AI::AiControllerPerceptionEndpoints::MaximumSenses)
                throw std::invalid_argument("Perception selector capacity exceeded");
            std::vector<Id> values;
            values.reserve(array.size());
            for (const auto &value : array) {
                auto parsed = Id::Create(Unsigned(value));
                if (parsed.HasError())
                    throw std::invalid_argument("Invalid Perception selector");
                values.push_back(parsed.Value());
            }
            std::ranges::sort(values);
            if (std::ranges::adjacent_find(values) != values.end())
                throw std::invalid_argument("Duplicate Perception selector");
            return values;
        }

        /** @brief Parses unique cooked node/listener edges from the same authorized controller. */
        std::vector<AI::DecisionWakePerceptionDependency> ReadDecisionWatches(
            const Json &array, const std::span<const AI::PerceptionListenerTypeId> listeners) {
            if (!array.is_array() || array.empty() || array.size() > AI::DecisionAssetValidationHardLimits::NodesPerAsset)
                throw std::invalid_argument("Invalid reactive Decision dependency count");
            std::vector<AI::DecisionWakePerceptionDependency> watches;
            watches.reserve(array.size());
            for (const auto &entry : array) {
                RequireFields(entry, {"node", "listener"});
                const auto node = AI::DecisionNodeId::Create(Unsigned(entry["node"]));
                const auto listener = AI::PerceptionListenerTypeId::Create(Unsigned(entry["listener"]));
                if (node.HasError() || listener.HasError() || !std::ranges::binary_search(listeners, listener.Value()))
                    throw std::invalid_argument("Reactive Decision dependency requires an admitted controller listener");
                watches.push_back({node.Value(), listener.Value()});
            }
            const auto identity = [](const auto &watch) {
                return std::pair{watch.node, watch.listener};
            };
            std::ranges::sort(watches, {}, identity);
            if (std::ranges::adjacent_find(watches, {}, identity) != watches.end())
                throw std::invalid_argument("Duplicate reactive Decision dependency");
            return watches;
        }

        template <typename Enum, std::size_t Count>
        Enum ReadPerceptionEnum(const Json &value, const std::array<std::string_view, Count> &names) {
            const std::string_view name = value.get_ref<const std::string &>();
            const auto found = std::ranges::find(names, name);
            if (found == names.end())
                throw std::invalid_argument("Unknown Perception filter value");
            return static_cast<Enum>(found - names.begin());
        }

        constexpr std::array<std::string_view, 4> AffiliationNames{"friendly", "neutral", "hostile", "custom"};
        constexpr std::array<std::string_view, 3> TeamFilterNames{"any", "same", "different"};
        constexpr std::array<std::string_view, 3> VisibilityNames{"everyone", "teamOnly", "hidden"};

        AI::PerceptionFilteringPolicy ReadFiltering(const Json &relationships) {
            AI::PerceptionFilteringPolicy filter;
            if (!relationships.is_array() || relationships.size() > filter.relationships.size())
                throw std::invalid_argument("Perception team relationship capacity exceeded");
            for (const auto &row : relationships) {
                RequireFields(row, {"listenerTeam", "sourceTeam", "affiliation", "customId"});
                auto &relationship = filter.relationships[filter.relationshipCount++];
                relationship.listener.value = Unsigned(row["listenerTeam"]);
                relationship.source.value = Unsigned(row["sourceTeam"]);
                relationship.affiliation = {ReadPerceptionEnum<AI::PerceptionAffiliation>(row["affiliation"], AffiliationNames),
                                            {Unsigned(row["customId"])}};
            }
            if (auto valid = AI::ValidatePerceptionFiltering(filter); valid.HasError())
                throw std::invalid_argument("Invalid or duplicate Perception team relationship");
            std::ranges::sort(std::span{filter.relationships}.first(filter.relationshipCount));
            return filter;
        }

        AI::PerceptionListenerFilter ReadListenerFilter(const Json &object) {
            AI::PerceptionListenerFilter filter;
            const auto &affiliations = object["affiliations"];
            const auto &custom = object["customAffiliations"];
            if (!affiliations.is_array() || affiliations.size() >= AffiliationNames.size() || !custom.is_array() ||
                custom.size() > filter.custom.size())
                throw std::invalid_argument("Invalid Perception affiliation allowlist");
            filter.affiliations = 0;
            for (const auto &name : affiliations) {
                const auto affiliation = ReadPerceptionEnum<AI::PerceptionAffiliation>(name, AffiliationNames);
                const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(affiliation));
                if (affiliation == AI::PerceptionAffiliation::Custom || (filter.affiliations & bit) != 0)
                    throw std::invalid_argument("Use exact custom affiliation IDs and unique built-in affiliations");
                filter.affiliations |= bit;
            }
            filter.teams = ReadPerceptionEnum<AI::PerceptionTeamFilter>(object["teamFilter"], TeamFilterNames);
            for (const auto &id : custom)
                filter.custom[filter.customCount++].value = Unsigned(id);
            std::ranges::sort(std::span{filter.custom}.first(filter.customCount));
            return filter;
        }

        /** @brief Resolves the stable keys of one explicit typed collection projection. */
        AI::PerceptionBlackboardProjection ReadBlackboardProjection(const Json &object) {
            RequireFields(object, {"sources", "positions"});
            const auto sources = AI::BlackboardKeyId::Create(Unsigned(object["sources"]));
            const auto positions = AI::BlackboardKeyId::Create(Unsigned(object["positions"]));
            if (sources.HasError() || positions.HasError() || sources.Value() == positions.Value())
                throw std::invalid_argument("Perception projection requires distinct Blackboard identities");
            return {sources.Value(), positions.Value()};
        }

        /** @brief Projects inert durable controller fields without choosing any runtime implementation. */
        ProjectPerceptionControllerSelection ReadController(const Json &object, const std::uint64_t schema) {
            if (schema == 3)
                RequireFields(object, {"controller", "listeners", "sources", "layers", "mask", "filter"},
                              {"decisionWatches", "blackboardProjection"});
            else if (schema == 2)
                RequireFields(object, {"controller", "listeners", "sources", "layers", "mask"},
                              {"decisionWatches", "blackboardProjection"});
            else
                RequireFields(object, {"controller", "listeners", "sources", "layers", "mask"});
            auto controller = AI::ControllerTypeId::Create(Unsigned(object["controller"]));
            if (controller.HasError())
                throw std::invalid_argument("Invalid controller identity");
            ProjectPerceptionControllerSelection result{.controller = controller.Value(),
                                                        .listeners = ReadSelectors<AI::PerceptionListenerTypeId>(object["listeners"]),
                                                        .sources = ReadSelectors<AI::SenseTypeId>(object["sources"]),
                                                        .participant = {.layers = Unsigned(object["layers"]),
                                                                        .mask = Unsigned(object["mask"])}};
            if (schema == 3) {
                const auto &filter = object["filter"];
                RequireFields(filter, {"team", "visibility", "affiliations", "teamFilter", "customAffiliations"});
                result.participant.team.value = Unsigned(filter["team"]);
                result.participant.visibility = ReadPerceptionEnum<AI::PerceptionGameplayVisibility>(filter["visibility"], VisibilityNames);
                result.listenerFilter = ReadListenerFilter(filter);
            }
            if (auto valid = AI::ValidatePerceptionParticipant(result.participant, result.listenerFilter); valid.HasError())
                throw std::invalid_argument("Invalid Perception controller filters");
            if (result.listeners.empty() && result.sources.empty())
                throw std::invalid_argument("Controller requires a listener or source");
            if (object.contains("decisionWatches"))
                result.decisionWatches = ReadDecisionWatches(object["decisionWatches"], result.listeners);
            if (object.contains("blackboardProjection"))
                result.blackboardProjection = ReadBlackboardProjection(object["blackboardProjection"]);
            return result;
        }

        /** @brief Validates explicit native listeners and a bounded native execution window. */
        ProjectNativePerceptionPolicy ReadNative(const Json &object) {
            RequireFields(object, {"listeners", "radiusMillimeters", "visibleLayers", "workUnitsPerTick"}, {"scheduling"});
            const auto &listeners = object["listeners"];
            const auto radius = Unsigned(object["radiusMillimeters"]);
            const auto layers = Unsigned(object["visibleLayers"]);
            const auto units = Unsigned(object["workUnitsPerTick"]);
            if (!listeners.is_array() || listeners.empty() ||
                listeners.size() > AI::PerceptionDescriptorRegistryHardLimits::ListenerTypes ||
                radius > AI::PerceptionSpatialLimits::RadiusMillimeters || layers == 0 || units == 0 ||
                units > AI::AiTaskSchedulerSettings::HardWorkUnits)
                throw std::invalid_argument("Native Perception execution policy exceeds its bounds");
            ProjectNativePerceptionPolicy policy{{}, radius, layers, static_cast<std::size_t>(units)};
            if (object.contains("scheduling")) {
                if (object["scheduling"] != "rotateUnderBudget")
                    throw std::invalid_argument("Unknown native Perception scheduling policy");
                policy.scheduling = AI::AiScenePerceptionScheduling::RotateUnderBudget;
            }
            policy.listeners.reserve(listeners.size());
            for (const auto &entry : listeners) {
                RequireFields(entry, {"id", "sense"});
                const auto listener = AI::PerceptionListenerTypeId::Create(Unsigned(entry["id"]));
                const auto sense = AI::SenseTypeId::Create(Unsigned(entry["sense"]));
                if (listener.HasError() || sense.HasError())
                    throw std::invalid_argument("Invalid native Perception listener identity");
                policy.listeners.push_back({listener.Value(), sense.Value()});
            }
            constexpr auto key = &ProjectPerceptionListenerSelection::listener;
            std::ranges::sort(policy.listeners, {}, key);
            if (std::ranges::adjacent_find(policy.listeners, {}, key) != policy.listeners.end())
                throw std::invalid_argument("Duplicate native Perception listener");
            return policy;
        }

        /** @brief Quantizes canonical local meters once and checks exact signed addition to the authored origin. */
        Result<Math::WorldCoordinate64> GlobalPosition(const Math::WorldCoordinate64 origin, const Math::Vec3 local) {
            using Output = Result<Math::WorldCoordinate64>;
            const auto anchors = origin.Millimeters();
            const std::array meters{local.x, local.y, local.z};
            std::array<std::int64_t, 3> millimeters{};
            constexpr auto limit = static_cast<double>(std::uint64_t{1} << 63);
            for (std::size_t axis = 0; axis < meters.size(); ++axis) {
                const auto rounded = std::round(static_cast<double>(meters[axis]) * 1000.0);
                if (!std::isfinite(rounded) || rounded < -limit || rounded >= limit)
                    return Output::Failure(MakeError(Math::WorldCoordinateErrors::CoordinateOutOfRange));
                const auto offset = static_cast<std::int64_t>(rounded);
                if ((offset > 0 && anchors[axis] > INT64_MAX - offset) || (offset < 0 && anchors[axis] < INT64_MIN - offset))
                    return Output::Failure(MakeError(Math::WorldCoordinateErrors::CoordinateOutOfRange));
                millimeters[axis] = anchors[axis] + offset;
            }
            return Output::Success(Math::WorldCoordinate64::FromMillimeters(millimeters[0], millimeters[1], millimeters[2]));
        }

        /** @brief Composes the exact available hierarchy from live and prospective generation-fenced views. */
        Result<Math::WorldCoordinate64> CapturePosition(Math::WorldCoordinate64 origin, const Runtime::RuntimeSceneView &scene,
                                                        Runtime::RuntimeEntityView entity,
                                                        const Runtime::SceneStructuralHierarchyView *hierarchy = nullptr) {
            using Output = Result<Math::WorldCoordinate64>;
            auto matrix = Math::Mat4::Identity();
            for (std::size_t depth = 0; depth < MaximumAncestors; ++depth) {
                if (entity.entity.runtime != scene.RuntimeId() || !entity.localTransform)
                    return Output::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing));
                const auto transform = entity.localTransform->TryToMatrix();
                if (transform.HasError())
                    return Output::Failure(transform.ErrorValue());
                matrix = Math::Multiply(transform.Value(), matrix);
                if (!entity.parent) {
                    const auto point = Math::TryTransformPoint(matrix, {});
                    if (point.HasError())
                        return Output::Failure(point.ErrorValue());
                    return GlobalPosition(origin, point.Value());
                }
                if (hierarchy) {
                    const auto parent = hierarchy->Find(*entity.parent);
                    if (!parent)
                        return Output::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing));
                    entity = *parent;
                    continue;
                }
                const auto live = scene.Get(*entity.parent);
                if (live.HasError())
                    return Output::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing,
                                                     "Perception cannot capture a detached ancestor outside its admitted views."));
                entity = live.Value();
            }
            return Output::Failure(MakeError(AI::AIErrors::PerceptionSpatialLimitExceeded));
        }

        /** @brief Tests association with this exact definition and an explicitly selected endpoint controller. */
        bool Selects(const ProjectScenePerceptionPolicy &policy, const Runtime::RuntimeEntityView &entity) {
            if (!entity.components || !entity.components->aiController || !entity.components->aiController->enabled ||
                !entity.components->aiAgent || !entity.components->aiAgent->enabled)
                return false;
            return std::ranges::binary_search(policy.controllers, entity.components->aiController->controller, {},
                                              &ProjectPerceptionControllerSelection::controller);
        }

        /** @brief Rejects stale revisions and unimplemented placement evidence before reading transforms. */
        bool OwnsDefinition(const ProjectScenePerceptionPolicy &policy, const Runtime::RuntimeSceneView &scene,
                            const std::optional<ProjectPerceptionSceneProjection> &projection) {
            const auto expected = projection.value_or(ProjectPerceptionSceneProjection{policy.definition, policy.revision});
            return scene.IsCurrent() && scene.DefinitionId() == expected.definition && scene.DefinitionRevision() == expected.revision;
        }
    }  // namespace

    /** @copydoc CaptureProjectScenePerception */
    Result<std::shared_ptr<const ProjectScenePerceptionPolicy>> CaptureProjectScenePerception(
        const Platform::IProjectReadFiles &files, const Platform::ProjectReadContext &context, const std::string_view path,
        const Assets::AssetId asset, const Runtime::RuntimeSceneDefinition &definition, const std::size_t workUnitsLimit) {
        using Output = Result<std::shared_ptr<const ProjectScenePerceptionPolicy>>;
        if (!asset.IsValid())
            return Output::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing, "Select an exact committed Scene for Perception."));
        const auto read = files.SourceText(path, context, {.maximumFileBytes = MaximumPolicyBytes});
        if (read.HasError())
            return Output::Failure(read.ErrorValue());
        try {
            const auto root = ParsePolicy(*read.Value().text);
            const auto schema = root.is_object() && root.contains("schema") ? Unsigned(root["schema"]) : 0;
            if (schema == 1)
                RequireFields(root, {"schema", "sceneAsset", "sceneRevision", "worldOriginMillimeters", "controllers"});
            else if (schema == 2)
                RequireFields(root, {"schema", "sceneAsset", "sceneRevision", "worldOriginMillimeters", "controllers", "native"});
            else if (schema == 3)
                RequireFields(root, {"schema", "sceneAsset", "sceneRevision", "worldOriginMillimeters", "controllers", "native",
                                     "relationships"});
            else
                throw std::invalid_argument("Unsupported Perception policy schema");
            if (!root["sceneAsset"].is_string())
                throw std::invalid_argument("Perception policy requires a Scene AssetId");
            const auto selected = Assets::AssetId::Parse(root["sceneAsset"].get<std::string>());
            if (!selected.HasValue())
                return Output::Failure(selected.ErrorValue());
            if (selected.Value() != asset || Unsigned(root["sceneRevision"]) != definition.Revision().value)
                return Output::Failure(
                    MakeError(AI::AIErrors::PerceptionSpatialStale, "Perception policy targets a different Scene revision."));
            const auto &origin = root["worldOriginMillimeters"];
            const auto &controllers = root["controllers"];
            if (!origin.is_array() || origin.size() != 3 || !controllers.is_array() || controllers.empty() ||
                controllers.size() > MaximumControllers)
                throw std::invalid_argument("Incomplete Perception origin or controller inventory");
            ProjectScenePerceptionPolicy policy{asset,
                                                definition.Id(),
                                                definition.Revision(),
                                                Math::WorldCoordinate64::FromMillimeters(SignedMillimeters(origin[0]),
                                                                                         SignedMillimeters(origin[1]),
                                                                                         SignedMillimeters(origin[2])),
                                                {}};
            policy.controllers.reserve(controllers.size());
            for (const auto &controller : controllers)
                policy.controllers.push_back(ReadController(controller, schema));
            constexpr auto key = &ProjectPerceptionControllerSelection::controller;
            std::ranges::sort(policy.controllers, {}, key);
            if (std::ranges::adjacent_find(policy.controllers, {}, key) != policy.controllers.end())
                throw std::invalid_argument("Duplicate Perception controller");
            if (schema >= 2) {
                policy.native = ReadNative(root["native"]);
                if (policy.native->workUnitsPerTick > workUnitsLimit)
                    return Output::Failure(
                        MakeError(AI::AIErrors::SchedulerPolicyInvalid, "Scene Perception budget exceeds the project AI limit."));
            }
            if (schema == 3)
                policy.filtering = ReadFiltering(root["relationships"]);
            return Output::Success(std::make_shared<const ProjectScenePerceptionPolicy>(std::move(policy)));
        } catch (const Json::exception &) {
            return Output::Failure(MakeError(AI::AIErrors::PerceptionDescriptorInvalid, "Malformed project Perception policy."));
        } catch (const std::invalid_argument &error) {
            return Output::Failure(MakeError(AI::AIErrors::PerceptionDescriptorInvalid, error.what()));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
        }
    }

    /** @copydoc SelectsReactiveDecisions */
    bool SelectsReactiveDecisions(const ProjectScenePerceptionPolicy &policy) noexcept {
        return std::ranges::any_of(policy.controllers, [](const auto &controller) {
            return !controller.decisionWatches.empty();
        });
    }

    /** @copydoc FreezeProjectNativePerceptionRegistry */
    Result<std::shared_ptr<const AI::PerceptionDescriptorRegistry>> FreezeProjectNativePerceptionRegistry(
        const ProjectNativePerceptionPolicy &policy, const std::span<const AI::PerceptionSenseContract> contracts) {
        using Output = Result<std::shared_ptr<const AI::PerceptionDescriptorRegistry>>;
        try {
            std::vector<AI::SenseTypeDescriptor> senses;
            std::vector<AI::StimulusTypeDescriptor> stimuli;
            std::vector<AI::PerceptionListenerDescriptor> listeners;
            senses.reserve(contracts.size() + GameplayEventDescriptors.size());
            stimuli.reserve(contracts.size() + GameplayEventDescriptors.size());
            listeners.reserve(policy.listeners.size());
            for (const auto &contract : contracts) {
                if (auto added = AddNativeContract(contract, senses, stimuli); added.HasError())
                    return Output::Failure(std::move(added).ErrorValue());
            }
            const AI::PerceptionDescriptorOrigin origin{.provider = AI::PerceptionProviderId::Create(1).Value()};
            for (const auto &event : GameplayEventDescriptors) {
                if (std::ranges::find(policy.listeners, event.sense, &ProjectPerceptionListenerSelection::sense) == policy.listeners.end())
                    continue;
                senses.push_back({event.sense, origin, event.senseName, {}});
                stimuli.push_back({event.stimulus, origin, event.stimulusName, 1, {}});
            }
            for (const auto &listener : policy.listeners) {
                const auto event = std::ranges::find(GameplayEventDescriptors, listener.sense, &GameplayEventDescriptor::sense);
                if (event != GameplayEventDescriptors.end()) {
                    const auto sense = std::ranges::find(senses, event->sense, &AI::SenseTypeDescriptor::identity);
                    const auto stimulus = std::ranges::find(stimuli, event->stimulus, &AI::StimulusTypeDescriptor::identity);
                    listeners.push_back(BindListener(listener.listener, *sense, *stimulus));
                    continue;
                }
                const auto owner = std::ranges::find(contracts, listener.sense, [](const auto &item) {
                    return item.sense.identity;
                });
                if (owner == contracts.end())
                    return Output::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing,
                                                     "The selected native module did not declare a requested Perception sense."));
                listeners.push_back(BindListener(listener.listener, owner->sense, owner->stimulus));
            }
            auto captured = AI::PerceptionDescriptorRegistry::Capture({senses, stimuli, listeners}, policy.capabilities);
            if (captured.HasError())
                return Output::Failure(captured.ErrorValue());
            return Output::Success(std::make_shared<const AI::PerceptionDescriptorRegistry>(std::move(captured).Value()));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
        }
    }

    /** @copydoc BindProjectPerceptionEndpoints */
    Result<std::vector<AI::AiControllerDescriptor>> BindProjectPerceptionEndpoints(
        const ProjectScenePerceptionPolicy &policy, std::shared_ptr<const AI::PerceptionDescriptorRegistry> registry,
        const std::span<const AI::AiControllerDescriptor> catalog) {
        using Output = Result<std::vector<AI::AiControllerDescriptor>>;
        if (!registry)
            return Output::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing));
        try {
            std::vector<AI::AiControllerDescriptor> bound{catalog.begin(), catalog.end()};
            for (const auto &selection : policy.controllers) {
                const auto chosen = std::ranges::find(bound, selection.controller, &AI::AiControllerDescriptor::controller);
                if (chosen == bound.end())
                    return Output::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing, "Selected AI controller is unavailable."));
                if (chosen->perceptionEndpoints || std::ranges::find(std::next(chosen), bound.end(), selection.controller,
                                                                     &AI::AiControllerDescriptor::controller) != bound.end())
                    return Output::Failure(MakeError(AI::AIErrors::PerceptionDescriptorConflict));
                chosen->perceptionEndpoints = std::make_shared<const AI::AiControllerPerceptionEndpoints>(
                    AI::AiControllerPerceptionEndpoints{.registry = registry,
                                                        .listeners = selection.listeners,
                                                        .sources = selection.sources,
                                                        .participant = selection.participant,
                                                        .listenerFilter = selection.listenerFilter,
                                                        .decisionWatches = selection.decisionWatches,
                                                        .blackboardProjection = selection.blackboardProjection});
                if (const auto valid = AI::ValidateAiControllerDescriptor(*chosen); valid.HasError())
                    return Output::Failure(valid.ErrorValue());
            }
            return Output::Success(std::move(bound));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
        }
    }

    /** @copydoc CaptureProjectSceneWorldPosition */
    Result<Math::WorldCoordinate64> CaptureProjectSceneWorldPosition(const Runtime::RuntimeSceneView &scene, Runtime::EntityRef entity,
                                                                     Math::WorldCoordinate64 origin) {
        const auto live = scene.Get(entity);
        if (live.HasError())
            return Result<Math::WorldCoordinate64>::Failure(live.ErrorValue());
        return CapturePosition(origin, scene, live.Value());
    }

    /** @copydoc MakeProjectPerceptionPositionSources */
    ProjectPerceptionPositionSources MakeProjectPerceptionPositionSources(std::shared_ptr<const ProjectScenePerceptionPolicy> policy,
                                                                          std::optional<ProjectPerceptionSceneProjection> projection) {
        return {[policy, projection](const Runtime::RuntimeSceneView &scene) {
            if (!policy || !OwnsDefinition(*policy, scene, projection))
                return Positions::Failure(MakeError(AI::AIErrors::PerceptionSpatialStale));
            std::vector<AI::AiScenePerceptionPosition> result;
            for (std::size_t index = 0; index < scene.SlotCount(); ++index) {
                const auto entity = scene.EntityAt(index);
                if (!entity || !Selects(*policy, *entity))
                    continue;
                constexpr auto maximumEndpoints = AI::PerceptionSpatialLimits::Listeners + AI::PerceptionSpatialLimits::Sources;
                if (result.size() == maximumEndpoints)
                    return Positions::Failure(MakeError(AI::AIErrors::PerceptionSpatialLimitExceeded));
                const auto position = CapturePosition(policy->origin, scene, *entity);
                if (position.HasError())
                    return Positions::Failure(position.ErrorValue());
                result.push_back({entity->entity, position.Value()});
            }
            return Positions::Success(std::move(result));
        }, [policy, projection](const Runtime::RuntimeSceneView &scene, std::span<const Runtime::RuntimeEntityView> prospective,
                                const Runtime::SceneStructuralHierarchyView &hierarchy) {
            if (!policy || !OwnsDefinition(*policy, scene, projection))
                return Positions::Failure(MakeError(AI::AIErrors::PerceptionSpatialStale));
            std::vector<AI::AiScenePerceptionPosition> result;
            result.reserve(prospective.size());
            for (const auto &entity : prospective) {
                if (!Selects(*policy, entity))
                    return Positions::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing));
                const auto position = CapturePosition(policy->origin, scene, entity, &hierarchy);
                if (position.HasError())
                    return Positions::Failure(position.ErrorValue());
                result.push_back({entity.entity, position.Value()});
            }
            return Positions::Success(std::move(result));
        }};
    }
}  // namespace Horo::Application::Internal
