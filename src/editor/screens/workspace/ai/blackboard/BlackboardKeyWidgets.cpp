#include "BlackboardKeyWidgets.h"

#include "BlackboardScalarInput.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/LocalizedGui.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <variant>

namespace Horo::Editor {
    namespace {
        constexpr GuiLocalizationScope BlackboardText{"workspace.blackboard"};

        /** @brief Renders a typed enum using an exhaustive locale label array. */
        template <class Enum, std::size_t Count>
        bool DrawChoice(const BlackboardFieldControls &fields, const char *label, Enum &value, const std::array<const char *, Count> &keys,
                        bool enabled) {
            static_assert(Count == static_cast<std::size_t>(Enum::Count));
            fields.Caption(label);
            if (!enabled) {
                fields.Caption(keys[static_cast<std::size_t>(value)]);
                return false;
            }
            std::array<const char *, Count> labels;
            for (std::size_t index = 0; index < Count; ++index)
                labels[index] = fields.Text(keys[index]).c_str();
            int index = static_cast<int>(value);
            if (!Ui::ComboControl(label, &index, labels.data(), static_cast<int>(labels.size()), fields.fonts))
                return false;
            value = static_cast<Enum>(index);
            return true;
        }

        enum class BooleanDefault : std::uint8_t {
            Absent,
            False,
            True,
            Count
        };

        /** @brief Returns the incoming scalar Boolean if supplied by the admitted descriptor. */
        std::optional<bool> ReadBooleanDefault(const AI::BlackboardKeyDescriptor &current) {
            const auto *scalar = current.defaultValue ? std::get_if<AI::BlackboardScalarValue>(&*current.defaultValue) : nullptr;
            if (const auto *value = scalar ? std::get_if<bool>(scalar) : nullptr)
                return *value;
            return std::nullopt;
        }

        /** @brief Edits a Boolean default and its presence in one typed operation. */
        void DrawBooleanDefault(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current, bool draft) {
            const auto existing = ReadBooleanDefault(current);
            auto selection = BooleanDefault::Absent;
            if (existing)
                selection = *existing ? BooleanDefault::True : BooleanDefault::False;
            if (!DrawChoice(fields, "default_value", selection, std::to_array({"default_none", "value_false", "value_true"}), draft))
                return;
            if (selection == BooleanDefault::Absent)
                current.defaultValue.reset();
            else
                current.defaultValue = AI::BlackboardScalarValue{selection == BooleanDefault::True};
        }

        /** @brief Keeps incomplete or non-finite text local until a complete numeric replacement is applied. */
        void DrawNumericDefault(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current, std::string &text,
                                bool draft) {
            fields.Caption("default_value");
            if (!draft) {
                if (current.defaultValue)
                    fields.Label(text);
                else
                    fields.Caption("default_none");
                return;
            }
            constexpr std::size_t MaximumNumericTextBytes = 64;
            const bool submitted = fields.Input("BlackboardNumericDefault", text, MaximumNumericTextBytes + 1);
            const auto candidate = ReadBlackboardNumericDefault(current.kind, text);
            const bool apply = fields.Button("apply_default", candidate.has_value()) || submitted;
            if (apply && candidate)
                current.defaultValue = *candidate;
            if (!text.empty() && !candidate)
                Ui::ErrorText(fields.Text("default_invalid").c_str(), fields.fonts);
            if (fields.Button("clear_default", current.defaultValue.has_value())) {
                current.defaultValue.reset();
                text.clear();
            }
        }

        /** @brief Shows an admitted coordinate without truncating its signed millimeter values. */
        void DrawStoredCoordinateDefault(const BlackboardFieldControls &fields, const AI::BlackboardKeyDescriptor &current) {
            const auto *coordinate = BlackboardDefaultCoordinate(current.defaultValue);
            if (!coordinate) {
                fields.Caption("default_none");
                return;
            }
            const auto axes = coordinate->Millimeters();
            std::array<char, 64> text{};
            const auto output = std::format_to_n(text.data(), text.size(), "{}, {}, {}", axes[0], axes[1], axes[2]);
            fields.Label({text.data(), static_cast<std::size_t>(output.out - text.data())});
        }

