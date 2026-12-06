#include "OpenXRSessionProbe.h"

#include "Horo/XR/XRErrors.h"

#include <algorithm>
#include <array>
#include <utility>

namespace Horo::AndroidQualification {
    using namespace XR;
    using namespace XR::OpenXRInternal;

    namespace {
        constexpr XRLoaderApiVersion Api{1, 0, 0};

        /** @brief Binds this one-attempt diagnostic to the verified installed loader image. */
        XRLoaderPreflightRequest MakeSelection(const Sha256Digest &digest) {
            std::uint64_t install{};
            for (const auto byte : std::span{digest.bytes}.first<8>())
                install = (install << 8U) | byte;
            const auto admitted = XRInstallRecordId::Create(install);
            return {.attempt = XRLoaderPreflightAttempt::Create(1).Value(),
                    .backend = XRBackendId::Create(1).Value(),
                    .installRecord = admitted.HasValue() ? admitted.Value() : XRInstallRecordId{},
                    .productProfile = XRProductProfileId::Create(1).Value(),
                    .productMode = XRPreflightProductMode::Development,
                    .admittedLoaderVersions = {Api, Api}};
        }
    }  // namespace

    /** @copydoc OpenXRSessionProbe::OpenXRSessionProbe */
    OpenXRSessionProbe::OpenXRSessionProbe(std::shared_ptr<const Platform::DynamicLibrary> loader,
                                           NativeOpenXRAndroidApplication application, const Sha256Digest &digest)
        : selection_(MakeSelection(digest)), graphics_({&vkGetInstanceProcAddr, &vkDestroyInstance, &vkDestroyDevice}),
          owner_(std::move(loader), graphics_, *this, std::move(application)) {}

    /** @copydoc OpenXRSessionProbe::ValidatePreparation */
    Result<void> OpenXRSessionProbe::ValidatePreparation(const XRLoaderPreflightSnapshot &snapshot,
                                                         XRLoaderPreflightAttempt attempt) const {
        if (attempt != selection_.attempt || snapshot.ProductMode() != selection_.productMode ||
            snapshot.RuntimeGeneration().Value() != attempt.Value())
            return Result<void>::Failure(MakeError(XRErrors::LoaderPreflightStale));
        return ValidateXRLoaderPreflight(snapshot, attempt, selection_.backend, selection_.installRecord, selection_.productProfile);
    }

    /** @copydoc OpenXRSessionProbe::Validate */
    Result<void> OpenXRSessionProbe::Validate(const XRSessionId &, const XRLoaderPreflightSnapshot &, const XRFeaturePlan &) const {
        return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
    }

    /** @copydoc OpenXRSessionProbe::Run */
    OpenXRSessionDiagnostic OpenXRSessionProbe::Run() {
        std::optional<OpenXRVulkan13Observation> vulkan13;
        auto observed = Probe(vulkan13);
        if (auto retired = Retire(); retired.HasError())
            return {Result<OpenXRSessionObservation>::Failure(observed.HasError() ? WithCause(observed.ErrorValue(), retired.ErrorValue())
                                                                                  : retired.ErrorValue()),
                    std::nullopt};
        return {std::move(observed), vulkan13};
    }

    /** @copydoc OpenXRSessionProbe::Probe */
    Result<OpenXRSessionObservation> OpenXRSessionProbe::Probe(std::optional<OpenXRVulkan13Observation> &vulkan13) {
        using Outcome = Result<OpenXRSessionObservation>;
        const std::array extensions{NativeExtensionRequest{AndroidOpenXRInstanceExtension, true}};
        if (const auto discovered = owner_.PrepareDiscovery({selection_, Api, extensions}); discovered.HasError())
            return Outcome::Failure(discovered.ErrorValue());
        const auto evidence = owner_.BorrowDiscovery(selection_.attempt);
        if (evidence.HasError())
            return Outcome::Failure(evidence.ErrorValue());
        const auto preflight =
            CreateXRLoaderPreflightSnapshot(selection_,
                                            {selection_.attempt, XRLoaderAvailability::Available, XRRuntimeAvailability::Available,
                                             XRSystemAvailability::Supported, evidence.Value().acceptedApi,
                                             XRRuntimeGeneration::Create(selection_.attempt.Value()).Value(), 3});
        if (preflight.HasError())
            return Outcome::Failure(preflight.ErrorValue());
        const auto &native = evidence.Value();
        vulkan13 = graphics_.ProbeVulkan13(native.instance, native.system, {native.getProc});
        const NativeSessionPreparation preparation{preflight.Value(), selection_.attempt};
        if (const auto session = owner_.PrepareSession(preparation); session.HasError())
            return Outcome::Failure(session.ErrorValue());
        const auto census = owner_.DiscoverSession(preparation);
        if (census.HasError())
            return Outcome::Failure(census.ErrorValue());
        const auto &facts = census.Value();
        const auto spaces = std::span{facts.spaces}.first(facts.spaceCount);
        if (facts.formatCount == 0 || std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_VIEW) == spaces.end() ||
            std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_LOCAL) == spaces.end())
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        return Outcome::Success({facts.spaceCount, facts.formatCount});
    }

    /** @copydoc OpenXRSessionProbe::Retire */
    Result<void> OpenXRSessionProbe::Retire() {
        return owner_.Close();
    }
}  // namespace Horo::AndroidQualification
