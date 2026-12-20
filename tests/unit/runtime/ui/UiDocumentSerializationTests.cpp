#include "Horo/Runtime/Ui/UiDocumentSerialization.h"
#include "Horo/Runtime/Ui/UiErrors.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <limits>
#include <nlohmann/json.hpp>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename Id> Id IdWith(const std::uint8_t marker) {
            SerializedUiId bytes{};
            bytes.back() = marker;
            return Id::Create(bytes).Value();
        }

        UiDocumentRevision Revision(const std::uint64_t value) {
            return UiDocumentRevision::Create(value).Value();
        }

        Assets::AssetId Asset(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Assets::AssetId::FromBytes(bytes);
        }

        Assets::AssetTypeId Type(const std::string_view value) {
            return Assets::AssetTypeId::Parse(value).Value();
        }

        UiLocaleTag Locale(const std::string_view value) {
            return UiLocaleTag::Parse(value).Value();
        }

        UiDocument MakeDocument(const UiDocumentSchemaVersion version = CurrentUiDocumentSchemaVersion) {
            const auto documentId = IdWith<UiDocumentId>(1);
            const auto root = IdWith<UiElementId>(2);
            const auto child = IdWith<UiElementId>(3);
            const auto canvasId = IdWith<UiCanvasId>(4);
            const auto routeId = IdWith<UiRouteId>(5);
            const auto texture = Asset(6);
            const auto textureType = Type("core.texture");
            UiDocumentBuilder builder{documentId, Revision(7), version};
            REQUIRE(builder
                        .AddCanvas(UiCanvasDescriptor{.id = canvasId,
                                                      .rootElement = root,
                                                      .renderMode = UiRenderMode::ScreenSpaceOverlay,
                                                      .referenceResolution = {1920, 1080},
                                                      .scaleMode = UiScaleMode::ScaleWithScreenSize,
                                                      .presentation = {.safeArea = UiSafeAreaMode::Inset,
                                                                       .uiScale = {5, 4},
                                                                       .fontScale = {3, 2},
                                                                       .pixelSnap = UiPixelSnapMode::Edges}})
                        .HasValue());
            REQUIRE(builder.AddElement({root, {}, Type("core.panel"), {{"enabled", true}, {"opacity", 1.0}}, {}}).HasValue());
            UiReference elementReference{.kind = UiReferenceKind::Element, .element = root};
            UiReference assetReference{.kind = UiReferenceKind::Asset, .asset = texture, .expectedAssetType = textureType};
            REQUIRE(builder
                        .AddElement({child,
                                     root,
                                     Type("core.text"),
                                     {{"label", std::string{"Hello UI"}}, {"target", elementReference}},
                                     {assetReference}})
                        .HasValue());
            REQUIRE(builder
                        .AddLocalizedText(UiLocalizedText::Create(UiMessageKey::Create("hud", "item_count").Value(),
                                                                  std::vector<UiLocalizedArgument>{{"count", std::int64_t{2}}},
                                                                  "{count} item(s)")
                                              .Value())
                        .HasValue());
            REQUIRE(
                builder
                    .AddLocalizedAsset(UiLocalizedAssetReference::Create(textureType, UiLocalizedAssetFallbackPolicy::Required,
                                                                         std::vector<UiLocalizedAssetVariant>{{Locale("en-US"), texture}})
                                           .Value())
                    .HasValue());
            REQUIRE(builder.RequireAsset({texture, textureType, true}).HasValue());
            REQUIRE(builder.AddRoute({routeId, UiPresentationBand::Screen, 4, true}).HasValue());
            return std::move(builder).Build().Value();
        }

        Result<UiDocument> UpgradeToCurrent(const UiDocument &source) {
            UiDocumentBuilder builder{source.Id(), source.Revision(), CurrentUiDocumentSchemaVersion};
            for (const auto &canvas : source.Canvases())
                if (auto result = builder.AddCanvas(canvas); result.HasError())
                    return Result<UiDocument>::Failure(result.ErrorValue());
            for (const auto &element : source.Elements())
                if (auto result = builder.AddElement(element); result.HasError())
                    return Result<UiDocument>::Failure(result.ErrorValue());
            for (const auto &text : source.LocalizedTexts())
                if (auto result = builder.AddLocalizedText(text); result.HasError())
                    return Result<UiDocument>::Failure(result.ErrorValue());
            for (const auto &asset : source.LocalizedAssets())
                if (auto result = builder.AddLocalizedAsset(asset); result.HasError())
                    return Result<UiDocument>::Failure(result.ErrorValue());
            for (const auto &dependency : source.Dependencies())
                if (auto result = builder.RequireAsset(dependency); result.HasError())
                    return Result<UiDocument>::Failure(result.ErrorValue());
            for (const auto &route : source.Routes())
                if (auto result = builder.AddRoute(route); result.HasError())
                    return Result<UiDocument>::Failure(result.ErrorValue());
            return std::move(builder).Build();
        }

        std::vector<UiTypedProperty> MakeTypedProperties(const UiReference &elementReference) {
            return {UiTypedProperty{"boolean", true}, UiTypedProperty{"integer", std::int64_t{-7}}, UiTypedProperty{"number", -2.5},
                    UiTypedProperty{"text", std::string{"typed"}}, UiTypedProperty{"reference", elementReference}};
        }

        UiLocalizedText MakeTypedLocalizedText() {
            return UiLocalizedText::Create(UiMessageKey::Create("game", "typed_values").Value(),
                                           std::vector<UiLocalizedArgument>{{"integer", std::int64_t{-7}},
                                                                            {"number", 2.5},
                                                                            {"boolean", true},
                                                                            {"date", UiLocalizedDateTime{-10}},
                                                                            {"duration", UiLocalizedDuration{25}},
                                                                            {"enum", UiLocalizedStableEnum{3, 4}},
                                                                            {"text", std::string{"display"}},
                                                                            {"shortcut", UiLocalizedShortcut{2, 65}}},
                                           {}, UiLocalizedTextFailurePolicy::UseSafePlaceholder)
                .Value();
        }

        UiDocument MakeTypedValueDocument() {
            const auto canvasId = IdWith<UiCanvasId>(41);
            const auto root = IdWith<UiElementId>(42);
            const auto asset = Asset(45);
            const auto assetType = Type("core.texture");
            const UiReference elementReference{.kind = UiReferenceKind::Element, .element = root};
            const UiReference canvasReference{.kind = UiReferenceKind::Canvas, .canvas = canvasId};
            const UiReference documentReference{.kind = UiReferenceKind::Document, .document = IdWith<UiDocumentId>(43)};
            const UiReference assetReference{.kind = UiReferenceKind::Asset, .asset = asset, .expectedAssetType = assetType};

            UiDocumentBuilder builder{IdWith<UiDocumentId>(40), Revision(8)};
            REQUIRE(builder.AddCanvas({canvasId, root, UiRenderMode::ScreenSpaceCamera, {800, 600}, UiScaleMode::ConstantPixelSize})
                        .HasValue());
            REQUIRE(builder
                        .AddElement({root,
                                     {},
                                     Type("core.panel"),
                                     MakeTypedProperties(elementReference),
                                     {elementReference, canvasReference, documentReference, assetReference}})
                        .HasValue());
            REQUIRE(builder.RequireAsset({asset, assetType, true}).HasValue());
            REQUIRE(builder.AddLocalizedText(MakeTypedLocalizedText()).HasValue());

            const auto neutralAsset =
                UiLocalizedAssetReference::Create(assetType, UiLocalizedAssetFallbackPolicy::UseNeutral,
                                                  std::vector<UiLocalizedAssetVariant>{{Locale("en-US"), Asset(46)}}, Asset(47));
            REQUIRE(neutralAsset.HasValue());
            REQUIRE(builder.AddLocalizedAsset(neutralAsset.Value()).HasValue());
            const auto omittedAsset = UiLocalizedAssetReference::Create(assetType, UiLocalizedAssetFallbackPolicy::Omit,
                                                                        std::vector<UiLocalizedAssetVariant>{{Locale("de-DE"), Asset(48)}});
            REQUIRE(omittedAsset.HasValue());
            REQUIRE(builder.AddLocalizedAsset(omittedAsset.Value()).HasValue());
            REQUIRE(builder.AddRoute({IdWith<UiRouteId>(44), UiPresentationBand::Debug, 17, true}).HasValue());
            return std::move(builder).Build().Value();
        }

        TEST_CASE("Runtime UI document serialization round trips typed content canonically", "[runtime_ui][document][serialization]") {
            const auto document = MakeDocument();
            const auto encoded = SerializeUiDocument(document);
            REQUIRE(encoded.HasValue());
            const auto decoded = DeserializeUiDocument(encoded.Value());
            REQUIRE(decoded.HasValue());
            REQUIRE(decoded.Value().SchemaVersion() == document.SchemaVersion());
            REQUIRE(decoded.Value().Id() == document.Id());
            REQUIRE(decoded.Value().Revision() == document.Revision());
            REQUIRE(std::ranges::equal(decoded.Value().Canvases(), document.Canvases()));
            REQUIRE(std::ranges::equal(decoded.Value().Elements(), document.Elements()));
            REQUIRE(decoded.Value().LocalizedTexts().size() == document.LocalizedTexts().size());
            REQUIRE(decoded.Value().LocalizedTexts()[0].Key() == document.LocalizedTexts()[0].Key());
            REQUIRE(decoded.Value().LocalizedTexts()[0].Arguments().size() == document.LocalizedTexts()[0].Arguments().size());
            REQUIRE(decoded.Value().LocalizedTexts()[0].FallbackText() == document.LocalizedTexts()[0].FallbackText());
            REQUIRE(decoded.Value().LocalizedTexts()[0].FailurePolicy() == document.LocalizedTexts()[0].FailurePolicy());
            REQUIRE(decoded.Value().LocalizedAssets().size() == document.LocalizedAssets().size());
            REQUIRE(decoded.Value().LocalizedAssets()[0].ExpectedType() == document.LocalizedAssets()[0].ExpectedType());
            REQUIRE(std::ranges::equal(decoded.Value().LocalizedAssets()[0].Variants(), document.LocalizedAssets()[0].Variants()));
            REQUIRE(std::ranges::equal(decoded.Value().Dependencies(), document.Dependencies()));
            REQUIRE(std::ranges::equal(decoded.Value().Routes(), document.Routes()));
            REQUIRE(SerializeUiDocument(decoded.Value()).Value() == encoded.Value());
        }

        TEST_CASE("Runtime UI document serialization preserves presentation policy and accepts legacy canvases",
                  "[runtime_ui][document][serialization][presentation]") {
            const auto document = MakeDocument();
            const auto encoded = SerializeUiDocument(document);
            REQUIRE(encoded.HasValue());
            const auto decoded = DeserializeUiDocument(encoded.Value());
            REQUIRE(decoded.HasValue());
            REQUIRE(decoded.Value().Canvases().front().presentation == document.Canvases().front().presentation);

            auto legacyJson = nlohmann::json::parse(encoded.Value());
            legacyJson["canvases"][0].erase("presentation");
            const auto legacy = DeserializeUiDocument(legacyJson.dump());
            REQUIRE(legacy.HasValue());
            REQUIRE(legacy.Value().Canvases().front().presentation == UiCanvasPresentationPolicy{});

            auto malformedJson = nlohmann::json::parse(encoded.Value());
            malformedJson["canvases"][0]["presentation"]["fontScale"]["denominator"] = 0;
            REQUIRE(DeserializeUiDocument(malformedJson.dump()).HasError());
        }

        TEST_CASE("Runtime UI document serialization round trips every closed typed value and reference kind",
                  "[runtime_ui][document][serialization][typed]") {
            const auto document = MakeTypedValueDocument();
            const auto encoded = SerializeUiDocument(document);
            REQUIRE(encoded.HasValue());
            const auto decoded = DeserializeUiDocument(encoded.Value());
            REQUIRE(decoded.HasValue());
            REQUIRE(std::ranges::equal(decoded.Value().Elements(), document.Elements()));
            REQUIRE(std::ranges::equal(decoded.Value().Routes(), document.Routes()));
            REQUIRE(decoded.Value().LocalizedTexts().size() == 1);
            REQUIRE(decoded.Value().LocalizedTexts()[0].Arguments().size() == 8);
            REQUIRE(decoded.Value().LocalizedTexts()[0].FailurePolicy() == UiLocalizedTextFailurePolicy::UseSafePlaceholder);
            REQUIRE(std::holds_alternative<UiLocalizedDateTime>(decoded.Value().LocalizedTexts()[0].Arguments()[1].value));
            REQUIRE(std::holds_alternative<UiLocalizedDuration>(decoded.Value().LocalizedTexts()[0].Arguments()[2].value));
            REQUIRE(std::holds_alternative<UiLocalizedStableEnum>(decoded.Value().LocalizedTexts()[0].Arguments()[3].value));
            REQUIRE(std::holds_alternative<UiLocalizedShortcut>(decoded.Value().LocalizedTexts()[0].Arguments()[6].value));
            REQUIRE(decoded.Value().LocalizedAssets().size() == 2);
            REQUIRE(decoded.Value().LocalizedAssets()[0].FallbackPolicy() == UiLocalizedAssetFallbackPolicy::UseNeutral);
            REQUIRE(decoded.Value().LocalizedAssets()[0].NeutralAsset().has_value());
            REQUIRE(decoded.Value().LocalizedAssets()[1].FallbackPolicy() == UiLocalizedAssetFallbackPolicy::Omit);
            REQUIRE_FALSE(decoded.Value().LocalizedAssets()[1].NeutralAsset().has_value());
            REQUIRE(SerializeUiDocument(decoded.Value()).Value() == encoded.Value());
        }

        TEST_CASE("Runtime UI reference metadata must match its declared kind", "[runtime_ui][document][serialization][fuzz]") {
            const auto original = MakeTypedValueDocument();
            const auto bytes = SerializeUiDocument(original).Value();
            auto document = nlohmann::json::parse(bytes);
            auto &element = document.at("elements").at(0);
            const auto reject = [&] {
                const auto decoded = DeserializeUiDocument(document.dump());
                REQUIRE(decoded.HasError());
                CHECK(decoded.ErrorValue().code.Value() == UiErrors::DocumentReferenceInvalid.code.Value());
            };
            for (auto &reference : element.at("references")) {
                CAPTURE(reference.at("kind"));
                const auto saved = reference;
                if (reference.at("kind") == "asset")
                    reference.erase("expectedType");
                else
                    reference["expectedType"] = "core.texture";
                reject();
                reference = saved;
            }

            auto &property = element.at("properties").at(3);
            REQUIRE(property.at("key") == "reference");
            auto &nested = property.at("value").at("value");
            nested["expectedType"] = nlohmann::json::object();
            reject();
            nested.erase("expectedType");
            CHECK(SerializeUiDocument(original).Value() == bytes);
            const auto retry = DeserializeUiDocument(document.dump());
            REQUIRE(retry.HasValue());
            CHECK(SerializeUiDocument(retry.Value()).Value() == bytes);
        }

        TEST_CASE("Signed UI properties preserve integer boundaries and reject unsigned overflow",
                  "[runtime_ui][document][serialization][fuzz]") {
            auto document = nlohmann::json::parse(SerializeUiDocument(MakeTypedValueDocument()).Value());
            auto &property = document.at("elements").at(0).at("properties").at(1);
            REQUIRE(property.at("key") == "integer");
            auto &value = property.at("value").at("value");
            constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
            for (const auto boundary : {std::numeric_limits<std::int64_t>::min(), maximum}) {
                CAPTURE(boundary);
                value = boundary;
                const auto decoded = DeserializeUiDocument(document.dump());
                REQUIRE(decoded.HasValue());
                CHECK(nlohmann::json::parse(SerializeUiDocument(decoded.Value()).Value()) == document);
            }
            for (const auto overflow : {static_cast<std::uint64_t>(maximum) + 1, std::numeric_limits<std::uint64_t>::max()}) {
                CAPTURE(overflow);
                value = overflow;
                const auto decoded = DeserializeUiDocument(document.dump());
                REQUIRE(decoded.HasError());
                CHECK(decoded.ErrorValue().code.Value() == UiErrors::DocumentSerializationInvalid.code.Value());
            }
        }

        TEST_CASE("Localized integer arguments reject unsigned overflow before formatting",
                  "[runtime_ui][document][serialization][localization]") {
            constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
            auto document = nlohmann::json::parse(SerializeUiDocument(MakeDocument()).Value());
            auto &argument = document.at("localizedTexts").at(0).at("arguments").at(0).at("value");
            for (const auto *type : {"int", "dateTime", "duration"}) {
                CAPTURE(type);
                argument["type"] = type;
                argument["value"] = maximum;
                const auto valid = DeserializeUiDocument(document.dump());
                REQUIRE(valid.HasValue());
                const auto roundTrip = nlohmann::json::parse(SerializeUiDocument(valid.Value()).Value());
                CHECK(roundTrip.at("localizedTexts").at(0).at("arguments").at(0).at("value") == argument);

                argument["value"] = static_cast<std::uint64_t>(maximum) + 1;
                const auto overflow = DeserializeUiDocument(document.dump());
                REQUIRE(overflow.HasError());
                CHECK(overflow.ErrorValue().code.Value() == UiErrors::LocalizedArgumentInvalid.code.Value());
            }
        }

        TEST_CASE("Localized source fields share the configured text bound across serialization and migration",
                  "[runtime_ui][document][serialization][localization]") {
            constexpr UiDocumentSchemaVersion legacy{1, 0};
            const std::array steps{UiDocumentMigrationStep{legacy, CurrentUiDocumentSchemaVersion, &UpgradeToCurrent}};
            auto wire = nlohmann::json::parse(SerializeUiDocument(MakeDocument(legacy)).Value());
            auto &message = wire.at("localizedTexts").at(0);
            std::size_t bytes = 65;
            SECTION("fallback") {
                message["fallback"] = std::string(bytes, 'x');
            }
            SECTION("typed text argument") {
                message.at("arguments").at(0)["value"] = {{"type", "text"}, {"value", std::string(bytes, 'x')}};
            }
            SECTION("localization key") {
                message["localKey"] = std::string(bytes, 'a');
            }
            SECTION("localized asset UUID") {
                bytes = Asset(6).ToString().size();
            }
            const auto payload = wire.dump();
            UiDocumentSerializationLimits limits;
            limits.maximumTextBytes = bytes;
            const auto source = DeserializeUiDocument(payload, limits);
            REQUIRE(source.HasValue());
            const auto original = SerializeUiDocument(source.Value(), limits);
            REQUIRE(original.HasValue());
            REQUIRE(MigrateUiDocument(source.Value(), CurrentUiDocumentSchemaVersion, steps, limits).HasValue());

            --limits.maximumTextBytes;
            CHECK(DeserializeUiDocument(payload, limits).HasError());
            CHECK(SerializeUiDocument(source.Value(), limits).HasError());
            CHECK(MigrateUiDocument(source.Value(), CurrentUiDocumentSchemaVersion, steps, limits).HasError());
            CHECK(SerializeUiDocument(source.Value()).Value() == original.Value());
        }

        TEST_CASE("Runtime UI localized document serialization rejects invalid policy and typed argument payloads",
                  "[runtime_ui][document][serialization][localization]") {
            const auto encoded = SerializeUiDocument(MakeDocument()).Value();
            const auto replace = [](std::string source, const std::string_view from, const std::string_view to) {
                const auto position = source.find(from);
                if (position == std::string::npos)
                    return std::string{};
                source.replace(position, from.size(), to);
                return source;
            };

            const auto invalidTextPolicy = replace(encoded, "\"failurePolicy\":\"fallback\"", "\"failurePolicy\":\"unknown\"");
            REQUIRE_FALSE(invalidTextPolicy.empty());
            REQUIRE(DeserializeUiDocument(invalidTextPolicy).HasError());

            const auto invalidArgumentType = replace(encoded, "\"type\":\"int\"", "\"type\":\"unknown\"");
            REQUIRE_FALSE(invalidArgumentType.empty());
            REQUIRE(DeserializeUiDocument(invalidArgumentType).HasError());

            const auto invalidAssetPolicy = replace(encoded, "\"fallbackPolicy\":\"required\"", "\"fallbackPolicy\":\"unknown\"");
            REQUIRE_FALSE(invalidAssetPolicy.empty());
            REQUIRE(DeserializeUiDocument(invalidAssetPolicy).HasError());

            const auto invalidLocale = replace(encoded, "\"locale\":\"en-US\"", "\"locale\":\"bad_tag\"");
            REQUIRE_FALSE(invalidLocale.empty());
            REQUIRE(DeserializeUiDocument(invalidLocale).HasError());

            const auto unexpectedNeutral =
                replace(encoded, "\"neutralAsset\":null", "\"neutralAsset\":\"000000000000000000000000000000ff\"");
            REQUIRE_FALSE(unexpectedNeutral.empty());
            REQUIRE(DeserializeUiDocument(unexpectedNeutral).HasError());
        }

        TEST_CASE("Runtime UI document validation rejects duplicate identities, properties, cycles, and missing references",
                  "[runtime_ui][document][serialization]") {
            UiDocumentBuilder duplicate{IdWith<UiDocumentId>(10), Revision(1)};
            const auto root = IdWith<UiElementId>(11);
            REQUIRE(duplicate.AddCanvas({IdWith<UiCanvasId>(12), root}).HasValue());
            REQUIRE(duplicate.AddElement({root, {}, Type("core.panel"), {{"value", true}, {"value", false}}, {}}).HasValue());
            REQUIRE(duplicate.AddElement({root, {}, Type("core.panel"), {}, {}}).HasValue());
            REQUIRE(std::move(duplicate).Build().HasError());

            UiDocumentBuilder cycle{IdWith<UiDocumentId>(20), Revision(1)};
            const auto first = IdWith<UiElementId>(21);
            const auto second = IdWith<UiElementId>(22);
            REQUIRE(cycle.AddCanvas({IdWith<UiCanvasId>(23), first}).HasValue());
            REQUIRE(cycle.AddElement({first, second, Type("core.panel"), {}, {}}).HasValue());
            REQUIRE(cycle.AddElement({second, first, Type("core.panel"), {}, {}}).HasValue());
            REQUIRE(std::move(cycle).Build().HasError());

            UiDocumentBuilder missingReference{IdWith<UiDocumentId>(30), Revision(1)};
            const auto missingRoot = IdWith<UiElementId>(31);
            REQUIRE(missingReference.AddCanvas({IdWith<UiCanvasId>(32), missingRoot}).HasValue());
            UiReference missing{.kind = UiReferenceKind::Element, .element = IdWith<UiElementId>(33)};
            REQUIRE(missingReference.AddElement({missingRoot, {}, Type("core.panel"), {}, {missing}}).HasValue());
            REQUIRE(std::move(missingReference).Build().HasError());
        }

        TEST_CASE("Runtime UI document parser rejects malformed, duplicate, oversized, and version-skewed source",
                  "[runtime_ui][document][serialization]") {
            const auto encoded = SerializeUiDocument(MakeDocument()).Value();
            auto malformed = encoded;
            const auto typeMarker = malformed.find("\"type\":\"bool\"");
            REQUIRE(typeMarker != std::string::npos);
            malformed.replace(typeMarker, std::string{"\"type\":\"bool\""}.size(), "\"type\":\"unknown\"");
            REQUIRE(DeserializeUiDocument(malformed).HasError());

            auto duplicate = encoded;
            const auto marker = std::string{"\"documentId\":"};
            const auto position = duplicate.find(marker);
            REQUIRE(position != std::string::npos);
            duplicate.insert(position, "\"documentId\":\"00000000000000000000000000000001\",");
            REQUIRE(DeserializeUiDocument(duplicate).HasError());

            auto unsupported = encoded;
            const auto minor = unsupported.find("\"minor\":" + std::to_string(CurrentUiDocumentSchemaVersion.minor));
            REQUIRE(minor != std::string::npos);
            unsupported.replace(minor, 9, "\"minor\":99");
            REQUIRE(DeserializeUiDocument(unsupported).HasError());

            UiDocumentSerializationLimits tiny;
            tiny.maximumSourceBytes = encoded.size() - 1;
            REQUIRE(DeserializeUiDocument(encoded, tiny).HasError());
        }

        TEST_CASE("Runtime UI document parser rejects raw NUL after a complete source", "[runtime_ui][document][serialization][fuzz]") {
            const auto encoded = SerializeUiDocument(MakeDocument()).Value();
            for (const auto suffix : std::array{std::string_view{}, std::string_view{encoded}}) {
                auto source = encoded;
                source.push_back('\0');
                source.append(suffix);
                const auto decoded = DeserializeUiDocument(source);
                REQUIRE(decoded.HasError());
                CHECK(decoded.ErrorValue().code.Value() == UiErrors::DocumentSerializationInvalid.code.Value());
            }
            CHECK(DeserializeUiDocument(encoded + " \n").HasValue());
        }

        TEST_CASE("Runtime UI source mutations either fail explicitly or reach a canonical fixed point",
                  "[runtime_ui][document][serialization][fuzz]") {
            const auto original = MakeDocument();
            const auto baseline = SerializeUiDocument(original).Value();
            UiDocumentSerializationLimits limits;
            limits.maximumSourceBytes = baseline.size() * 2;
            constexpr std::array replacements{'\0', static_cast<char>(0xff), '"', ']', '0', ' '};
            std::uint32_t state = 0xbeef3513;
            std::size_t accepted{};
            std::size_t rejected{};
            for (std::size_t iteration = 0; iteration < 192; ++iteration) {
                state = state * 1664525U + 1013904223U;
                const std::size_t position = state % baseline.size();
                CAPTURE(iteration, position);
                auto candidate = baseline;
                switch (iteration % 4) {
                    case 0:
                        candidate.push_back(' ');
                        break;
                    case 1:
                        candidate[position] = replacements[(state >> 16U) % replacements.size()];
                        break;
                    case 2:
                        candidate.erase(position);
                        break;
                    case 3:
                        candidate.insert(position, 1, replacements[(state >> 16U) % replacements.size()]);
                        break;
                }
                const auto decoded = DeserializeUiDocument(candidate, limits);
                if (decoded.HasError()) {
                    ++rejected;
                    CHECK_FALSE(decoded.ErrorValue().code.Value().empty());
                    continue;
                }
                ++accepted;
                const auto canonical = SerializeUiDocument(decoded.Value(), limits);
                REQUIRE(canonical.HasValue());
                const auto roundTrip = DeserializeUiDocument(canonical.Value(), limits);
                REQUIRE(roundTrip.HasValue());
                CHECK(SerializeUiDocument(roundTrip.Value(), limits).Value() == canonical.Value());
            }
            CHECK(accepted > 0);
            CHECK(rejected > 0);
            CHECK(SerializeUiDocument(original).Value() == baseline);
        }

        TEST_CASE("Generated invalid migration graphs leave their source bytes unchanged", "[runtime_ui][document][migration][fuzz]") {
            const UiDocumentSchemaVersion legacy{1, 0};
            const auto source = MakeDocument(legacy);
            const auto bytes = SerializeUiDocument(source).Value();
            const UiDocumentMigrationStep valid{legacy, CurrentUiDocumentSchemaVersion, &UpgradeToCurrent};
            for (std::uint16_t minor = 0; minor < 48; ++minor) {
                CAPTURE(minor);
                const UiDocumentSchemaVersion candidateVersion{1, minor};
                const UiDocumentMigrationStep malformed{minor % 2 == 0 ? legacy : CurrentUiDocumentSchemaVersion, candidateVersion,
                                                        minor % 3 == 0 ? nullptr : &UpgradeToCurrent};
                const std::array steps{valid, malformed};
                const auto migrated = MigrateUiDocument(source, CurrentUiDocumentSchemaVersion, steps);
                REQUIRE(migrated.HasError());
                CHECK_FALSE(migrated.ErrorValue().code.Value().empty());
            }
            CHECK(SerializeUiDocument(source).Value() == bytes);
            CHECK(MigrateUiDocument(source, CurrentUiDocumentSchemaVersion, std::array{valid}).HasValue());
        }

        TEST_CASE("Runtime UI document migration is explicit, bounded, and detached", "[runtime_ui][document][serialization][migration]") {
            const auto source = MakeDocument({1, 0});
            const auto encoded = SerializeUiDocument(source);
            REQUIRE(encoded.HasValue());
            const auto parsed = DeserializeUiDocument(encoded.Value());
            REQUIRE(parsed.HasValue());
            const std::array steps{UiDocumentMigrationStep{{1, 0}, CurrentUiDocumentSchemaVersion, &UpgradeToCurrent}};
            const auto migrated = MigrateUiDocument(parsed.Value(), CurrentUiDocumentSchemaVersion, steps);
            REQUIRE(migrated.HasValue());
            REQUIRE(migrated.Value().SchemaVersion() == CurrentUiDocumentSchemaVersion);
            REQUIRE(std::ranges::equal(migrated.Value().Elements(), source.Elements()));
            const UiDocumentSchemaVersion legacyVersion{1, 0};
            REQUIRE(parsed.Value().SchemaVersion() == legacyVersion);
            REQUIRE(MigrateUiDocument(parsed.Value(), CurrentUiDocumentSchemaVersion, {}).HasError());
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
