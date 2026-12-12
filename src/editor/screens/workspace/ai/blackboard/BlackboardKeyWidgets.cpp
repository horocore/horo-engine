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

        /** @brief Carries a complete typed candidate and an explicit Enter submission. */
        struct DefaultFieldInput final {
            std::optional<AI::BlackboardScalarValue> candidate;
            bool submitted{};
        };

        /** @brief Reads bounded integer or finite double text without changing the last admitted value. */
        DefaultFieldInput DrawNumericDefaultInput(const BlackboardFieldControls &fields, AI::BlackboardValueKind kind, std::string &text) {
            constexpr std::size_t MaximumNumericTextBytes = 64;
            const bool submitted = fields.Input("BlackboardNumericDefault", text, MaximumNumericTextBytes + 1);
            const auto candidate = ReadBlackboardNumericDefault(kind, text);
            if (!text.empty() && !candidate)
                Ui::ErrorText(fields.Text("default_invalid").c_str(), fields.fonts);
            return {candidate, submitted};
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
            const auto [candidate, submitted] = DrawNumericDefaultInput(fields, current.kind, text);
            const bool apply = fields.Button("apply_default", candidate.has_value()) || submitted;
            if (apply && candidate)
                current.defaultValue = *candidate;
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

        /** @brief Reads all three signed millimeter axes as one exact coordinate candidate. */
        DefaultFieldInput DrawCoordinateDefaultInput(const BlackboardFieldControls &fields, std::array<std::string, 3> &text) {
            fields.Caption("default_coordinate");
            constexpr std::array labels{"default_coordinate_x", "default_coordinate_y", "default_coordinate_z"};
            constexpr std::array ids{"BlackboardCoordinateDefaultX", "BlackboardCoordinateDefaultY", "BlackboardCoordinateDefaultZ"};
            constexpr std::size_t SignedMillimeterInputCapacity = 21;
            bool submitted = false;
            for (std::size_t index = 0; index < text.size(); ++index) {
                fields.Caption(labels[index]);
                submitted = fields.Input(ids[index], text[index], SignedMillimeterInputCapacity) || submitted;
            }
            const auto coordinate = ReadBlackboardCoordinateDefault(text);
            if (!coordinate && std::ranges::any_of(text, [](const auto &axis) {
                return !axis.empty();
            }))
                Ui::ErrorText(fields.Text("default_coordinate_invalid").c_str(), fields.fonts);
            return {coordinate ? std::optional<AI::BlackboardScalarValue>{*coordinate} : std::nullopt, submitted};
        }

        /** @brief Applies all three exact axes together or retains the previous default. */
        void DrawCoordinateDefault(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current,
                                   std::array<std::string, 3> &text, const bool draft) {
            if (!draft) {
                fields.Caption("default_coordinate");
                DrawStoredCoordinateDefault(fields, current);
                return;
            }
            const auto [candidate, submitted] = DrawCoordinateDefaultInput(fields, text);
            if ((fields.Button("apply_default", candidate.has_value()) || submitted) && candidate)
                current.defaultValue = *candidate;
            if (fields.Button("clear_default", current.defaultValue.has_value())) {
                current.defaultValue.reset();
                text = {};
            }
        }

        /** @brief Removes one exact active item while preserving the ordered prefix and explicit default presence. */
        void RemoveCollectionItem(AI::BlackboardCollectionValue &collection, std::size_t index) {
            const auto first = collection.elements.begin() + static_cast<std::ptrdiff_t>(index);
            const auto end = collection.elements.begin() + static_cast<std::ptrdiff_t>(collection.count);
            std::move(first + 1, end, first);
            collection.elements[--collection.count] = false;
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
                    ImGui::SameLine();
                    const bool remove = fields.Button("remove_default_element");
                    ImGui::PopID();
                    if (remove) {
                        RemoveCollectionItem(collection, index);
                        break;
                    }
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

        /** @brief Shares bounded ordinal labels between the collection capacity and selected-item controls. */
        const auto &CollectionOrdinalLabels() {
            static const auto labels = [] {
                std::array<std::string, AI::MaximumBlackboardCollectionElements> result;
                for (std::size_t index = 0; index < result.size(); ++index)
                    result[index] = std::to_string(index + 1);
                return result;
            }();
            return labels;
        }

        /** @brief Rehydrates the one bounded input buffer when the exact selected item changes. */
        void SelectCollectionItem(const AI::BlackboardCollectionValue &collection, std::optional<std::size_t> item,
                                  std::optional<std::size_t> &selected, std::string &numeric, std::array<std::string, 3> &coordinate) {
            selected = item;
            numeric = item ? BlackboardNumericDefaultText(collection.elements[*item]) : std::string{};
            const auto *position = item ? std::get_if<Math::WorldCoordinate64>(&collection.elements[*item]) : nullptr;
            coordinate = BlackboardCoordinateDefaultText(position);
        }

        /** @brief Applies one exact primitive candidate to a live index or appends within both capacities. */
        void DrawTypedCollectionItems(const BlackboardFieldControls &fields, AI::BlackboardCollectionValue &collection,
                                      std::size_t capacity, std::string &numeric, std::array<std::string, 3> &coordinate,
                                      std::optional<std::size_t> &selected) {
            const auto count = collection.count;
            const auto canAppend = count < std::min(capacity, collection.elements.size());
            if (count == 0 && !canAppend)
                return;
            if (selected && *selected >= count)
                SelectCollectionItem(collection, std::nullopt, selected, numeric, coordinate);
            if (!selected && !canAppend)
                SelectCollectionItem(collection, count - 1, selected, numeric, coordinate);
            fields.Caption("collection_default_item");
            const auto &newItem = fields.Text("new_default_element");
            const auto &labels = CollectionOrdinalLabels();
            const Ui::ComboItemSource choices{.label = [&](int row) {
                const auto index = static_cast<std::size_t>(row);
                return index == count ? newItem.c_str() : labels[index].c_str();
            }};
            int row = static_cast<int>(selected.value_or(count));
            if (Ui::ComboControl("BlackboardCollectionDefaultItem", &row, static_cast<int>(count) + (canAppend ? 1 : 0), choices,
                                 fields.fonts)) {
                const auto index = static_cast<std::size_t>(row);
                SelectCollectionItem(collection, index < count ? std::optional{index} : std::nullopt, selected, numeric, coordinate);
            }
            const auto [candidate, submitted] = collection.elementKind == AI::BlackboardValueKind::WorldCoordinate
                                                    ? DrawCoordinateDefaultInput(fields, coordinate)
                                                    : DrawNumericDefaultInput(fields, collection.elementKind, numeric);
            const bool applicable = candidate && (selected || canAppend);
            if ((fields.Button(selected ? "apply_default" : "add_default_element", applicable) || submitted) && applicable) {
                collection.elements[selected.value_or(count)] = *candidate;
                if (!selected) {
                    ++collection.count;
                    SelectCollectionItem(collection, count, selected, numeric, coordinate);
                }
            }
            if (selected && fields.Button("remove_default_element")) {
                RemoveCollectionItem(collection, *selected);
                const auto remaining = collection.count;
                SelectCollectionItem(collection, remaining > 0 ? std::optional{std::min(*selected, remaining - 1)} : std::nullopt, selected,
                                     numeric, coordinate);
            }
        }

        /** @brief Authors an explicit empty collection and preserves values without a typed element control. */
        void DrawCollectionDefault(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current, std::string &numeric,
                                   std::array<std::string, 3> &coordinate, std::optional<std::size_t> &selected, bool draft) {
            if (!current.defaultValue) {
                fields.Caption("default_none");
                if (draft && fields.Button("use_empty_collection_default", true))
                    current.defaultValue = AI::BlackboardCollectionValue{.elementKind = current.kind};
                return;
            }
            auto *collection = std::get_if<AI::BlackboardCollectionValue>(&*current.defaultValue);
            fields.Caption(collection && collection->count == 0 ? "empty_collection_default" : "default_set");
            if (collection && collection->count <= collection->elements.size() && collection->elementKind == current.kind) {
                using enum AI::BlackboardValueKind;
                if (current.kind == Boolean)
                    DrawBooleanCollectionItems(fields, *collection, current.maximumCollectionElements, draft);
                else if (draft && (current.kind == SignedInteger || current.kind == Scalar || current.kind == WorldCoordinate))
                    DrawTypedCollectionItems(fields, *collection, current.maximumCollectionElements, numeric, coordinate, selected);
            }
            if (draft && fields.Button("clear_default", true)) {
                current.defaultValue.reset();
                selected.reset();
                numeric.clear();
                coordinate = {};
            }
        }

        /** @brief Selects the typed default control and preserves other admitted values. */
        void DrawDefaultField(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &current, std::string &text,
                              std::array<std::string, 3> &coordinate, std::optional<std::size_t> &selected, bool draft) {
            using enum AI::BlackboardValueKind;
            if (current.cardinality == AI::BlackboardValueCardinality::Collection) {
                DrawCollectionDefault(fields, current, text, coordinate, selected, draft);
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
            const auto &labels = CollectionOrdinalLabels();
            const Ui::ComboItemSource choices{.label = [&labels, minimum](int index) {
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
                                 std::array<std::string, 3> &coordinateDefault, std::optional<std::size_t> &collectionDefaultItem,
                                 bool editable) {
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
            collectionDefaultItem.reset();
        } else {
            DrawCollectionCapacity(fields, key, editable);
            DrawDefaultField(fields, key, numericDefault, coordinateDefault, collectionDefaultItem, editable);
        }
    }
}  // namespace Horo::Editor