        /** @brief Applies all three exact axes together or retains the previous default. */
        void DrawCoordinateDefault(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current,
                                   std::array<std::string, 3> &text, const bool draft) {
            fields.Caption("default_coordinate");
            if (!draft) {
                DrawStoredCoordinateDefault(fields, current);
                return;
            }
            constexpr std::array labels{"default_coordinate_x", "default_coordinate_y", "default_coordinate_z"};
            constexpr std::array ids{"BlackboardCoordinateDefaultX", "BlackboardCoordinateDefaultY", "BlackboardCoordinateDefaultZ"};
            constexpr std::size_t SignedMillimeterInputCapacity = 21;
            bool submitted = false;
            for (std::size_t index = 0; index < text.size(); ++index) {
                fields.Caption(labels[index]);
                submitted = fields.Input(ids[index], text[index], SignedMillimeterInputCapacity) || submitted;
            }
            const auto coordinate = ReadBlackboardCoordinateDefault(text);
            if ((fields.Button("apply_default", coordinate.has_value()) || submitted) && coordinate)
                current.defaultValue = AI::BlackboardScalarValue{*coordinate};
            if (!coordinate && std::ranges::any_of(text, [](const auto &axis) {
                return !axis.empty();
            }))
                Ui::ErrorText(fields.Text("default_coordinate_invalid").c_str(), fields.fonts);
            if (fields.Button("clear_default", current.defaultValue.has_value())) {
                current.defaultValue.reset();
                text = {};
            }
        }

        /** @brief Edits the active Boolean prefix and appends only within the authored and inline capacities. */
        void DrawBooleanCollectionItems(const BlackboardFieldControls &fields, AI::BlackboardCollectionValue &collection,
                                        std::size_t capacity, bool draft) {
            const auto &label = fields.Text("collection_default_item");
            for (std::size_t index = 0; index < std::min(collection.count, collection.elements.size()); ++index) {
                auto *value = std::get_if<bool>(&collection.elements[index]);
                if (!value)
                    continue;
                if (draft) {
                    ImGui::PushID(static_cast<int>(index));
                    static_cast<void>(Ui::CheckboxControl(label.c_str(), value, fields.fonts));
                    ImGui::PopID();
                } else {
                    fields.Caption(*value ? "value_true" : "value_false");
                }
            }
            const auto canAppend = collection.count < std::min(capacity, collection.elements.size());
            if (draft && fields.Button("add_default_element", canAppend)) {
                collection.elements[collection.count] = false;
                ++collection.count;
            }
        }

        /** @brief Authors an explicit empty collection and preserves values without a typed element control. */
        void DrawCollectionDefault(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current, bool draft) {
            if (!current.defaultValue) {
                fields.Caption("default_none");
                if (draft && fields.Button("use_empty_collection_default", true))
                    current.defaultValue = AI::BlackboardCollectionValue{.elementKind = current.kind};
                return;
            }
            auto *collection = std::get_if<AI::BlackboardCollectionValue>(&*current.defaultValue);
            fields.Caption(collection && collection->count == 0 ? "empty_collection_default" : "default_set");
            if (collection && current.kind == AI::BlackboardValueKind::Boolean && collection->elementKind == current.kind)
                DrawBooleanCollectionItems(fields, *collection, current.maximumCollectionElements, draft);
            if (draft && fields.Button("clear_default", true))
                current.defaultValue.reset();
        }

        /** @brief Selects the typed default control and preserves other admitted values. */
        void DrawDefaultField(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current, std::string &text,
                              std::array<std::string, 3> &coordinate, bool draft) {
            using enum AI::BlackboardValueKind;
            if (current.cardinality == AI::BlackboardValueCardinality::Collection) {
                DrawCollectionDefault(fields, current, draft);
                return;
            }
            if (current.cardinality == AI::BlackboardValueCardinality::Scalar) {
                if (current.kind == Boolean) {
                    DrawBooleanDefault(fields, current, draft);
                    return;
                }
                if (current.kind == SignedInteger || current.kind == Scalar) {
                    DrawNumericDefault(fields, current, text, draft);
                    return;
                }
                if (current.kind == WorldCoordinate) {
                    DrawCoordinateDefault(fields, current, coordinate, draft);
                    return;
                }
            }
            fields.Caption(current.defaultValue ? "default_set" : "default_none");
            if (draft && fields.Button("clear_default", current.defaultValue.has_value()))
                current.defaultValue.reset();
        }

