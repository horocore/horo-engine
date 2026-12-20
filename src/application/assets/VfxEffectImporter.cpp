#include "Horo/Application/VfxEffectImporter.h"

#include "Horo/Assets/AssetRegistrySnapshot.h"
#include "Horo/Assets/AssetSourcePublication.h"

#include <format>
#include <limits>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <utility>

namespace Horo::Application {
    namespace {
        using Imported = Result<Assets::PreparedAssetImport>;
        constexpr std::string_view EffectType = "core.vfx.effect";
        constexpr std::size_t MaximumReferences = 4096;
        constexpr std::size_t MaximumFieldBytes = 512;
        constexpr std::size_t MaximumPayloadBytes = 64 * 1024 * 1024;
        const ErrorCodeDescriptor Missing{ErrorDomainId{"horo.application.asset_import"}, ErrorCode{"asset.import.effect.missing"},
                                          ErrorSeverity::Error, "Effect reference is missing.",
                                          "Restore the referenced asset or choose a registered asset of the required type."};
        const ErrorCodeDescriptor WrongType{ErrorDomainId{"horo.application.asset_import"}, ErrorCode{"asset.import.effect.type"},
                                            ErrorSeverity::Error, "Effect reference has the wrong type.",
                                            "Choose an asset matching the source field's required type."};
        const ErrorCodeDescriptor Invalid{ErrorDomainId{"horo.application.asset_import"}, ErrorCode{"asset.import.effect.invalid"},
                                          ErrorSeverity::Error, "Effect import has invalid reference evidence.",
                                          "Supply a decoder, a payload and a valid field path and line for each reference."};

        /** @brief Only source-declared roles determine the expected registry type. */
        std::string_view ExpectedType(const EffectReferenceKind kind) noexcept {
            switch (kind) {
                case EffectReferenceKind::Material:
                    return "core.material";
                case EffectReferenceKind::Texture:
                    return "core.texture";
                case EffectReferenceKind::ChildEffect:
                    return EffectType;
            }
            return {};
        }

        /** @brief Keep the first failure as the queue summary and every unresolved site in source order. */
        void ReportReference(std::optional<Error> &failure, const EffectImportReference &reference, const ErrorCodeDescriptor &reason,
                             std::string_view expected) {
            auto message = std::format("{} Expected {} {} at {} (line {}).", reason.summary, expected, reference.asset.ToString(),
                                       reference.field, reference.line);
            if (!failure)
                failure = MakeError(reason, message);
            failure->diagnostics.push_back({.code = DiagnosticCode{reason.code.Value()},
                                            .message = std::move(message),
                                            .location = {.line = reference.line},
                                            .path = reference.field});
        }

        /** @brief Validate payload limits before planning topology or looking up any reference. */
        Result<void> ValidateDecodedEffect(const DecodedEffectImport &decoded, std::span<const EffectNodeSchema> catalog,
                                           const CancellationToken &cancellation) {
            if (decoded.editorPayload.empty())
                return Result<void>::Failure(MakeError(Invalid));
            if (decoded.references.size() > MaximumReferences || decoded.editorPayload.size() > MaximumPayloadBytes)
                return Result<void>::Failure(MakeError(Assets::AssetSourceErrors::Limit));
            if (!catalog.empty() && !decoded.graph)
                return Result<void>::Failure(MakeError(Invalid, "The graph decoder must supply the authored topology."));
            if (decoded.graph) {
                auto order = PlanEffectGraph(*decoded.graph, catalog, cancellation);
                if (order.HasError())
                    return Result<void>::Failure(std::move(order).ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Check that the source role and location can be represented in a navigable diagnostic. */
        bool ValidReferenceSite(const EffectImportReference &reference, std::string_view expected) noexcept {
            const auto &field = reference.field;
            return !expected.empty() && reference.line && reference.line <= std::numeric_limits<int>::max() && !field.empty() &&
                   field.size() <= MaximumFieldBytes && field.front() == '/' && field.find_first_of("\r\n\0", 0, 3) == std::string::npos;
        }

        /** @brief Collect every unresolved site in source order and publish unique dependencies only on success. */
        Result<std::vector<Assets::AssetId>> ResolveDependencies(std::span<const EffectImportReference> references,
                                                                 const Assets::AssetRegistrySnapshot &registry,
                                                                 const CancellationToken &cancellation) {
            using Dependencies = Result<std::vector<Assets::AssetId>>;
            std::set<Assets::AssetId> dependencies;
            std::optional<Error> failure;
            for (const auto &reference : references) {
                if (cancellation.IsCancellationRequested())
                    return Dependencies::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
                const auto expected = ExpectedType(reference.kind);
                if (!ValidReferenceSite(reference, expected))
                    return Dependencies::Failure(MakeError(Invalid));
                const auto *record = registry.Find(reference.asset);
                if (!record || record->type.Value() != expected)
                    ReportReference(failure, reference, record ? WrongType : Missing, expected);
                else
                    dependencies.insert(reference.asset);
            }
            if (cancellation.IsCancellationRequested())
                return Dependencies::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
            if (failure)
                return Dependencies::Failure(std::move(*failure));
            return Dependencies::Success({dependencies.begin(), dependencies.end()});
        }
    }  // namespace

    /** @copydoc VfxEffectImporter::VfxEffectImporter */
    VfxEffectImporter::VfxEffectImporter(Assets::AssetRegistrySnapshot registry, Decoder decode,
                                         std::vector<EffectNodeSchema> catalog) noexcept
        : registry_(std::move(registry)), decode_(std::move(decode)), catalog_(std::move(catalog)) {}

    /** @copydoc VfxEffectImporter::Import */
    Result<Assets::PreparedAssetImport> VfxEffectImporter::Import(const Assets::AssetImportInput &input,
                                                                  const CancellationToken &cancellation) const {
        if (cancellation.IsCancellationRequested())
            return Imported::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
        if (!decode_)
            return Imported::Failure(MakeError(Invalid));
        try {
            auto result = decode_(input, cancellation);
            if (cancellation.IsCancellationRequested())
                return Imported::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
            if (result.HasError())
                return Imported::Failure(std::move(result).ErrorValue());
            auto decoded = std::move(result).Value();
            if (auto valid = ValidateDecodedEffect(decoded, catalog_, cancellation); valid.HasError())
                return Imported::Failure(std::move(valid).ErrorValue());
            auto dependencies = ResolveDependencies(decoded.references, registry_, cancellation);
            if (dependencies.HasError())
                return Imported::Failure(std::move(dependencies).ErrorValue());
            return Imported::Success({.type = Assets::AssetTypeId::Parse(EffectType).Value(),
                                      .editorPayload = std::move(decoded.editorPayload),
                                      .dependencies = std::move(dependencies).Value()});
        } catch (const std::bad_alloc &) {
            return Imported::Failure(MakeError(Assets::AssetSourceErrors::Limit));
        } catch (...) {
            // A format contribution must never unwind through the import worker.
            return Imported::Failure(MakeError(Invalid));
        }
    }
}  // namespace Horo::Application
