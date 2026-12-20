#pragma once

#include "Horo/Runtime/Ui/UiDocumentSerialization.h"

#include <cstdint>
#include <nlohmann/json.hpp>

namespace Horo::Runtime::Ui::SerializationInternal {
    using Json = nlohmann::json;
    using OrderedJson = nlohmann::ordered_json;

    [[nodiscard]] bool IsSupportedVersion(UiDocumentSchemaVersion version) noexcept;

    [[nodiscard]] std::string EncodeUiId(const SerializedUiId &bytes);

    [[nodiscard]] Result<double> ReadFiniteNumber(const Json &value);

    /** @brief Reads a signed integer without narrowing an unsigned JSON magnitude outside the signed range. */
    [[nodiscard]] Result<std::int64_t> ReadSignedInteger(const Json &value, const ErrorCodeDescriptor &invalid);

    template <typename Integer> [[nodiscard]] Result<Integer> ReadUnsigned(const Json &value);

    template <typename Id> [[nodiscard]] Result<Id> DecodeUiId(const Json &value);

    template <typename Id> [[nodiscard]] OrderedJson EncodeUiId(const Id id) {
        return EncodeUiId(id.Bytes());
    }

    [[nodiscard]] OrderedJson EncodeCanvas(const UiCanvasDescriptor &canvas);
    [[nodiscard]] OrderedJson EncodeElement(const UiDocumentElement &element);
    [[nodiscard]] OrderedJson EncodeLocalizedText(const UiLocalizedText &text);
    [[nodiscard]] OrderedJson EncodeLocalizedAsset(const UiLocalizedAssetReference &reference);
    [[nodiscard]] OrderedJson EncodeDependency(const UiAssetDependency &dependency);
    [[nodiscard]] OrderedJson EncodeRoute(const UiRouteMetadata &route);

    [[nodiscard]] Result<UiCanvasDescriptor> DecodeCanvas(const Json &value);
    [[nodiscard]] Result<UiDocumentElement> DecodeElement(const Json &value, const UiDocumentSerializationLimits &limits);
    [[nodiscard]] Result<UiLocalizedText> DecodeLocalizedText(const Json &value, const UiDocumentSerializationLimits &limits);
    [[nodiscard]] Result<UiLocalizedAssetReference> DecodeLocalizedAsset(const Json &value, const UiDocumentSerializationLimits &limits);
    [[nodiscard]] Result<UiAssetDependency> DecodeDependency(const Json &value, const UiDocumentSerializationLimits &limits);
    [[nodiscard]] Result<UiRouteMetadata> DecodeRoute(const Json &value, const UiDocumentSerializationLimits &limits);
    [[nodiscard]] Result<Json> ParseJson(std::string_view source, const UiDocumentSerializationLimits &limits);
    /** @brief Parse a bounded cooked profile array using the same UTF-8, duplicate and depth policy as document objects. */
    [[nodiscard]] Result<Json> ParseJsonArray(std::string_view source, const UiDocumentSerializationLimits &limits);
}  // namespace Horo::Runtime::Ui::SerializationInternal
