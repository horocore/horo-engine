#include "Horo/Runtime/Ui/UiDocumentSerialization.h"
#include "UiPresets.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>

namespace {
    using namespace Horo::Runtime::Ui;
    using namespace Horo::Examples::UiPresets;

    template <class T> T PresetId(std::uint8_t marker) {
        SerializedUiId bytes{};
        bytes.back() = marker;
        return T::Create(bytes).Value();
    }

    TEST_CASE("Reference UI presets retain accessible labels and focus through source and cook", "[runtime_ui][presets]") {
        const std::array<std::span<const Row>, 8> presets{MainMenu, PauseMenu, Hud, HealthBar, Dialogue, Loading, Prompt, SettingsForm};
        const std::array ids{PresetId<UiElementId>(3), PresetId<UiElementId>(4), PresetId<UiElementId>(5), PresetId<UiElementId>(6)};
        for (const auto rows : presets) {
            CAPTURE(rows.front().key);
            auto document = Create(PresetId<UiDocumentId>(1), PresetId<UiCanvasId>(2), std::span{ids}.first(rows.size() + 1), rows);
            REQUIRE(document.HasValue());
            auto source = SerializeUiDocument(document.Value());
            REQUIRE(source.HasValue());
            auto loaded = DeserializeUiDocument(source.Value());
            REQUIRE(loaded.HasValue());
            auto cooked = CookedUiDocument::Cook(loaded.Value());
            REQUIRE(cooked.HasValue());
            auto decoded = CookedUiDocument::Decode(cooked.Value().Payload());
            REQUIRE(decoded.HasValue());
            const auto elements = decoded.Value().Elements();
            REQUIRE(std::ranges::equal(elements, document.Value().Elements()));
            REQUIRE(elements.size() == rows.size() + 1);
            for (std::size_t index = 0; index < rows.size(); ++index) {
                const auto &element = elements[index + 1];
                REQUIRE(element.parent == ids.front());
                REQUIRE(element.presentation.has_value());
                const auto &presentation = *element.presentation;
                REQUIRE(presentation.accessibility.has_value());
                REQUIRE(presentation.accessibility->name.has_value());
                CHECK(presentation.accessibility->name->FallbackText() == rows[index].fallback);
                CHECK(presentation.accessibility->role == rows[index].role);
                CHECK(presentation.state.focusable ==
                      (rows[index].kind != UiElementKind::Text && rows[index].kind != UiElementKind::ProgressBar));
                if (rows[index].kind == UiElementKind::Text)
                    CHECK(presentation.localizedText == presentation.accessibility->name);
            }
        }
    }

    TEST_CASE("Preset creation rejects incomplete or duplicate project identities", "[runtime_ui][presets]") {
        const auto root = PresetId<UiElementId>(3);
        const auto document = PresetId<UiDocumentId>(1);
        const auto canvas = PresetId<UiCanvasId>(2);
        CHECK(Create(document, canvas, std::array{root}, HealthBar).HasError());
        CHECK(Create(document, canvas, std::array{root, root}, HealthBar).HasError());
    }
}  // namespace