        /** @brief Bounds capacity without truncating an existing collection default. */
        void DrawCollectionCapacity(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current, bool draft) {
            if (current.cardinality != AI::BlackboardValueCardinality::Collection)
                return;
            fields.Caption("collection_capacity");
            const auto capacity = static_cast<int>(current.maximumCollectionElements);
            if (!draft) {
                fields.Label(std::to_string(capacity));
                return;
            }
            const auto *initial = current.defaultValue ? std::get_if<AI::BlackboardCollectionValue>(&*current.defaultValue) : nullptr;
            const auto minimum = initial ? std::max(1, static_cast<int>(initial->count)) : 1;
            constexpr int maximum = static_cast<int>(AI::MaximumBlackboardCollectionElements);
            if (minimum == maximum) {
                fields.Label(std::to_string(capacity));
                return;
            }
            static const auto labels = [] {
                std::array<std::string, AI::MaximumBlackboardCollectionElements> result;
                for (std::size_t index = 0; index < result.size(); ++index)
                    result[index] = std::to_string(index + 1);
                return result;
            }();
            const Ui::ComboItemSource choices{.label = [minimum](int index) {
                return labels[static_cast<std::size_t>(index + minimum - 1)].c_str();
            }};
            int selection = capacity - minimum;
            if (Ui::ComboControl("BlackboardCollectionCapacity", &selection, maximum - minimum + 1, choices, fields.fonts))
                current.maximumCollectionElements = static_cast<std::size_t>(selection + minimum);
        }
    }  // namespace

    /** @copydoc BlackboardFieldControls::Text */
    const std::string &BlackboardFieldControls::Text(const char *key) const {
        return BlackboardText.Text(localization, key);
    }

    /** @copydoc BlackboardFieldControls::Label */
    void BlackboardFieldControls::Label(std::string_view text) const {
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text, Theme::Text(), fonts);
    }

    /** @copydoc BlackboardFieldControls::Caption */
    void BlackboardFieldControls::Caption(const char *key) const {
        Label(Text(key));
    }

    /** @copydoc BlackboardFieldControls::Input */
    bool BlackboardFieldControls::Input(const char *id, std::string &value, std::size_t capacity) const {
        const bool submitted = Ui::InputTextControl(id, value, capacity, fonts, {.submitOnEnter = true});
        textInputOwned = textInputOwned || ImGui::IsItemActive();
        return submitted;
    }

    /** @copydoc BlackboardFieldControls::Button */
    bool BlackboardFieldControls::Button(const char *key, bool enabled) const {
        return Ui::Button({.label = Text(key).c_str(),
                           .variant = Ui::ButtonVariant::Secondary,
                           .enabled = enabled,
                           .font = fonts.sans,
                           .style = {.width = Ui::StyleWidth::FillAvailable}});
    }

    /** @copydoc DrawBlackboardKeyFields */
    void DrawBlackboardKeyFields(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &key, std::string &numericDefault,
                                 std::array<std::string, 3> &coordinateDefault, bool editable) {
        const bool typeChanged =
            DrawChoice(fields, "type", key.kind, std::to_array({"bool", "integer", "scalar", "entity", "asset", "coordinate"}), editable);
        const bool shapeChanged = DrawChoice(fields, "shape", key.cardinality, std::to_array({"single", "collection"}), editable);
        if (shapeChanged)
            key.maximumCollectionElements =
                key.cardinality == AI::BlackboardValueCardinality::Scalar ? 1 : AI::MaximumBlackboardCollectionElements;
        static_cast<void>(DrawChoice(fields, "access", key.access, std::to_array({"read_only", "read_write"}), editable));
        static_cast<void>(DrawChoice(fields, "presence", key.presence, std::to_array({"required", "optional"}), editable));
        if (typeChanged || shapeChanged) {
            key.defaultValue.reset();
            numericDefault.clear();
            coordinateDefault = {};
        } else {
            DrawCollectionCapacity(fields, key, editable);
            DrawDefaultField(fields, key, numericDefault, coordinateDefault, editable);
        }
    }
}  // namespace Horo::Editor
