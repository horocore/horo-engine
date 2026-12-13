#include "Horo/Runtime/Ui/UiDocument.h"
#include "UiDocumentCookPresentation.h"
#include "UiDocumentSerializationInternal.h"
#include "UiPresentationProfileCodec.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <new>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        constexpr std::array<std::uint8_t, 8> CookedMagic{'H', 'O', 'R', 'O', 'U', 'I', 'C', '\0'};

        // One canonical record includes at most 64 variants, each with a 63-byte locale and a stable asset ID.
        constexpr std::size_t MaximumLocalizedAssetRecordBytes = 16U * 1024U;

        template <typename T = void> [[nodiscard]] Result<T> Failure(const ErrorCodeDescriptor &descriptor) {
            return Result<T>::Failure(MakeError(descriptor));
        }

        [[nodiscard]] bool IsSupportedSchema(const UiDocumentSchemaVersion version) noexcept {
            return version.major != 0 && version.major == CurrentUiDocumentSchemaVersion.major &&
                   version.minor <= CurrentUiDocumentSchemaVersion.minor;
        }

        class CookedWriter final {
        public:
            explicit CookedWriter(const std::size_t limit) : limit_(limit) {}

            [[nodiscard]] bool Byte(const std::uint8_t value) {
                if (!CanAppend(1))
                    return false;
                bytes_.push_back(value);
                return true;
            }

            [[nodiscard]] bool U16(const std::uint16_t value) {
                return Byte(static_cast<std::uint8_t>(value & 0xFFU)) && Byte(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
            }

            [[nodiscard]] bool U32(const std::uint32_t value) {
                return Byte(static_cast<std::uint8_t>(value & 0xFFU)) && Byte(static_cast<std::uint8_t>((value >> 8U) & 0xFFU)) &&
                       Byte(static_cast<std::uint8_t>((value >> 16U) & 0xFFU)) && Byte(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
            }

            [[nodiscard]] bool U64(const std::uint64_t value) {
                for (std::uint32_t shift = 0; shift < 64; shift += 8)
                    if (!Byte(static_cast<std::uint8_t>((value >> shift) & 0xFFU)))
                        return false;
                return true;
            }

            [[nodiscard]] bool Bytes(const std::span<const std::uint8_t> bytes) {
                if (!CanAppend(bytes.size()))
                    return false;
                bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
                return true;
            }

            [[nodiscard]] bool Text(const std::string_view value, const std::size_t maximumBytes) {
                if (value.size() > maximumBytes || value.size() > std::numeric_limits<std::uint32_t>::max() ||
                    !U32(static_cast<std::uint32_t>(value.size())))
                    return false;
                return Bytes(std::span{reinterpret_cast<const std::uint8_t *>(value.data()), value.size()});
            }

            [[nodiscard]] std::vector<std::uint8_t> Take() && noexcept {
                return std::move(bytes_);
            }

        private:
            [[nodiscard]] bool CanAppend(const std::size_t count) const noexcept {
                return count <= limit_ && bytes_.size() <= limit_ - count;
            }

            std::size_t limit_;
            std::vector<std::uint8_t> bytes_;
        };

        template <typename Id> [[nodiscard]] bool WriteId(CookedWriter &writer, const Id &id) {
            return writer.Bytes(id.Bytes());
        }

        [[nodiscard]] bool WriteType(CookedWriter &writer, const Assets::AssetTypeId &type, const std::size_t maximumTextBytes) {
            return writer.Text(type.Value(), maximumTextBytes);
        }

        [[nodiscard]] bool WriteReference(CookedWriter &writer, const UiReference &reference, const std::size_t maximumTextBytes) {
            return writer.Byte(static_cast<std::uint8_t>(reference.kind)) && WriteId(writer, reference.element) &&
                   WriteId(writer, reference.canvas) && WriteId(writer, reference.document) && WriteId(writer, reference.asset) &&
                   WriteType(writer, reference.expectedAssetType, maximumTextBytes);
        }

        [[nodiscard]] bool WriteProperty(CookedWriter &writer, const UiTypedProperty &property, const std::size_t maximumTextBytes) {
            if (!writer.Text(property.key, maximumTextBytes))
                return false;
            bool written = true;
            std::visit([&](const auto &value) {
                using Value = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<Value, bool>) {
                    written = writer.Byte(0) && writer.Byte(value ? 1 : 0);
                } else if constexpr (std::is_same_v<Value, std::int64_t>) {
                    written = writer.Byte(1) && writer.U64(std::bit_cast<std::uint64_t>(value));
                } else if constexpr (std::is_same_v<Value, double>) {
                    written = writer.Byte(2) && writer.U64(std::bit_cast<std::uint64_t>(value));
                } else if constexpr (std::is_same_v<Value, std::string>) {
                    written = writer.Byte(3) && writer.Text(value, maximumTextBytes);
                } else if constexpr (std::is_same_v<Value, UiReference>) {
                    written = writer.Byte(4) && WriteReference(writer, value, maximumTextBytes);
                }
            }, property.value);
            return written;
        }

        [[nodiscard]] Result<void> ValidateEncodeLimits(const UiDocument &document, const UiDocumentCookLimits &limits) {
            if (!limits.IsValid() || !IsSupportedSchema(document.SchemaVersion()) || document.Canvases().size() > limits.maximumCanvases ||
                document.Elements().size() > limits.maximumElements || document.Dependencies().size() > limits.maximumDependencies ||
                document.Routes().size() > limits.maximumRoutes)
                return Failure(UiErrors::CapacityExceeded);
            if (document.Canvases().size() > std::numeric_limits<std::uint32_t>::max() ||
                document.Elements().size() > std::numeric_limits<std::uint32_t>::max() ||
                document.Dependencies().size() > std::numeric_limits<std::uint32_t>::max() ||
                document.Routes().size() > std::numeric_limits<std::uint32_t>::max())
                return Failure(UiErrors::CapacityExceeded);
            for (const UiDocumentElement &element : document.Elements()) {
                if (element.properties.size() > limits.maximumPropertiesPerElement ||
                    element.references.size() > limits.maximumReferencesPerElement)
                    return Failure(UiErrors::CapacityExceeded);
                for (const UiTypedProperty &property : element.properties) {
                    if (property.key.size() > limits.maximumTextBytes)
                        return Failure(UiErrors::CapacityExceeded);
                    if (const auto *text = std::get_if<std::string>(&property.value);
                        text != nullptr && text->size() > limits.maximumTextBytes)
                        return Failure(UiErrors::CapacityExceeded);
                    if (const auto *reference = std::get_if<UiReference>(&property.value);
                        reference != nullptr && reference->expectedAssetType.Value().size() > limits.maximumTextBytes)
                        return Failure(UiErrors::CapacityExceeded);
                }
            }
            return Result<void>::Success();
        }

        [[nodiscard]] bool WriteDocumentHeader(CookedWriter &writer, const UiDocument &document) {
            const auto version =
                document.LocalizedAssets().empty() ? BaseCookedUiDocumentFormatVersion : CurrentCookedUiDocumentFormatVersion;
            return writer.Bytes(CookedMagic) && writer.U32(version) &&
                   writer.U16(document.SchemaVersion().major) && writer.U16(document.SchemaVersion().minor) &&
                   WriteId(writer, document.Id()) && writer.U64(document.Revision().Value()) &&
                   writer.U32(static_cast<std::uint32_t>(document.Canvases().size())) &&
                   writer.U32(static_cast<std::uint32_t>(document.Elements().size())) &&
                   writer.U32(static_cast<std::uint32_t>(document.Dependencies().size())) &&
                   writer.U32(static_cast<std::uint32_t>(document.Routes().size()));
        }

        [[nodiscard]] bool WriteElements(CookedWriter &writer, const UiDocument &document, const std::size_t maximumTextBytes) {
            for (const UiDocumentElement &element : document.Elements()) {
                if (!WriteId(writer, element.id) || !WriteId(writer, element.parent) ||
                    !WriteType(writer, element.type, maximumTextBytes) ||
                    !writer.U32(static_cast<std::uint32_t>(element.properties.size())) ||
                    !writer.U32(static_cast<std::uint32_t>(element.references.size())))
                    return false;
                for (const UiTypedProperty &property : element.properties)
                    if (!WriteProperty(writer, property, maximumTextBytes))
                        return false;
                for (const UiReference &reference : element.references)
                    if (!WriteReference(writer, reference, maximumTextBytes))
                        return false;
                if (!CookPresentationDetail::WriteElement(writer, element.presentation))
                    return false;
            }
            return true;
        }

        [[nodiscard]] bool WriteDependencies(CookedWriter &writer, const UiDocument &document, const std::size_t maximumTextBytes) {
            for (const UiAssetDependency &dependency : document.Dependencies())
                if (!WriteId(writer, dependency.asset) || !WriteType(writer, dependency.expectedType, maximumTextBytes) ||
                    !writer.Byte(dependency.required ? 1 : 0))
                    return false;
            return true;
        }

        [[nodiscard]] bool WriteRoutes(CookedWriter &writer, const UiDocument &document) {
            for (const UiRouteMetadata &route : document.Routes())
                if (!WriteId(writer, route.id) || !writer.Byte(static_cast<std::uint8_t>(route.band)) || !writer.U32(route.order) ||
                    !writer.Byte(route.modal ? 1 : 0))
                    return false;
            return true;
        }

        [[nodiscard]] Result<std::vector<std::uint8_t>> EncodeDocument(const UiDocument &document, const UiDocumentCookLimits &limits) {
            if (const auto valid = ValidateEncodeLimits(document, limits); valid.HasError())
                return Result<std::vector<std::uint8_t>>::Failure(valid.ErrorValue());
            CookedWriter writer{limits.maximumPayloadBytes};
            if (!WriteDocumentHeader(writer, document) || !CookPresentationDetail::WriteCanvases(writer, document.Canvases()) ||
                !WriteElements(writer, document, limits.maximumTextBytes) ||
                !WriteDependencies(writer, document, limits.maximumTextBytes) || !WriteRoutes(writer, document))
                return Failure<std::vector<std::uint8_t>>(UiErrors::CapacityExceeded);
            if (const auto profiles = ProfileCodec::Encode(document.PresentationProfiles()).dump();
                !writer.Text(profiles, UiDocumentSerializationLimits::MaximumSourceBytes))
                return Failure<std::vector<std::uint8_t>>(UiErrors::CapacityExceeded);
            if (const auto bindings = document.LocalizedAssets(); !bindings.empty()) {
                if (!writer.U32(static_cast<std::uint32_t>(bindings.size())))
                    return Failure<std::vector<std::uint8_t>>(UiErrors::CapacityExceeded);
                for (const auto &binding : bindings)
                    if (!writer.Text(SerializationInternal::EncodeLocalizedAsset(binding).dump(), MaximumLocalizedAssetRecordBytes))
                        return Failure<std::vector<std::uint8_t>>(UiErrors::CapacityExceeded);
            }
            return Result<std::vector<std::uint8_t>>::Success(std::move(writer).Take());
        }

        class CookedReader final {
        public:
            explicit CookedReader(const std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

            [[nodiscard]] bool Bytes(std::span<std::uint8_t> output) {
                if (!CanRead(output.size()))
                    return false;
                std::ranges::copy(bytes_.subspan(offset_, output.size()), output.begin());
                offset_ += output.size();
                return true;
            }

            [[nodiscard]] bool Byte(std::uint8_t &value) {
                if (!CanRead(1))
                    return false;
                value = bytes_[offset_++];
                return true;
            }

            [[nodiscard]] bool U16(std::uint16_t &value) {
                std::uint8_t first{}, second{};
                if (!Byte(first) || !Byte(second))
                    return false;
                value = static_cast<std::uint16_t>(first) | (static_cast<std::uint16_t>(second) << 8U);
                return true;
            }

            [[nodiscard]] bool U32(std::uint32_t &value) {
                std::uint8_t bytes[4]{};
                if (!Bytes(bytes))
                    return false;
                value = static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8U) |
                        (static_cast<std::uint32_t>(bytes[2]) << 16U) | (static_cast<std::uint32_t>(bytes[3]) << 24U);
                return true;
            }

            [[nodiscard]] bool U64(std::uint64_t &value) {
                std::uint8_t bytes[8]{};
                if (!Bytes(bytes))
                    return false;
                value = 0;
                for (std::uint32_t shift = 0; shift < 64; shift += 8)
                    value |= static_cast<std::uint64_t>(bytes[shift / 8]) << shift;
                return true;
            }

            [[nodiscard]] Result<std::string> Text(const std::size_t maximumBytes) {
                std::uint32_t length{};
                if (!U32(length) || length > maximumBytes || !CanRead(length))
                    return Failure<std::string>(UiErrors::CookedPayloadMalformed);
                std::string value(reinterpret_cast<const char *>(bytes_.data() + offset_), length);
                offset_ += length;
                return Result<std::string>::Success(std::move(value));
            }

            [[nodiscard]] bool AtEnd() const noexcept {
                return offset_ == bytes_.size();
            }

        private:
            [[nodiscard]] bool CanRead(const std::size_t count) const noexcept {
                return count <= bytes_.size() && offset_ <= bytes_.size() - count;
            }

            std::span<const std::uint8_t> bytes_;
            std::size_t offset_{};
        };

        template <typename Id> [[nodiscard]] Result<Id> ReadId(CookedReader &reader, const bool allowZero = true) {
            SerializedUiId bytes{};
            if (!reader.Bytes(bytes))
                return Failure<Id>(UiErrors::CookedPayloadMalformed);
            if (bytes == SerializedUiId{})
                return allowZero ? Result<Id>::Success(Id{}) : Failure<Id>(UiErrors::CookedPayloadMalformed);
            if constexpr (std::is_same_v<Id, Assets::AssetId>) {
                return Result<Id>::Success(Assets::AssetId::FromBytes(bytes));
            } else {
                return Id::Create(bytes);
            }
        }

        [[nodiscard]] Result<Assets::AssetTypeId> ReadType(CookedReader &reader, const UiDocumentCookLimits &limits) {
            const auto text = reader.Text(limits.maximumTextBytes);
            if (text.HasError())
                return Result<Assets::AssetTypeId>::Failure(text.ErrorValue());
            if (text.Value().empty())
                return Result<Assets::AssetTypeId>::Success(Assets::AssetTypeId{});
            return Assets::AssetTypeId::Parse(text.Value());
        }

        [[nodiscard]] Result<UiReference> ReadReference(CookedReader &reader, const UiDocumentCookLimits &limits) {
            std::uint8_t kind{};
            if (!reader.Byte(kind))
                return Failure<UiReference>(UiErrors::CookedPayloadMalformed);
            auto element = ReadId<UiElementId>(reader);
            auto canvas = ReadId<UiCanvasId>(reader);
            auto document = ReadId<UiDocumentId>(reader);
            auto asset = ReadId<Assets::AssetId>(reader);
            auto expectedType = ReadType(reader, limits);
            if (element.HasError() || canvas.HasError() || document.HasError() || asset.HasError() || expectedType.HasError())
                return Failure<UiReference>(UiErrors::CookedPayloadMalformed);
            return Result<UiReference>::Success({static_cast<UiReferenceKind>(kind), element.Value(), canvas.Value(), document.Value(),
                                                 asset.Value(), expectedType.Value()});
        }

        [[nodiscard]] Result<UiPropertyValue> ReadPropertyValue(CookedReader &reader, const UiDocumentCookLimits &limits) {
            std::uint8_t tag{};
            if (!reader.Byte(tag))
                return Failure<UiPropertyValue>(UiErrors::CookedPayloadMalformed);
            switch (tag) {
                case 0: {
                    std::uint8_t value{};
                    if (!reader.Byte(value) || value > 1)
                        return Failure<UiPropertyValue>(UiErrors::CookedPayloadMalformed);
                    return Result<UiPropertyValue>::Success(value != 0);
                }
                case 1: {
                    std::uint64_t value{};
                    if (!reader.U64(value))
                        return Failure<UiPropertyValue>(UiErrors::CookedPayloadMalformed);
                    return Result<UiPropertyValue>::Success(std::bit_cast<std::int64_t>(value));
                }
                case 2: {
                    std::uint64_t value{};
                    if (!reader.U64(value))
                        return Failure<UiPropertyValue>(UiErrors::CookedPayloadMalformed);
                    return Result<UiPropertyValue>::Success(std::bit_cast<double>(value));
                }
                case 3: {
                    const auto value = reader.Text(limits.maximumTextBytes);
                    if (value.HasError())
                        return Result<UiPropertyValue>::Failure(value.ErrorValue());
                    return Result<UiPropertyValue>::Success(std::move(value).Value());
                }
                case 4: {
                    const auto value = ReadReference(reader, limits);
                    if (value.HasError())
                        return Result<UiPropertyValue>::Failure(value.ErrorValue());
                    return Result<UiPropertyValue>::Success(std::move(value).Value());
                }
                default:
                    return Failure<UiPropertyValue>(UiErrors::CookedPayloadMalformed);
            }
        }

        struct CookedDocumentHeader final {
            std::uint32_t formatVersion{};
            UiDocumentSchemaVersion schemaVersion;
            UiDocumentId document;
            UiDocumentRevision revision;
            std::uint32_t canvasCount{};
            std::uint32_t elementCount{};
            std::uint32_t dependencyCount{};
            std::uint32_t routeCount{};
        };

        [[nodiscard]] Result<CookedDocumentHeader> ReadDocumentHeader(CookedReader &reader, const std::span<const std::uint8_t> payload,
                                                                      const UiDocumentCookLimits &limits) {
            if (!limits.IsValid())
                return Failure<CookedDocumentHeader>(UiErrors::CapacityExceeded);
            if (payload.empty())
                return Failure<CookedDocumentHeader>(UiErrors::CookedPayloadMalformed);
            if (payload.size() > limits.maximumPayloadBytes)
                return Failure<CookedDocumentHeader>(UiErrors::CapacityExceeded);
            std::array<std::uint8_t, CookedMagic.size()> magic{};
            std::uint32_t formatVersion{};
            std::uint16_t schemaMajor{}, schemaMinor{};
            SerializedUiId documentBytes{};
            std::uint64_t revisionValue{};
            CookedDocumentHeader header;
            if (!reader.Bytes(magic) || magic != CookedMagic || !reader.U32(formatVersion))
                return Failure<CookedDocumentHeader>(UiErrors::CookedPayloadMalformed);
            if (!CookPresentationDetail::IsSupportedFormat(formatVersion))
                return Failure<CookedDocumentHeader>(UiErrors::CookedFormatUnsupported);
            header.formatVersion = formatVersion;
            if (!reader.U16(schemaMajor) || !reader.U16(schemaMinor) || !reader.Bytes(documentBytes) || !reader.U64(revisionValue) ||
                !reader.U32(header.canvasCount) || !reader.U32(header.elementCount) || !reader.U32(header.dependencyCount) ||
                !reader.U32(header.routeCount))
                return Failure<CookedDocumentHeader>(UiErrors::CookedPayloadMalformed);
            header.schemaVersion = {schemaMajor, schemaMinor};
            if (!IsSupportedSchema(header.schemaVersion))
                return Failure<CookedDocumentHeader>(UiErrors::DocumentSchemaUnsupported);
            if (documentBytes == SerializedUiId{} || revisionValue == 0 || header.canvasCount > limits.maximumCanvases ||
                header.elementCount > limits.maximumElements || header.dependencyCount > limits.maximumDependencies ||
                header.routeCount > limits.maximumRoutes)
                return Failure<CookedDocumentHeader>(documentBytes == SerializedUiId{} || revisionValue == 0
                                                         ? UiErrors::CookedPayloadMalformed
                                                         : UiErrors::CapacityExceeded);
            const auto document = UiDocumentId::Create(documentBytes);
            const auto revision = UiDocumentRevision::Create(revisionValue);
            if (document.HasError() || revision.HasError())
                return Failure<CookedDocumentHeader>(UiErrors::CookedPayloadMalformed);
            header.document = document.Value();
            header.revision = revision.Value();
            return Result<CookedDocumentHeader>::Success(std::move(header));
        }

        [[nodiscard]] Result<UiCanvasDescriptor> ReadCanvas(CookedReader &reader, const std::uint32_t formatVersion) {
            auto id = ReadId<UiCanvasId>(reader, false);
            auto root = ReadId<UiElementId>(reader, false);
            std::uint8_t renderMode{}, scaleMode{};
            std::uint32_t width{}, height{};
            if (id.HasError() || root.HasError() || !reader.Byte(renderMode) || !reader.U32(width) || !reader.U32(height) ||
                !reader.Byte(scaleMode))
                return Failure<UiCanvasDescriptor>(UiErrors::CookedPayloadMalformed);
            UiCanvasPresentationPolicy policy;
            if (formatVersion >= 2) {
                auto read = CookPresentationDetail::Read(reader);
                if (read.HasError())
                    return Result<UiCanvasDescriptor>::Failure(read.ErrorValue());
                policy = read.Value();
            }
            return Result<UiCanvasDescriptor>::Success({id.Value(),
                                                        root.Value(),
                                                        static_cast<UiRenderMode>(renderMode),
                                                        {width, height},
                                                        static_cast<UiScaleMode>(scaleMode),
                                                        policy});
        }

        [[nodiscard]] Result<UiDocumentElement> ReadElement(CookedReader &reader, const UiDocumentCookLimits &limits,
                                                            const std::uint32_t formatVersion) {
            auto id = ReadId<UiElementId>(reader, false);
            auto parent = ReadId<UiElementId>(reader);
            auto type = ReadType(reader, limits);
            std::uint32_t propertyCount{}, referenceCount{};
            if (id.HasError() || parent.HasError() || type.HasError() || !reader.U32(propertyCount) || !reader.U32(referenceCount) ||
                propertyCount > limits.maximumPropertiesPerElement || referenceCount > limits.maximumReferencesPerElement)
                return Failure<UiDocumentElement>(UiErrors::CookedPayloadMalformed);
            UiDocumentElement element{id.Value(), parent.Value(), type.Value(), {}, {}};
            element.properties.reserve(propertyCount);
            element.references.reserve(referenceCount);
            for (std::uint32_t index = 0; index < propertyCount; ++index) {
                auto key = reader.Text(limits.maximumTextBytes);
                auto value = ReadPropertyValue(reader, limits);
                if (key.HasError() || value.HasError())
                    return Failure<UiDocumentElement>(UiErrors::CookedPayloadMalformed);
                element.properties.push_back({std::move(key).Value(), std::move(value).Value()});
            }
            for (std::uint32_t index = 0; index < referenceCount; ++index) {
                auto reference = ReadReference(reader, limits);
                if (reference.HasError())
                    return Failure<UiDocumentElement>(UiErrors::CookedPayloadMalformed);
                element.references.push_back(std::move(reference).Value());
            }
            auto presentation = CookPresentationDetail::ReadElement(reader, formatVersion);
            if (presentation.HasError())
                return Result<UiDocumentElement>::Failure(presentation.ErrorValue());
            element.presentation = std::move(presentation).Value();
            return Result<UiDocumentElement>::Success(std::move(element));
        }

        [[nodiscard]] Result<UiAssetDependency> ReadDependency(CookedReader &reader, const UiDocumentCookLimits &limits) {
            auto asset = ReadId<Assets::AssetId>(reader, false);
            auto expectedType = ReadType(reader, limits);
            std::uint8_t required{};
            if (asset.HasError() || expectedType.HasError() || !reader.Byte(required) || required > 1)
                return Failure<UiAssetDependency>(UiErrors::CookedPayloadMalformed);
            return Result<UiAssetDependency>::Success({asset.Value(), expectedType.Value(), required != 0});
        }

        [[nodiscard]] Result<UiRouteMetadata> ReadRoute(CookedReader &reader) {
            auto id = ReadId<UiRouteId>(reader, false);
            std::uint8_t band{}, modal{};
            std::uint32_t order{};
            if (id.HasError() || !reader.Byte(band) || !reader.U32(order) || !reader.Byte(modal) || modal > 1)
                return Failure<UiRouteMetadata>(UiErrors::CookedPayloadMalformed);
            return Result<UiRouteMetadata>::Success({id.Value(), static_cast<UiPresentationBand>(band), order, modal != 0});
        }

        [[nodiscard]] Result<void> DecodeCanvases(CookedReader &reader, const CookedDocumentHeader &header, UiDocumentBuilder &builder) {
            for (std::uint32_t index = 0; index < header.canvasCount; ++index) {
                const auto canvas = ReadCanvas(reader, header.formatVersion);
                if (canvas.HasError() || builder.AddCanvas(canvas.Value()).HasError())
                    return Failure(UiErrors::CookedPayloadMalformed);
            }
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> DecodeElements(CookedReader &reader, const CookedDocumentHeader &header,
                                                  const UiDocumentCookLimits &limits, UiDocumentBuilder &builder) {
            for (std::uint32_t index = 0; index < header.elementCount; ++index) {
                auto element = ReadElement(reader, limits, header.formatVersion);
                if (element.HasError() || builder.AddElement(std::move(element).Value()).HasError())
                    return Failure(UiErrors::CookedPayloadMalformed);
            }
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> DecodeDependencies(CookedReader &reader, const CookedDocumentHeader &header,
                                                      const UiDocumentCookLimits &limits, UiDocumentBuilder &builder) {
            for (std::uint32_t index = 0; index < header.dependencyCount; ++index) {
                auto dependency = ReadDependency(reader, limits);
                if (dependency.HasError() || builder.RequireAsset(std::move(dependency).Value()).HasError())
                    return Failure(UiErrors::CookedPayloadMalformed);
            }
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> DecodeRoutes(CookedReader &reader, const CookedDocumentHeader &header, UiDocumentBuilder &builder) {
            for (std::uint32_t index = 0; index < header.routeCount; ++index) {
                auto route = ReadRoute(reader);
                if (route.HasError() || builder.AddRoute(std::move(route).Value()).HasError())
                    return Failure(UiErrors::CookedPayloadMalformed);
            }
            return Result<void>::Success();
        }

        /** @brief Checks canonical canvas, priority and override ordering without changing authored data. */
        [[nodiscard]] bool HasCanonicalProfileOrder(const std::span<const UiDocumentPresentationProfiles> profiles) {
            if (!std::ranges::is_sorted(profiles, {}, &UiDocumentPresentationProfiles::canvas))
                return false;
            for (const auto &table : profiles) {
                if (!std::ranges::is_sorted(table.rows, {}, &UiPresentationProfile::priority))
                    return false;
                for (const auto &row : table.rows)
                    if (!std::ranges::is_sorted(row.overrides, {}, &UiPresentationLayoutOverride::element))
                        return false;
            }
            return true;
        }

        /** @brief Decodes canonical cooked profile tables before typed builder admission. */
        [[nodiscard]] Result<void> DecodePresentationProfiles(CookedReader &reader, UiDocumentBuilder &builder) {
            auto text = reader.Text(UiDocumentSerializationLimits::MaximumSourceBytes);
            if (text.HasError())
                return Failure(UiErrors::CookedPayloadMalformed);
            auto json = SerializationInternal::ParseJsonArray(text.Value(), {});
            if (json.HasError())
                return Failure(UiErrors::CookedPayloadMalformed);
            auto profiles = ProfileCodec::Decode(json.Value());
            if (profiles.HasError())
                return Result<void>::Failure(std::move(profiles).ErrorValue());
            if (ProfileCodec::Encode(profiles.Value()).dump() != text.Value() || !HasCanonicalProfileOrder(profiles.Value()))
                return Failure(UiErrors::CookedPayloadMalformed);
            auto tables = std::move(profiles).Value();
            for (auto &table : tables)
                if (auto added = builder.AddPresentationProfiles(std::move(table)); added.HasError())
                    return added;
            return Result<void>::Success();
        }

        /** @brief Admits one bounded canonical record at a time using the authored locale and fallback rules. */
        [[nodiscard]] Result<void> DecodeLocalizedAssets(CookedReader &reader, UiDocumentBuilder &builder) {
            std::uint32_t count{};
            if (!reader.U32(count) || count == 0 || count > MaximumUiDocumentLocalizedAssets)
                return Failure(UiErrors::CookedPayloadMalformed);
            for (std::uint32_t index = 0; index < count; ++index) {
                const auto text = reader.Text(MaximumLocalizedAssetRecordBytes);
                if (text.HasError())
                    return Failure(UiErrors::CookedPayloadMalformed);
                const auto json = SerializationInternal::ParseJson(text.Value(), {});
                if (json.HasError())
                    return Failure(UiErrors::CookedPayloadMalformed);
                auto binding = SerializationInternal::DecodeLocalizedAsset(json.Value(), {});
                if (binding.HasError() || SerializationInternal::EncodeLocalizedAsset(binding.Value()).dump() != text.Value() ||
                    builder.AddLocalizedAsset(std::move(binding).Value()).HasError())
                    return Failure(UiErrors::CookedPayloadMalformed);
            }
            return Result<void>::Success();
        }

        /** @brief Rejects bindings that silently extend or strengthen the serialized dependency manifest. */
        [[nodiscard]] bool MatchesManifest(CookedReader manifest, const UiDocument &document, const std::uint32_t count,
                                           const UiDocumentCookLimits &limits) {
            if (document.Dependencies().size() != count)
                return false;
            for (const auto &dependency : document.Dependencies()) {
                const auto declared = ReadDependency(manifest, limits);
                if (declared.HasError() || declared.Value() != dependency)
                    return false;
            }
            return true;
        }

        [[nodiscard]] Result<UiDocument> DecodeDocument(const std::span<const std::uint8_t> payload, const UiDocumentCookLimits &limits) {
            CookedReader reader{payload};
            const auto header = ReadDocumentHeader(reader, payload, limits);
            if (header.HasError())
                return Result<UiDocument>::Failure(header.ErrorValue());
            const auto &headerValue = header.Value();
            UiDocumentBuilder builder{headerValue.document, headerValue.revision, headerValue.schemaVersion};
            if (const auto canvases = DecodeCanvases(reader, headerValue, builder); canvases.HasError())
                return Result<UiDocument>::Failure(canvases.ErrorValue());
            if (const auto elements = DecodeElements(reader, headerValue, limits, builder); elements.HasError())
                return Result<UiDocument>::Failure(elements.ErrorValue());
            const auto manifest = reader;
            if (const auto dependencies = DecodeDependencies(reader, headerValue, limits, builder); dependencies.HasError())
                return Result<UiDocument>::Failure(dependencies.ErrorValue());
            if (const auto routes = DecodeRoutes(reader, headerValue, builder); routes.HasError())
                return Result<UiDocument>::Failure(routes.ErrorValue());
            if (headerValue.formatVersion >= 4) {
                if (auto profiles = DecodePresentationProfiles(reader, builder); profiles.HasError())
                    return Result<UiDocument>::Failure(std::move(profiles).ErrorValue());
            }
            const bool hasBindings = headerValue.formatVersion >= 5;
            if (hasBindings && DecodeLocalizedAssets(reader, builder).HasError())
                return Failure<UiDocument>(UiErrors::CookedPayloadMalformed);
            if (!reader.AtEnd())
                return Failure<UiDocument>(UiErrors::CookedPayloadMalformed);
            auto document = std::move(builder).Build();
            if (hasBindings && document.HasValue() && !MatchesManifest(manifest, document.Value(), headerValue.dependencyCount, limits))
                return Failure<UiDocument>(UiErrors::CookedPayloadMalformed);
            return document;
        }
    }  // namespace

    /** @copydoc CookedUiDocument::Cook */
    Result<CookedUiDocument> CookedUiDocument::Cook(const UiDocument &document, const UiDocumentCookLimits &limits) {
        try {
            const auto payload = EncodeDocument(document, limits);
            if (payload.HasError())
                return Result<CookedUiDocument>::Failure(payload.ErrorValue());
            return Create(document, std::move(payload).Value());
        } catch (const std::bad_alloc &) {
            return Failure<CookedUiDocument>(UiErrors::CapacityExceeded);
        }
    }

    /** @copydoc CookedUiDocument::Decode */
    Result<CookedUiDocument> CookedUiDocument::Decode(const std::span<const std::uint8_t> payload, const UiDocumentCookLimits &limits) {
        try {
            const auto document = DecodeDocument(payload, limits);
            if (document.HasError())
                return Result<CookedUiDocument>::Failure(document.ErrorValue());
            return Create(document.Value(), std::vector<std::uint8_t>{payload.begin(), payload.end()});
        } catch (const std::bad_alloc &) {
            return Failure<CookedUiDocument>(UiErrors::CapacityExceeded);
        }
    }
}  // namespace Horo::Runtime::Ui
