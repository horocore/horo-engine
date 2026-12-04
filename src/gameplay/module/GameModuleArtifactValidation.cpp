#include "GameModuleArtifactValidation.h"

#include "Horo/AI/BuiltinQuerySchema.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "Horo/Platform/DynamicLibrary.h"

#include <cstring>
#include <utility>

namespace Horo::Gameplay::Detail {
    namespace {
        template <typename Function>
        [[nodiscard]] Function Resolve(const Platform::DynamicLibrary &library, const std::string_view name) noexcept {
            void *symbol = library.GetSymbol(name);
            Function func{};
            static_assert(sizeof(func) == sizeof(symbol));
            std::memcpy(&func, &symbol, sizeof(func));
            return func;
        }

        [[nodiscard]] Result<std::span<const AI::QueryTestId>> ReadDeterministicQueryTests(const Platform::DynamicLibrary &library,
                                                                                           const std::filesystem::path &path) {
            using Output = Result<std::span<const AI::QueryTestId>>;
            const auto symbol = library.GetSymbol(AI::GetDeterministicGameplayQueryTestsSymbol);
            if (!symbol)
                return Output::Success({});
            if (!library.OwnsSymbolAtPath(symbol, path))
                return Output::Failure(MakeError(GameplayErrors::InvalidGeneratedDescriptorBundle));
            const auto get = Resolve<AI::GetDeterministicGameplayQueryTests>(library, AI::GetDeterministicGameplayQueryTestsSymbol);
            std::size_t count{};
            const auto *tests = get(count);
            if (!tests || count == 0 || count > AI::EnvironmentQuerySchemaLimits::Tests)
                return Output::Failure(MakeError(GameplayErrors::InvalidGeneratedDescriptorBundle));
            return Output::Success({tests, count});
        }
    }  // namespace

    /** @copydoc ReadNativeQueryTests */
    [[nodiscard]] Result<NativeQueryDeclarations> ReadNativeQueryTests(const Platform::DynamicLibrary &library,
                                                                       const std::filesystem::path &path) {
        using Output = Result<NativeQueryDeclarations>;
        const auto qualified = ReadDeterministicQueryTests(library, path);
        if (qualified.HasError())
            return Output::Failure(qualified.ErrorValue());
        const auto symbol = library.GetSymbol(AI::GetNativeGameplayQueryTestsSymbol);
        if (!symbol) {
            if (!qualified.Value().empty())
                return Output::Failure(MakeError(GameplayErrors::InvalidGeneratedDescriptorBundle));
            return Output::Success({});
        }
        if (!library.OwnsSymbolAtPath(symbol, path))
            return Output::Failure(MakeError(GameplayErrors::InvalidGeneratedDescriptorBundle));
        const auto getTests = Resolve<AI::GetNativeGameplayQueryTests>(library, AI::GetNativeGameplayQueryTestsSymbol);
        std::size_t count{};
        const auto *tests = getTests(count);
        if (!tests || count == 0 || count > AI::EnvironmentQuerySchemaLimits::Tests)
            return Output::Failure(MakeError(GameplayErrors::InvalidGeneratedDescriptorBundle));

        std::vector<AI::QueryTestDescriptor> descriptors;
        std::vector<AI::GameplayQueryPointBinding> bindings;
        descriptors.reserve(count);
        bindings.reserve(count);
        for (const auto &test : std::span{tests, count}) {
            if (test.descriptor.id != test.binding.test || test.descriptor.origin.kind != AI::QueryDescriptorSourceKind::Native ||
                test.descriptor.properties.size() > AI::EnvironmentQuerySchemaLimits::DescriptorProperties ||
                test.descriptor.contexts.size() > AI::EnvironmentQuerySchemaLimits::DescriptorContexts ||
                (test.descriptor.contextChoice &&
                 test.descriptor.contextChoice->options.size() > AI::EnvironmentQuerySchemaLimits::DescriptorContexts))
                return Output::Failure(MakeError(GameplayErrors::InvalidGeneratedDescriptorBundle));
            descriptors.push_back(test.descriptor);
            bindings.push_back(test.binding);
        }
        auto schema = AI::CaptureBuiltinQuerySchema({}, descriptors);
        if (schema.HasError())
            return Output::Failure(schema.ErrorValue());
        auto owned = std::make_shared<const AI::QuerySchemaRegistry>(std::move(schema).Value());
        if (const auto validation = AI::GameplayQueryTestRegistry::Capture(*owned, bindings, owned, {}, {}, qualified.Value());
            validation.HasError())
            return Output::Failure(validation.ErrorValue());
        return Output::Success({std::move(owned), std::move(bindings), {qualified.Value().begin(), qualified.Value().end()}});
    }

    /** @copydoc ReadValidatedExports */
    [[nodiscard]] Result<ValidatedModuleExports> ReadValidatedExports(const Platform::DynamicLibrary &library,
                                                                      const GameModuleLoadExpectation &expectation) {
        const auto getDescriptor = Resolve<GetGameModuleDescriptorFunction>(library, GetGameModuleDescriptorSymbol);
        const auto getBundle = Resolve<GetGameplayDescriptorBundleFunction>(library, GetGameplayDescriptorBundleSymbol);
        if (getDescriptor == nullptr || getBundle == nullptr)
            return Result<ValidatedModuleExports>::Failure(
                MakeError(GameplayErrors::InvalidGameModuleDescriptor, "Gameplay module is missing required descriptor exports."));
        const GameModuleDescriptor *descriptor = getDescriptor();
        if (descriptor == nullptr)
            return Result<ValidatedModuleExports>::Failure(
                MakeError(GameplayErrors::InvalidGameModuleDescriptor, "Gameplay module descriptor export returned null."));
        if (const Result<void> valid = ValidateGameModuleDescriptor(*descriptor, expectation); valid.HasError())
            return Result<ValidatedModuleExports>::Failure(valid.ErrorValue());
        const GeneratedGameplayDescriptorBundle *bundle = getBundle();
        if (bundle == nullptr)
            return Result<ValidatedModuleExports>::Failure(
                MakeError(GameplayErrors::InvalidGeneratedDescriptorBundle, "Generated gameplay descriptor export returned null."));
        if (const Result<void> valid = ValidateGeneratedGameplayDescriptorBundle(*bundle, expectation); valid.HasError())
            return Result<ValidatedModuleExports>::Failure(valid.ErrorValue());
        return Result<ValidatedModuleExports>::Success({descriptor, bundle});
    }

    /** @copydoc ValidateNativeGameModuleArtifact */
    Result<void> ValidateNativeGameModuleArtifact(const std::filesystem::path &libraryPath,
                                                  const GameModuleLoadExpectation &expectation) {
        if (!libraryPath.is_absolute())
            return Result<void>::Failure(MakeError(GameplayErrors::InvalidGameModuleDescriptor));
        auto image = Platform::LoadDynamicLibraryAtPath(libraryPath);
        if (image.HasError())
            return Result<void>::Failure(image.ErrorValue());
        if (auto validated = ReadValidatedExports(*image.Value(), expectation); validated.HasError())
            return Result<void>::Failure(validated.ErrorValue());
        if (auto tests = ReadNativeQueryTests(*image.Value(), libraryPath); tests.HasError())
            return Result<void>::Failure(tests.ErrorValue());
        return Result<void>::Success();
    }
}  // namespace Horo::Gameplay::Detail
