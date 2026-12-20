#include "Horo/Assets/AssetArchive.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Ui/UiAssetLoading.h"
#include "Horo/Runtime/Ui/UiDocumentSerialization.h"

#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace Horo::Runtime::Ui {
    namespace {
        Assets::AssetId Asset(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Assets::AssetId::FromBytes(bytes);
        }

        Assets::AssetTypeId Type(const std::string_view value) {
            return Assets::AssetTypeId::Parse(value).Value();
        }

        AssetCookTargetId Target() {
            return AssetCookTargetId::Parse("linux-x64").Value();
        }

        template <typename Id> Id UiId(const std::uint8_t marker) {
            SerializedUiId bytes{};
            bytes.back() = marker;
            return Id::Create(bytes).Value();
        }

        UiDocumentRevision Revision(const std::uint64_t value) {
            return UiDocumentRevision::Create(value).Value();
        }

        UiDocument MakeDocument(const Assets::AssetId dependency, const bool required = true,
                                const UiCanvasPresentationPolicy presentation = {}) {
            UiDocumentBuilder builder{UiId<UiDocumentId>(1), Revision(3)};
            REQUIRE(builder.AddCanvas({.id = UiId<UiCanvasId>(2), .rootElement = UiId<UiElementId>(3), .presentation = presentation})
                        .HasValue());
            REQUIRE(builder.RequireAsset({dependency, Type("core.texture"), required}).HasValue());
            return std::move(builder).Build().Value();
        }

        Assets::AssetRecord Record(const Assets::AssetId id, const Assets::AssetTypeId type) {
            const std::string stem = id.ToString();
            return {id, type, ProjectPath::Parse("assets/" + stem + ".horoasset").Value(),
                    ProjectPath::Parse("assets/" + stem + ".horoasset.horo").Value()};
        }

        std::vector<std::uint8_t> Artifact(const Assets::AssetId id, const Assets::AssetTypeId type, std::vector<std::uint8_t> payload) {
            Assets::AssetCookArtifact artifact;
            artifact.id = id;
            artifact.type = type;
            artifact.target = Target();
            artifact.payloadDigest = ComputeSha256(std::as_bytes(std::span{payload}));
            artifact.payload = std::move(payload);
            return Assets::EncodeCookedArtifact(artifact).Value();
        }

        UiRuntimeAssetLoadRequest Request(const Assets::AssetId root, const Assets::AssetTypeId rootType) {
            return {.canvas = {root, UiId<UiDocumentId>(1), UiId<UiCanvasId>(2), Revision(1)},
                    .expectedAssetType = rootType,
                    .target = Target()};
        }

        class BlockingProvider final : public Assets::IAssetProvider {
        public:
            explicit BlockingProvider(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {}

            Result<bool> Exists(Assets::AssetId, const CancellationToken &cancellation) const override {
                if (cancellation.IsCancellationRequested())
                    return Result<bool>::Failure(MakeError(UiErrors::AssetLoadCancelled));
                return Result<bool>::Success(true);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &cancellation) const override {
                if (blocked.IsValid() && blocked != id)
                    return Result<std::vector<std::uint8_t>>::Success(bytes_);
                entered.store(true, std::memory_order_release);
                while (!release.load(std::memory_order_acquire) && (holdUntilReleased || !cancellation.IsCancellationRequested()))
                    std::this_thread::yield();
                if (cancellation.IsCancellationRequested())
                    return Result<std::vector<std::uint8_t>>::Failure(MakeError(UiErrors::AssetLoadCancelled));
                return Result<std::vector<std::uint8_t>>::Success(bytes_);
            }

            Assets::AssetId blocked{};
            bool holdUntilReleased{};
            mutable std::atomic<bool> entered{};
            mutable std::atomic<bool> release{};

        private:
            std::vector<std::uint8_t> bytes_;
        };

        /** @brief Uses the same manifest across locales so only the binding distinguishes cooked revisions. */
        UiDocument LocalizedDocument(const std::string_view locale) {
            UiDocumentBuilder builder{UiId<UiDocumentId>(1), Revision(3)};
            REQUIRE(builder.AddCanvas({.id = UiId<UiCanvasId>(2), .rootElement = UiId<UiElementId>(3)}).HasValue());
            auto reference = UiLocalizedAssetReference::Create(Type("core.texture"), UiLocalizedAssetFallbackPolicy::UseNeutral,
                                                               {{UiLocaleTag::Parse(locale).Value(), Asset(7)}}, Asset(8));
            REQUIRE(reference.HasValue());
            REQUIRE(builder.AddLocalizedAsset(std::move(reference).Value()).HasValue());
            return std::move(builder).Build().Value();
        }

        TEST_CASE("Cooked UI distinguishes locale mappings with the same dependency closure", "[runtime_ui][cook][localization]") {
            const auto french = CookedUiDocument::Cook(LocalizedDocument("fr")).Value();
            const auto german = CookedUiDocument::Cook(LocalizedDocument("de")).Value();
            REQUIRE(std::ranges::equal(french.Dependencies(), german.Dependencies()));
            CHECK_FALSE(std::ranges::equal(french.Payload(), german.Payload()));
        }

        TEST_CASE("Localized cook preserves typed variants and accepts legacy neutral documents", "[runtime_ui][cook][localization]") {
            const auto legacy = CookedUiDocument::Cook(MakeDocument(Asset(7))).Value();
            CHECK(legacy.Payload()[8] == 4);
            CHECK(CookedUiDocument::Decode(legacy.Payload()).Value().LocalizedAssets().empty());

            const auto source = LocalizedDocument("fr");
            const auto cooked = CookedUiDocument::Cook(source).Value();
            REQUIRE(cooked.Payload()[8] == CurrentCookedUiDocumentFormatVersion);
            REQUIRE(cooked.LocalizedAssets().size() == 1);
            const auto decoded = CookedUiDocument::Decode(cooked.Payload());
            REQUIRE(decoded.HasValue());
            REQUIRE(decoded.Value().LocalizedAssets().size() == 1);
            const auto &binding = decoded.Value().LocalizedAssets().front();
            CHECK(binding.ExpectedType() == Type("core.texture"));
            CHECK(binding.FallbackPolicy() == UiLocalizedAssetFallbackPolicy::UseNeutral);
            CHECK(binding.NeutralAsset() == Asset(8));
            CHECK(std::ranges::equal(binding.Variants(), source.LocalizedAssets().front().Variants()));
            CHECK(std::ranges::equal(decoded.Value().Dependencies(), source.Dependencies()));
            UiDocumentCookLimits limits;
            limits.maximumPayloadBytes = cooked.Payload().size() - 1;
            CHECK(CookedUiDocument::Cook(source, limits).HasError());
            CHECK(CookedUiDocument::Decode(cooked.Payload(), limits).HasError());
        }

        TEST_CASE("Cooked UI rejects malformed locale evidence and manifest drift", "[runtime_ui][cook][localization]") {
            const auto cooked = CookedUiDocument::Cook(LocalizedDocument("fr")).Value();
            const auto payload = cooked.Payload();
            const std::string_view bytes{reinterpret_cast<const char *>(payload.data()), payload.size()};
            const auto record = bytes.find(R"({"expectedType")");
            REQUIRE(record != std::string_view::npos);
            REQUIRE(record >= 8);
            for (std::size_t end = record - 8; end < payload.size(); ++end)
                CHECK(CookedUiDocument::Decode(payload.first(end)).HasError());
            auto changed = std::vector<std::uint8_t>{payload.begin(), payload.end()};
            SECTION("noncanonical locale") {
                const auto locale = bytes.find("fr", record);
                REQUIRE(locale != std::string_view::npos);
                changed[locale] = 'F';
            }
            SECTION("undeclared variant") {
                const auto id = Asset(7).ToString();
                const auto variant = bytes.find(id, record);
                REQUIRE(variant != std::string_view::npos);
                changed[variant + id.size() - 1] = '9';
            }
            SECTION("neutral dependency weakened") {
                const auto type = bytes.rfind("core.texture", record);
                REQUIRE(type != std::string_view::npos);
                const auto required = type + std::string_view{"core.texture"}.size();
                REQUIRE(changed[required] == 1);
                changed[required] = 0;
            }
            SECTION("excessive binding count") {
                changed[record - 5] = 1;
            }
            SECTION("trailing bytes") {
                changed.push_back(0);
            }
            const auto rejected = CookedUiDocument::Decode(changed);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == UiErrors::CookedPayloadMalformed.code.Value());
        }

        TEST_CASE("Locale variants require an owning payload lease before publication", "[runtime_ui][asset_loading][localization]") {
            using Payload = std::vector<std::uint8_t>;
            using Lease = std::shared_ptr<const Payload>;
            const auto create = [](const Lease &variant) {
                auto cooked = CookedUiDocument::Cook(LocalizedDocument("fr")).Value();
                std::vector<UiRuntimeAsset> assets;
                for (const auto &dependency : cooked.Dependencies())
                    assets.push_back({dependency, dependency.asset == Asset(7) ? variant : std::make_shared<const Payload>(1, 8)});
                return UiRuntimeInstance::Create(std::move(cooked), {UiOwnershipGeneration::Create(1).Value(), 1, 1}, std::move(assets));
            };
            const Payload bytes{7};
            const auto rejected = create(Lease{Lease{}, &bytes});
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == UiErrors::DependencyInvalid.code.Value());

            const auto prepared = create(std::make_shared<const Payload>(bytes));
            REQUIRE(prepared.HasValue());
            const auto french = UiLocaleFallbackChain::Create({UiLocaleTag::Parse("fr").Value()}).Value();
            std::array<std::optional<Assets::AssetId>, 1> selection{};
            REQUIRE(ResolveUiLocalizedAssets(prepared.Value(), french, selection).HasValue());
            CHECK(selection.front() == Asset(7));
        }

        TEST_CASE("Moving a localized instance transfers exclusive admission and its asset leases",
                  "[runtime_ui][asset_loading][localization][lifecycle]") {
            using Payload = std::vector<std::uint8_t>;
            const auto create = [](std::uint32_t slot) {
                auto document = CookedUiDocument::Cook(LocalizedDocument("fr")).Value();
                std::vector<UiRuntimeAsset> assets;
                for (const auto &dependency : document.Dependencies())
                    assets.push_back({dependency, std::make_shared<const Payload>(1, 42)});
                return UiRuntimeInstance::Create(std::move(document), {UiOwnershipGeneration::Create(1).Value(), slot, 1},
                                                 std::move(assets))
                    .Value();
            };
            const auto chain = UiLocaleFallbackChain::Create({UiLocaleTag::Parse("fr").Value()}).Value();
            const auto checkStopped = [&](UiRuntimeInstance &source) {
                CHECK(source.State() == UiRuntimeInstanceState::Stopped);
                CHECK_FALSE(source.InstanceId().IsValid());
                CHECK(source.ResolvedAssets().empty());
                CHECK(source.Payload().empty());
                CHECK(source.Activate().HasError());
                const auto rejected = ResolveUiLocalizedAssets(source, chain, {});
                REQUIRE(rejected.HasError());
                CHECK(rejected.ErrorValue().code.Value() == UiErrors::InstanceStateInvalid.code.Value());
                source.Shutdown();
            };
            auto original = create(1);
            const auto identity = original.InstanceId();
            const std::weak_ptr<const Payload> retained = original.FindAsset(Asset(7))->payload;
            auto prepared = std::move(original);
            checkStopped(original);
            REQUIRE(prepared.Activate().HasValue());
            auto active = create(2);
            const std::weak_ptr<const Payload> displaced = active.FindAsset(Asset(7))->payload;
            active = std::move(prepared);
            checkStopped(prepared);
            CHECK(displaced.expired());
            CHECK_FALSE(retained.expired());
            CHECK(active.InstanceId() == identity);
            CHECK(active.State() == UiRuntimeInstanceState::Active);
            std::array<std::optional<Assets::AssetId>, 1> selection{};
            REQUIRE(ResolveUiLocalizedAssets(active, chain, selection).HasValue());
            CHECK(selection.front() == Asset(7));
            active.Shutdown();
            CHECK(retained.expired());
        }

        TEST_CASE("Locale switches publish only complete sets of resident assets", "[runtime_ui][asset_loading][localization]") {
            UiDocumentBuilder builder{UiId<UiDocumentId>(1), Revision(3)};
            REQUIRE(builder.AddCanvas({UiId<UiCanvasId>(2), UiId<UiElementId>(3)}).HasValue());
            const auto type = Type("core.texture");
            const auto fr = UiLocaleTag::Parse("fr").Value();
            const auto ca = UiLocaleTag::Parse("fr-CA").Value();
            const auto de = UiLocaleTag::Parse("de").Value();
            using enum UiLocalizedAssetFallbackPolicy;
            REQUIRE(builder
                        .AddLocalizedAsset(
                            UiLocalizedAssetReference::Create(type, UseNeutral, {{ca, Asset(6)}, {fr, Asset(7)}}, Asset(8)).Value())
                        .HasValue());
            REQUIRE(builder.AddLocalizedAsset(UiLocalizedAssetReference::Create(type, Omit, {{ca, Asset(6)}}).Value()).HasValue());
            REQUIRE(builder.AddLocalizedAsset(UiLocalizedAssetReference::Create(type, Required, {{fr, Asset(9)}}).Value()).HasValue());

            auto cooked = CookedUiDocument::Cook(std::move(builder).Build().Value()).Value();
            std::vector<UiRuntimeAsset> assets;
            for (const auto &dependency : cooked.Dependencies())
                if (dependency.asset != Asset(6))
                    assets.push_back({dependency, std::make_shared<const std::vector<std::uint8_t>>(1, 42)});
            auto created =
                UiRuntimeInstance::Create(std::move(cooked), {UiOwnershipGeneration::Create(1).Value(), 1, 1}, std::move(assets));
            REQUIRE(created.HasValue());
            auto instance = std::move(created).Value();
            std::array<std::optional<Assets::AssetId>, 3> slots{Asset(1), Asset(2), Asset(3)};
            const auto first = UiLocaleFallbackChain::Create({ca, fr}).Value();
            REQUIRE(ResolveUiLocalizedAssets(instance, first, slots).HasValue());
            CHECK(slots[0] == Asset(7));
            CHECK_FALSE(slots[1].has_value());
            CHECK(slots[2] == Asset(9));
            REQUIRE(instance.Activate().HasValue());
            const auto saved = slots;
            const auto second = UiLocaleFallbackChain::Create({de}).Value();
            const auto failed = ResolveUiLocalizedAssets(instance, second, slots);
            REQUIRE(failed.HasError());
            CHECK(failed.ErrorValue().code.Value() == UiErrors::LocalizedAssetUnavailable.code.Value());
            CHECK(slots == saved);
            CHECK(ResolveUiLocalizedAssets(instance, second, std::span{slots}.first(2)).HasError());
            CHECK(slots == saved);
            REQUIRE(instance.BeginRetirement().HasValue());
            CHECK(ResolveUiLocalizedAssets(instance, first, slots).HasError());
            instance.Shutdown();
            CHECK(ResolveUiLocalizedAssets(instance, first, slots).HasError());
            CHECK(slots == saved);
        }

        TEST_CASE("Runtime UI cooking is deterministic and decodes immutable runtime data", "[runtime_ui][cook]") {
            const UiDocument source = MakeDocument(Asset(7), true, {UiSafeAreaMode::Inset, {3, 2}, {5, 4}, UiPixelSnapMode::Edges});
            const auto first = CookedUiDocument::Cook(source);
            const auto second = CookedUiDocument::Cook(source);
            REQUIRE(first.HasValue());
            REQUIRE(second.HasValue());
            REQUIRE(std::ranges::equal(first.Value().Payload(), second.Value().Payload()));
            const auto decoded = CookedUiDocument::Decode(first.Value().Payload());
            REQUIRE(decoded.HasValue());
            REQUIRE(decoded.Value().Id() == source.Id());
            REQUIRE(decoded.Value().SourceRevision() == source.Revision());
            REQUIRE(std::ranges::equal(decoded.Value().Canvases(), source.Canvases()));
            REQUIRE(std::ranges::equal(decoded.Value().Dependencies(), source.Dependencies()));

            auto malformed = std::vector<std::uint8_t>{first.Value().Payload().begin(), first.Value().Payload().end()};
            malformed.front() ^= 0x01U;
            const auto malformedResult = CookedUiDocument::Decode(malformed);
            REQUIRE(malformedResult.HasError());
            REQUIRE(malformedResult.ErrorValue().code.Value() == UiErrors::CookedPayloadMalformed.code.Value());
        }

        TEST_CASE("Cooked UI mutation sweep stays within the declared decoder limits", "[runtime_ui][cook][fuzz]") {
            const auto cooked = CookedUiDocument::Cook(MakeDocument(Asset(7))).Value();
            const auto payload = cooked.Payload();
            UiDocumentCookLimits limits;
            limits.maximumPayloadBytes = payload.size();
            limits.maximumCanvases = cooked.Canvases().size();
            limits.maximumElements = cooked.Elements().size();
            std::uint32_t state = 0x4304089fU;
            std::size_t rejected{};
            for (std::size_t iteration = 0; iteration < 160; ++iteration) {
                state = state * 1664525U + 1013904223U;
                auto candidate = std::vector<std::uint8_t>(payload.begin(), payload.end());
                const auto position = state % candidate.size();
                CAPTURE(iteration, position);
                if (iteration % 3 == 0)
                    candidate.resize(position);
                else
                    candidate[position] ^= static_cast<std::uint8_t>(1U << ((state >> 24U) % 8U));
                const auto decoded = CookedUiDocument::Decode(candidate, limits);
                if (decoded.HasError()) {
                    ++rejected;
                    CHECK_FALSE(decoded.ErrorValue().code.Value().empty());
                    continue;
                }
                CHECK(decoded.Value().Canvases().size() <= limits.maximumCanvases);
                CHECK(decoded.Value().Elements().size() <= limits.maximumElements);
                CHECK(std::ranges::equal(decoded.Value().Payload(), candidate));
            }
            CHECK(rejected > 0);
            CHECK(CookedUiDocument::Decode(payload, limits).HasValue());
        }

        TEST_CASE("Packaged locale replacement retains the active generation on missing neutral content",
                  "[runtime_ui][asset_loading][localization][package]") {
            const auto root = Asset(1);
            const auto variant = Asset(7);
            const auto neutral = Asset(8);
            const auto rootType = Type("runtime.ui.document");
            const auto texture = Type("core.texture");
            const auto cooked = CookedUiDocument::Cook(LocalizedDocument("fr")).Value();
            const auto bytes = cooked.Payload();
            const std::array chunks{
                Assets::AssetChunkDefinition{.id = Assets::AssetChunkId::Parse("ui").Value(), .assets = {root, variant, neutral}}};
            const auto plan = Assets::AssetChunkPlan::Create(chunks);
            REQUIRE(plan.HasValue());
            const std::array artifacts{Assets::AssetArchiveInput{root, Artifact(root, rootType, {bytes.begin(), bytes.end()})},
                                       Assets::AssetArchiveInput{variant, Artifact(variant, texture, {7})},
                                       Assets::AssetArchiveInput{neutral, Artifact(neutral, texture, {8})}};
            const auto archive = Assets::BuildAssetArchive(plan.Value(), Target(), artifacts);
            REQUIRE(archive.HasValue());
            const auto provider = Assets::AssetArchiveProvider::Open(archive.Value(), Target());
            REQUIRE(provider.HasValue());
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType), Record(variant, texture), Record(neutral, texture)}).status ==
                    Assets::AssetRegistryBuildStatus::Complete);
            JobSystem jobs{JobSystemConfig{2, 16}};
            Assets::AssetLoadService assetLoads{jobs, provider.Value(), 4};
            UiRuntimeAssetLoadService loader{registry, assetLoads};
            const auto load = [&](UiRuntimeAssetLoadService &service) {
                auto request = service.LoadAsync(registry.Snapshot(), Request(root, rootType));
                REQUIRE(request.HasValue());
                auto handle = std::move(request).Value();
                REQUIRE(handle.Wait().HasValue());
                return handle.TakeResult();
            };
            auto result = load(loader);
            REQUIRE(result.HasValue());
            auto prepared = std::move(result).Value().CreateInstance({UiOwnershipGeneration::Create(3).Value(), 1, 1});
            REQUIRE(prepared.HasValue());
            auto instance = std::move(prepared).Value();
            REQUIRE(instance.Activate().HasValue());
            const auto french = UiLocaleFallbackChain::Create({UiLocaleTag::Parse("fr").Value()}).Value();
            const auto german = UiLocaleFallbackChain::Create({UiLocaleTag::Parse("de").Value()}).Value();
            std::array<std::optional<Assets::AssetId>, 1> selection{};
            REQUIRE(ResolveUiLocalizedAssets(instance, french, selection).HasValue());
            REQUIRE(selection.front() == variant);
            REQUIRE(ResolveUiLocalizedAssets(instance, german, selection).HasValue());
            REQUIRE(selection.front() == neutral);

            const auto checkMissingNeutral = [&](UiRuntimeAssetLoadService &service) {
                const auto rejected = load(service);
                REQUIRE(rejected.HasError());
                const auto &error = rejected.ErrorValue();
                CHECK(error.code.Value() == UiErrors::AssetMissing.code.Value());
                CHECK(error.message.find(neutral.ToString()) != std::string::npos);
                CHECK(error.message.find(texture.Value()) != std::string::npos);
            };
            Assets::MemoryAssetProvider incomplete;
            incomplete.Insert(root, Artifact(root, rootType, {bytes.begin(), bytes.end()}));
            incomplete.Insert(variant, Artifact(variant, texture, {7}));
            Assets::AssetLoadService incompleteLoads{jobs, incomplete, 4};
            UiRuntimeAssetLoadService incompleteLoader{registry, incompleteLoads};
            checkMissingNeutral(incompleteLoader);
            incompleteLoader.Shutdown();
            incompleteLoads.Shutdown();

            REQUIRE(registry.Publish({Record(root, rootType), Record(variant, texture)}).status ==
                    Assets::AssetRegistryBuildStatus::Complete);
            checkMissingNeutral(loader);
            CHECK(instance.State() == UiRuntimeInstanceState::Active);
            REQUIRE(instance.FindAsset(neutral) != nullptr);
            CHECK(instance.FindAsset(neutral)->payload->front() == 8);
            REQUIRE(ResolveUiLocalizedAssets(instance, french, selection).HasValue());
            REQUIRE(selection.front() == variant);
            REQUIRE(instance.FindAsset(variant) != nullptr);
            CHECK(instance.FindAsset(variant)->payload->front() == 7);
            instance.Shutdown();
            CHECK(instance.LocalizedAssets().empty());
            CHECK(instance.ResolvedAssets().empty());
            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Runtime UI asset loading resolves a bounded packaged closure", "[runtime_ui][asset_loading]") {
            const Assets::AssetId root = Asset(1);
            const Assets::AssetId dependency = Asset(7);
            const Assets::AssetTypeId rootType = Type("runtime.ui.document");
            const UiDocument source = MakeDocument(dependency);
            const auto cooked = CookedUiDocument::Cook(source);
            REQUIRE(cooked.HasValue());

            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType), Record(dependency, Type("core.texture"))}).status ==
                    Assets::AssetRegistryBuildStatus::Complete);
            const std::array chunks{
                Assets::AssetChunkDefinition{.id = Assets::AssetChunkId::Parse("ui").Value(), .assets = {root, dependency}}};
            const auto plan = Assets::AssetChunkPlan::Create(chunks);
            REQUIRE(plan.HasValue());
            const std::array artifacts{Assets::AssetArchiveInput{root, Artifact(root, rootType,
                                                                                {cooked.Value().Payload().begin(),
                                                                                 cooked.Value().Payload().end()})},
                                       Assets::AssetArchiveInput{dependency, Artifact(dependency, Type("core.texture"), {9, 8, 7})}};
            const auto archive = Assets::BuildAssetArchive(plan.Value(), Target(), artifacts);
            REQUIRE(archive.HasValue());
            const auto provider = Assets::AssetArchiveProvider::Open(archive.Value(), Target());
            REQUIRE(provider.HasValue());
            JobSystem jobs{JobSystemConfig{1, 16}};
            Assets::AssetLoadService assetLoads{jobs, provider.Value(), 1};
            UiRuntimeAssetLoadService loader{registry, assetLoads};

            // A cancelled prefetch must not strand the sole package read slot needed by the screen.
            std::atomic<bool> release{};
            auto gate = jobs.Submit({}, [&](const CancellationToken &) {
                while (!release.load())
                    std::this_thread::yield();
            });
            REQUIRE(gate.HasValue());
            CancellationSource parent;
            auto prefetch = assetLoads.LoadAsync(registry.Snapshot(), root, parent.Token());
            parent.RequestCancellation();
            release.store(true);
            REQUIRE(prefetch.HasValue());
            REQUIRE(prefetch.Value().State() == Assets::AssetLoadState::Cancelled);
            auto requested = loader.LoadAsync(registry.Snapshot(), Request(root, rootType));
            REQUIRE(requested.HasValue());
            auto handle = std::move(requested).Value();
            REQUIRE(handle.Wait().HasValue());
            auto loaded = handle.TakeResult();
            REQUIRE(loaded.HasValue());
            REQUIRE(loaded.Value().registryRevision == registry.Snapshot().Revision());
            REQUIRE(loaded.Value().assets.size() == 1);
            REQUIRE(*loaded.Value().assets.front().payload == std::vector<std::uint8_t>({9, 8, 7}));

            auto closure = std::move(loaded).Value();
            const auto owner = UiOwnershipGeneration::Create(21).Value();
            auto instanceResult = std::move(closure).CreateInstance({owner, 1, 1});
            REQUIRE(instanceResult.HasValue());
            auto instance = std::move(instanceResult).Value();
            REQUIRE(instance.FindAsset(dependency) != nullptr);
            REQUIRE(instance.FindAsset(dependency)->payload->front() == 9);
            REQUIRE(instance.Activate().HasValue());
            instance.Shutdown();
            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Runtime UI optional assets may be absent but required assets fail closed", "[runtime_ui][asset_loading]") {
            const Assets::AssetId root = Asset(1);
            const Assets::AssetId optional = Asset(8);
            const Assets::AssetTypeId rootType = Type("runtime.ui.document");
            const UiDocument source = MakeDocument(optional, false);
            const auto cooked = CookedUiDocument::Cook(source);
            REQUIRE(cooked.HasValue());
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType)}).status == Assets::AssetRegistryBuildStatus::Complete);
            Assets::MemoryAssetProvider provider;
            provider.Insert(root, Artifact(root, rootType, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()}));
            JobSystem jobs{JobSystemConfig{1, 8}};
            Assets::AssetLoadService assetLoads{jobs, provider};
            UiRuntimeAssetLoadService loader{registry, assetLoads};
            auto requested = loader.LoadAsync(Request(root, rootType));
            REQUIRE(requested.HasValue());
            auto handle = std::move(requested).Value();
            REQUIRE(handle.Wait().HasValue());
            auto loaded = handle.TakeResult();
            REQUIRE(loaded.HasValue());
            REQUIRE(loaded.Value().assets.empty());

            const UiDocument requiredSource = MakeDocument(optional);
            const auto requiredCooked = CookedUiDocument::Cook(requiredSource);
            REQUIRE(requiredCooked.HasValue());
            provider.Insert(root,
                            Artifact(root, rootType, {requiredCooked.Value().Payload().begin(), requiredCooked.Value().Payload().end()}));
            auto requiredRequest = loader.LoadAsync(Request(root, rootType));
            REQUIRE(requiredRequest.HasValue());
            auto requiredHandle = std::move(requiredRequest).Value();
            REQUIRE(requiredHandle.Wait().HasValue());
            const auto requiredResult = requiredHandle.TakeResult();
            REQUIRE(requiredResult.HasError());
            REQUIRE(requiredResult.ErrorValue().code.Value() == UiErrors::AssetMissing.code.Value());

            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Runtime UI asset loading rejects cooked document size overflow", "[runtime_ui][asset_loading][limits]") {
            const Assets::AssetId root = Asset(1);
            const Assets::AssetTypeId rootType = Type("runtime.ui.document");
            const UiDocument source = MakeDocument(Asset(7), false);
            const auto cooked = CookedUiDocument::Cook(source);
            REQUIRE(cooked.HasValue());
            REQUIRE(cooked.Value().Payload().size() > 1);

            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType)}).status == Assets::AssetRegistryBuildStatus::Complete);
            Assets::MemoryAssetProvider provider;
            provider.Insert(root, Artifact(root, rootType, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()}));
            JobSystem jobs{JobSystemConfig{1, 8}};
            Assets::AssetLoadService assetLoads{jobs, provider};
            UiRuntimeAssetLoadLimits limits;
            limits.cookedDocument.maximumPayloadBytes = cooked.Value().Payload().size() - 1;
            UiRuntimeAssetLoadService loader{registry, assetLoads, limits};

            auto requested = loader.LoadAsync(Request(root, rootType));
            REQUIRE(requested.HasValue());
            auto handle = std::move(requested).Value();
            REQUIRE(handle.Wait().HasValue());
            const auto result = handle.TakeResult();
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == UiErrors::AssetBudgetExceeded.code.Value());
            REQUIRE(handle.State() == UiRuntimeAssetLoadState::Failed);

            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Runtime UI asset loading rejects resident memory overflow", "[runtime_ui][asset_loading][limits]") {
            const Assets::AssetId root = Asset(1);
            const Assets::AssetId dependency = Asset(7);
            const Assets::AssetTypeId rootType = Type("runtime.ui.document");
            const UiDocument source = MakeDocument(dependency);
            const auto cooked = CookedUiDocument::Cook(source);
            REQUIRE(cooked.HasValue());

            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType), Record(dependency, Type("core.texture"))}).status ==
                    Assets::AssetRegistryBuildStatus::Complete);
            Assets::MemoryAssetProvider provider;
            provider.Insert(root, Artifact(root, rootType, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()}));
            provider.Insert(dependency, Artifact(dependency, Type("core.texture"), {9, 8, 7}));
            JobSystem jobs{JobSystemConfig{2, 16}};
            Assets::AssetLoadService assetLoads{jobs, provider};
            UiRuntimeAssetLoadLimits limits;
            limits.maximumResidentBytes = cooked.Value().Payload().size();
            limits.cookedDocument.maximumPayloadBytes = limits.maximumResidentBytes;
            UiRuntimeAssetLoadService loader{registry, assetLoads, limits};

            auto requested = loader.LoadAsync(Request(root, rootType));
            REQUIRE(requested.HasValue());
            auto handle = std::move(requested).Value();
            REQUIRE(handle.Wait().HasValue());
            const auto result = handle.TakeResult();
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == UiErrors::AssetBudgetExceeded.code.Value());
            REQUIRE(handle.State() == UiRuntimeAssetLoadState::Failed);

            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Runtime UI asset loading enforces queue capacity and advances terminal cleanup", "[runtime_ui][asset_loading][limits]") {
            const Assets::AssetId root = Asset(1);
            const Assets::AssetTypeId rootType = Type("runtime.ui.document");
            const UiDocument source = MakeDocument(Asset(7), false);
            const auto cooked = CookedUiDocument::Cook(source);
            REQUIRE(cooked.HasValue());

            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType)}).status == Assets::AssetRegistryBuildStatus::Complete);
            Assets::MemoryAssetProvider provider;
            provider.Insert(root, Artifact(root, rootType, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()}));
            JobSystem jobs{JobSystemConfig{1, 8}};
            Assets::AssetLoadService assetLoads{jobs, provider};
            UiRuntimeAssetLoadLimits limits;
            limits.maximumOutstanding = 1;
            UiRuntimeAssetLoadService loader{registry, assetLoads, limits};

            auto firstRequest = loader.LoadAsync(Request(root, rootType));
            REQUIRE(firstRequest.HasValue());
            auto first = std::move(firstRequest).Value();
            const auto rejected = loader.LoadAsync(Request(root, rootType));
            REQUIRE(rejected.HasError());
            REQUIRE(rejected.ErrorValue().code.Value() == UiErrors::AssetLoadQueueFull.code.Value());

            REQUIRE(first.RequestCancel().HasValue());
            REQUIRE(first.Wait().HasValue());
            REQUIRE(loader.Advance().HasValue());

            auto admitted = loader.LoadAsync(Request(root, rootType));
            REQUIRE(admitted.HasValue());
            auto second = std::move(admitted).Value();
            REQUIRE(second.RequestCancel().HasValue());
            REQUIRE(loader.Advance().HasValue());

            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Cancelled UI loads retain their slot until the provider returns", "[runtime_ui][asset_loading][shutdown]") {
            const auto root = Asset(1);
            const auto dependency = Asset(7);
            const auto type = Type("runtime.ui.document");
            const auto cooked = CookedUiDocument::Cook(MakeDocument(dependency));
            REQUIRE(cooked.HasValue());
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, type), Record(dependency, Type("core.texture"))}).status ==
                    Assets::AssetRegistryBuildStatus::Complete);
            BlockingProvider provider{Artifact(root, type, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()})};
            provider.holdUntilReleased = true;
            SECTION("root read") {
                provider.blocked = root;
            }
            SECTION("dependency read") {
                provider.blocked = dependency;
            }
            JobSystem jobs{JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8, .ioWorkerCount = 1}};
            Assets::AssetLoadService assetLoads{jobs, provider};
            UiRuntimeAssetLoadService loader{registry, assetLoads, {.maximumOutstanding = 1}};

            struct ReleaseOnExit {
                BlockingProvider &provider;

                ~ReleaseOnExit() {
                    provider.release.store(true);
                }
            } guard{provider};

            auto first = loader.LoadAsync(Request(root, type)).Value();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!provider.entered.load() && std::chrono::steady_clock::now() < deadline) {
                if (loader.Advance().HasError())
                    FAIL("Could not advance the UI load to the blocked provider read");
                std::this_thread::yield();
            }
            REQUIRE(provider.entered.load());
            const auto rejectIoJoin = [&] {
                JobDescriptor io;
                io.resource = JobResource::Io;
                auto observer = jobs.SubmitResult(io, [&](const CancellationToken &) {
                    return first.Wait();
                });
                REQUIRE(observer.HasValue());
                const auto joined = observer.Value().Wait();
                REQUIRE(joined.HasError());
                CHECK(joined.ErrorValue().code.Value() == "job.wait_capacity_deadlock");
            };
            const auto active = first.State();
            rejectIoJoin();
            CHECK(first.State() == active);
            REQUIRE(first.RequestCancel().HasValue());
            rejectIoJoin();
            CHECK(first.State() == UiRuntimeAssetLoadState::Cancelled);
            REQUIRE(first.TakeResult().ErrorValue().code.Value() == UiErrors::AssetLoadCancelled.code.Value());
            REQUIRE(loader.Advance().HasValue());
            const auto early = loader.LoadAsync(Request(root, type));
            REQUIRE(early.HasError());
            CHECK(early.ErrorValue().code.Value() == UiErrors::AssetLoadQueueFull.code.Value());
            provider.release.store(true);
            REQUIRE(first.Wait().HasValue());
            REQUIRE(loader.LoadAsync(Request(root, type)).HasValue());
            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Equal numeric revisions cannot admit a screen from a different asset registry", "[runtime_ui][asset_loading][reload]") {
            const auto root = Asset(1);
            const auto type = Type("runtime.ui.document");
            Assets::AssetRegistry selected;
            Assets::AssetRegistry foreign;
            REQUIRE(selected.Publish({Record(root, type)}).status == Assets::AssetRegistryBuildStatus::Complete);
            REQUIRE(foreign.Publish({Record(root, type)}).status == Assets::AssetRegistryBuildStatus::Complete);
            REQUIRE(selected.Snapshot().Revision() == foreign.Snapshot().Revision());
            CHECK_FALSE(selected.Snapshot().SharesPublication(foreign.Snapshot()));
            const auto cooked = CookedUiDocument::Cook(MakeDocument(Asset(7), false));
            REQUIRE(cooked.HasValue());
            Assets::MemoryAssetProvider provider;
            provider.Insert(root, Artifact(root, type, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()}));
            JobSystem jobs{JobSystemConfig{1, 8}};
            Assets::AssetLoadService assets{jobs, provider};
            UiRuntimeAssetLoadService loader{selected, assets};
            const auto rejected = loader.LoadAsync(foreign.Snapshot(), Request(root, type));
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == UiErrors::AssetRegistryStale.code.Value());
            auto owned = loader.LoadAsync(selected.Snapshot(), Request(root, type)).Value();
            REQUIRE(owned.Wait().HasValue());
            REQUIRE(owned.TakeResult().HasValue());
            CHECK(owned.HasCurrentPublication());
            loader.Shutdown();
            CHECK_FALSE(owned.HasCurrentPublication());
        }

        TEST_CASE("Runtime UI loading rejects stale registry generations and cancellation", "[runtime_ui][asset_loading][reload]") {
            const Assets::AssetId root = Asset(1);
            const Assets::AssetTypeId rootType = Type("runtime.ui.document");
            const UiDocument source = MakeDocument(Asset(7), false);
            const auto cooked = CookedUiDocument::Cook(source);
            REQUIRE(cooked.HasValue());
            const auto bytes = Artifact(root, rootType, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()});
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType)}).status == Assets::AssetRegistryBuildStatus::Complete);
            BlockingProvider provider{bytes};
            JobSystem jobs{JobSystemConfig{1, 8}};
            Assets::AssetLoadService assetLoads{jobs, provider};
            UiRuntimeAssetLoadService loader{registry, assetLoads};
            auto requested = loader.LoadAsync(registry.Snapshot(), Request(root, rootType));
            REQUIRE(requested.HasValue());
            auto handle = std::move(requested).Value();
            while (!provider.entered.load(std::memory_order_acquire))
                std::this_thread::yield();
            REQUIRE(registry.Publish({Record(root, rootType)}).status == Assets::AssetRegistryBuildStatus::Complete);
            provider.release.store(true, std::memory_order_release);
            REQUIRE(handle.Wait().HasValue());
            REQUIRE(handle.TakeResult().ErrorValue().code.Value() == UiErrors::AssetRegistryStale.code.Value());

            provider.entered.store(false, std::memory_order_release);
            provider.release.store(false, std::memory_order_release);
            auto cancelledRequest = loader.LoadAsync(registry.Snapshot(), Request(root, rootType));
            REQUIRE(cancelledRequest.HasValue());
            auto cancelled = std::move(cancelledRequest).Value();
            while (!provider.entered.load(std::memory_order_acquire))
                std::this_thread::yield();
            REQUIRE(cancelled.RequestCancel().HasValue());
            REQUIRE(cancelled.Wait().HasValue());
            REQUIRE(cancelled.TakeResult().ErrorValue().code.Value() == UiErrors::AssetLoadCancelled.code.Value());
            loader.Shutdown();
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        TEST_CASE("Runtime UI shutdown cancels and joins in-flight asset loads", "[runtime_ui][asset_loading][shutdown]") {
            const Assets::AssetId root = Asset(1);
            const Assets::AssetTypeId rootType = Type("runtime.ui.document");
            const UiDocument source = MakeDocument(Asset(7), false);
            const auto cooked = CookedUiDocument::Cook(source);
            REQUIRE(cooked.HasValue());
            const auto bytes = Artifact(root, rootType, {cooked.Value().Payload().begin(), cooked.Value().Payload().end()});
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish({Record(root, rootType)}).status == Assets::AssetRegistryBuildStatus::Complete);
            BlockingProvider provider{bytes};
            JobSystem jobs{JobSystemConfig{1, 8}};
            Assets::AssetLoadService assetLoads{jobs, provider};
            UiRuntimeAssetLoadService loader{registry, assetLoads};
            auto requested = loader.LoadAsync(Request(root, rootType));
            REQUIRE(requested.HasValue());
            auto handle = std::move(requested).Value();
            while (!provider.entered.load(std::memory_order_acquire))
                std::this_thread::yield();

            loader.Shutdown();
            REQUIRE(handle.Wait().HasValue());
            const auto result = handle.TakeResult();
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == UiErrors::AssetLoadCancelled.code.Value());
            assetLoads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        /** @brief Replace only the length-delimited format-four profile trailer in a real cooked document. */
        std::vector<std::uint8_t> ProfileTrailer(std::string_view text) {
            const auto cooked = CookedUiDocument::Cook(MakeDocument(Asset(7)));
            REQUIRE(cooked.HasValue());
            auto bytes = std::vector<std::uint8_t>{cooked.Value().Payload().begin(), cooked.Value().Payload().end()};
            REQUIRE(bytes.size() >= 6);
            REQUIRE(bytes[bytes.size() - 2] == '[');
            REQUIRE(bytes.back() == ']');
            bytes.resize(bytes.size() - 6);
            for (std::uint32_t i = 0; i < 4; ++i)
                bytes.push_back(static_cast<std::uint8_t>(text.size() >> (8 * i)));
            bytes.insert(bytes.end(), text.begin(), text.end());
            return bytes;
        }

        TEST_CASE("Cooked profile arrays retain strict root duplicate depth and canonical JSON checks", "[runtime_ui][cook][profiles]") {
            const auto neutral = CookedUiDocument::Decode(ProfileTrailer("[]"));
            REQUIRE(neutral.HasValue());
            CHECK(neutral.Value().PresentationProfiles().empty());
            for (const auto text : std::array<std::string_view, 5>{"{}", "[ ]", "[{\"canvas\":1,\"canvas\":2}]", "null", "["})
                CHECK(CookedUiDocument::Decode(ProfileTrailer(text)).HasError());
            std::string deep(80, '[');
            deep.append(80, ']');
            CHECK(CookedUiDocument::Decode(ProfileTrailer(deep)).HasError());
            CHECK(DeserializeUiDocument("[]").HasError());
        }

        TEST_CASE("Cooked profile arrays decode nonempty authored alternatives through the real codec", "[runtime_ui][cook][profiles]") {
            UiDocumentBuilder builder{UiId<UiDocumentId>(1), Revision(1)};
            REQUIRE(builder.AddCanvas({UiId<UiCanvasId>(2), UiId<UiElementId>(3)}).HasValue());
            UiPresentationProfile row{UiId<UiPresentationProfileId>(8), 1};
            row.selector.formFactor = UiPresentationFormFactor::Handheld;
            REQUIRE(
                builder.AddPresentationProfiles({UiId<UiCanvasId>(2), UiPresentationProfileRevision::Create(1).Value(), {row}}).HasValue());
            auto source = std::move(builder).Build();
            REQUIRE(source.HasValue());
            auto cooked = CookedUiDocument::Cook(source.Value());
            REQUIRE(cooked.HasValue());
            auto decoded = CookedUiDocument::Decode(cooked.Value().Payload());
            REQUIRE(decoded.HasValue());
            REQUIRE(decoded.Value().PresentationProfiles().size() == 1);
            CHECK(decoded.Value().PresentationProfiles().front() == source.Value().PresentationProfiles().front());

            SECTION("retirement keeps profiles until shutdown and releases only this generation") {
                auto prepared = UiRuntimeInstance::Create(std::move(decoded).Value(), {UiOwnershipGeneration::Create(1).Value(), 1, 1});
                REQUIRE(prepared.HasValue());
                auto instance = std::move(prepared).Value();
                REQUIRE(instance.Activate().HasValue());
                REQUIRE(instance.BeginRetirement().HasValue());
                REQUIRE(instance.PresentationProfiles().size() == 1);
                instance.Shutdown();
                CHECK(instance.PresentationProfiles().empty());
                CHECK(instance.Payload().empty());
                instance.Shutdown();
                CHECK(instance.PresentationProfiles().empty());
                CHECK(cooked.Value().PresentationProfiles().size() == 1);
            }
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
