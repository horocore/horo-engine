#include "OpenXRDiagnosticHost.h"

#include "AndroidApkOpenXRLoader.h"
#include "OpenXRAndroidDiscovery.h"
#include "OpenXRLoaderPin.h"
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
#include "OpenXRSessionProbe.h"
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
#include "OpenXRRendererSessionProbe.h"
#endif

#include <algorithm>
#include <android/log.h>
#include <array>
#include <charconv>
#include <cstdio>
#include <game-activity/native_app_glue/android_native_app_glue.h>
#include <utility>

namespace Horo::AndroidQualification {
    namespace {
        using XR::OpenXRInternal::AndroidOpenXRProbeResult;
        using XR::OpenXRInternal::AndroidOpenXRProbeStage;
        using XR::OpenXRInternal::OpenXRPrimaryStereoExtents;

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
        /** @brief Keeps driver strings and native handles out of the installation receipt. */
        const char *VulkanOutcome(XR::OpenXRInternal::OpenXRVulkan13Outcome outcome) noexcept {
            using enum XR::OpenXRInternal::OpenXRVulkan13Outcome;
            switch (outcome) {
                case RuntimeApiUnsupported:
                    return "runtime-api-unsupported";
                case PhysicalDeviceUnsupported:
                    return "physical-device-unsupported";
                case RendererFeaturesUnsupported:
                    return "renderer-features-unsupported";
                case ProbeFailed:
                    return "probe-failed";
                case DeviceCreated:
                    return "device-created";
                case Unavailable:
                    return "unavailable";
            }
            return "unavailable";
        }

        /** @brief Logs the session census and independent reversible feature-device outcome for this exact process. */
        void ReportSession(const OpenXRSessionDiagnostic &diagnostic) noexcept {
            std::array<char, 144> evidence{};
            if (diagnostic.vulkan13) {
                const auto &vulkan = *diagnostic.vulkan13;
                if (vulkan.minimum && vulkan.maximum) {
                    std::snprintf(evidence.data(), evidence.size(), " vulkan13=%s runtimeVulkanMin=%u.%u.%u runtimeVulkanMax=%u.%u.%u",
                                  VulkanOutcome(vulkan.outcome), static_cast<unsigned>(XR_VERSION_MAJOR(vulkan.minimum)),
                                  static_cast<unsigned>(XR_VERSION_MINOR(vulkan.minimum)),
                                  static_cast<unsigned>(XR_VERSION_PATCH(vulkan.minimum)),
                                  static_cast<unsigned>(XR_VERSION_MAJOR(vulkan.maximum)),
                                  static_cast<unsigned>(XR_VERSION_MINOR(vulkan.maximum)),
                                  static_cast<unsigned>(XR_VERSION_PATCH(vulkan.maximum)));
                } else {
                    std::snprintf(evidence.data(), evidence.size(), " vulkan13=%s", VulkanOutcome(vulkan.outcome));
                }
            }
            if (diagnostic.session.HasError()) {
                __android_log_print(ANDROID_LOG_ERROR, "HoroPackageQualification", "host-openxr-session abi=%s outcome=failed code=%s%s",
                                    OpenXRLoaderAbi, diagnostic.session.ErrorValue().code.Value().c_str(), evidence.data());
                return;
            }
            const auto &session = diagnostic.session.Value();
            __android_log_print(ANDROID_LOG_INFO, "HoroPackageQualification",
                                "host-openxr-session abi=%s outcome=passed referenceSpaces=%u swapchainFormats=%u%s", OpenXRLoaderAbi,
                                session.referenceSpaces, session.swapchainFormats, evidence.data());
        }
#endif

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
        /** @brief Keeps optional refresh observation outcomes in the deployment receipt vocabulary. */
        const char *DisplayRefreshState(XR::XRCapabilityState state) noexcept {
            using enum XR::XRCapabilityState;
            switch (state) {
                case Available:
                    return "available";
                case Unsupported:
                    return "unsupported";
                case Incompatible:
                    return "incompatible";
                case Denied:
                    return "denied";
                default:
                    return "unavailable";
            }
        }

        /** @brief Emits a bounded list in the exact order already checked by the native census. */
        auto FormatDisplayRefreshRates(const XR::OpenXRInternal::NativeDisplayRates &display) noexcept {
            // The census bounds each millihertz value to seven digits and reserves at most 32 entries.
            std::array<char, XR::OpenXRInternal::NativeDisplayRates::MaximumRates * 8> list{};
            auto *next = list.data();
            for (std::size_t index = 0; index < display.count; ++index) {
                if (index != 0)
                    *next++ = ',';
                next = std::to_chars(next, list.data() + list.size() - 1, display.milliHertz[index]).ptr;
            }
            return list;
        }

        /** @brief Emits only redacted census or typed failure for the renderer-owned process observation. */
        void ReportRendererSession(const Result<OpenXRRendererSessionObservation> &observed) noexcept {
            if (observed.HasError()) {
                __android_log_print(ANDROID_LOG_ERROR, "HoroPackageQualification",
                                    "host-openxr-renderer-session abi=%s outcome=failed code=%s", OpenXRLoaderAbi,
                                    observed.ErrorValue().code.Value().c_str());
                return;
            }
            const auto &session = observed.Value();
            const auto rates = FormatDisplayRefreshRates(session.displayRates);
            __android_log_print(ANDROID_LOG_INFO, "HoroPackageQualification",
                                "host-openxr-renderer-session abi=%s outcome=passed referenceSpaces=%u swapchainFormats=%u "
                                "vulkanApiVersion=%u.%u.%u refreshState=%s refreshMilliHertz=%s",
                                OpenXRLoaderAbi, session.census.referenceSpaces, session.census.swapchainFormats, session.api.major,
                                session.api.minor, session.api.patch, DisplayRefreshState(session.displayRates.state),
                                session.displayRates.count ? rates.data() : "none");
        }

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        /** @brief Converts the typed refusal stage to the closed diagnostic vocabulary. */
        const char *FrameFailurePhase(const OpenXRQualificationFrameFailure phase) noexcept {
            using enum OpenXRQualificationFrameFailure;
            using Entry = std::pair<OpenXRQualificationFrameFailure, const char *>;
            constexpr std::array names{Entry{Start, "start"},
                                       Entry{ActivityPause, "activity-pause"},
                                       Entry{Timeout, "timeout"},
                                       Entry{Events, "events"},
                                       Entry{SessionLoss, "session-loss"},
                                       Entry{SessionExit, "session-exit"},
                                       Entry{ReferenceView, "reference-view"},
                                       Entry{ReferenceLocal, "reference-local"},
                                       Entry{ReferenceStage, "reference-stage"},
                                       Entry{Open, "open"},
                                       Entry{Progress, "progress"},
                                       Entry{AttemptLimit, "attempt-limit"},
                                       Entry{InputNeutral, "input-neutral"},
                                       Entry{Retirement, "retirement"},
                                       Entry{Internal, "internal"}};
            const auto entry = std::ranges::find(names, phase, &Entry::first);
            return entry == names.end() ? nullptr : entry->second;
        }

        /** @brief Publishes the original error and optional bounded stage only after total native retirement. */
        void ReportFrame(const OpenXRQualificationFrameObservation &frame) noexcept {
            if (frame.result.HasValue()) {
                __android_log_print(ANDROID_LOG_INFO, "HoroPackageQualification",
                                    "host-openxr-frame abi=%s outcome=accepted views=2 frames=1", OpenXRLoaderAbi);
                return;
            }
            const auto code = frame.result.ErrorValue().code.Value().c_str();
            if (const char *phase = FrameFailurePhase(frame.failurePhase)) {
                __android_log_print(ANDROID_LOG_ERROR, "HoroPackageQualification",
                                    "host-openxr-frame abi=%s outcome=failed code=%s phase=%s", OpenXRLoaderAbi, code, phase);
            } else {
                __android_log_print(ANDROID_LOG_ERROR, "HoroPackageQualification", "host-openxr-frame abi=%s outcome=failed code=%s",
                                    OpenXRLoaderAbi, code);
            }
        }
#endif

        /** @brief Redacts projection target facts to the cold qualification format vocabulary. */
        const char *ProjectionFormat(Render::RenderTextureFormat format) noexcept {
            using enum Render::RenderTextureFormat;
            switch (format) {
                case Rgba8UnormSrgb:
                    return "rgba8-srgb";
                case Bgra8UnormSrgb:
                    return "bgra8-srgb";
                case Rgba8Unorm:
                    return "rgba8-unorm";
                case Bgra8Unorm:
                    return "bgra8-unorm";
                default:
                    return nullptr;
            }
        }

        /** @brief Emits exact prepared allocation facts only after views, swapchain, session and renderer retire. */
        void ReportProjectionTarget(const Result<OpenXRProjectionTargetObservation> &observed) noexcept {
            const auto *format = observed.HasValue() ? ProjectionFormat(observed.Value().format) : nullptr;
            if (!format) {
                const auto &code = observed.HasError() ? observed.ErrorValue().code : XR::XRErrors::OperationInvalid.code;
                __android_log_print(ANDROID_LOG_ERROR, "HoroPackageQualification",
                                    "host-openxr-projection-target abi=%s outcome=failed code=%s", OpenXRLoaderAbi, code.Value().c_str());
                return;
            }
            const auto &target = observed.Value();
            __android_log_print(ANDROID_LOG_INFO, "HoroPackageQualification",
                                "host-openxr-projection-target abi=%s outcome=prepared width=%u height=%u views=%u images=%u format=%s",
                                OpenXRLoaderAbi, target.extent.width, target.extent.height, target.viewCount, target.imageCount, format);
        }
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        /** @brief Reports immutable authored action counts after source withdrawal, neutral commit and native action retirement. */
        void ReportInput(const Result<OpenXRQualificationInputObservation> &observed) noexcept {
            if (observed.HasError()) {
                __android_log_print(ANDROID_LOG_ERROR, "HoroPackageQualification", "host-openxr-action-input abi=%s outcome=failed code=%s",
                                    OpenXRLoaderAbi, observed.ErrorValue().code.Value().c_str());
                return;
            }
            const auto &facts = observed.Value();
            __android_log_print(ANDROID_LOG_INFO, "HoroPackageQualification",
                                "host-openxr-action-input abi=%s outcome=prepared scalarActions=%u poseActions=%u neutralCommit=1",
                                OpenXRLoaderAbi, facts.scalarActions, facts.poseActions);
        }
#endif
#endif

        /** @brief Defines the closed process-scoped diagnostic vocabulary. */
        const char *StageName(AndroidOpenXRProbeStage stage) noexcept {
            using enum AndroidOpenXRProbeStage;
            switch (stage) {
                case LoaderDispatch:
                    return "loader-dispatch";
                case LoaderInitialization:
                    return "loader-initialization";
                case ExtensionAdmission:
                    return "extension-admission";
                case InstanceCreation:
                    return "instance-creation";
                case SystemDiscovery:
                    return "system-discovery";
                case RuntimeProperties:
                    return "runtime-properties";
                case InstanceRetirement:
                    return "instance-retirement";
                case Discovered:
                    return "discovered";
            }
            return "host-application";
        }

        /** @brief Emits numeric and closed-enum facts only, keeping paths, handles and runtime names private. */
        void Report(const char *stage, XrResult result, XrVersion version = 0,
                    const std::optional<OpenXRPrimaryStereoExtents> &views = {}) noexcept {
            std::array<char, 80> recommendations{};
            if (views) {
                const auto &[left, right] = *views;
                std::snprintf(recommendations.data(), recommendations.size(), " primaryView0=%ux%u primaryView1=%ux%u",
                              static_cast<unsigned>(left.width), static_cast<unsigned>(left.height), static_cast<unsigned>(right.width),
                              static_cast<unsigned>(right.height));
            }
            __android_log_print(ANDROID_LOG_INFO, "HoroPackageQualification",
                                "host-openxr abi=%s stage=%s result=%d runtimeMajor=%u runtimeMinor=%u runtimePatch=%u%s", OpenXRLoaderAbi,
                                stage, static_cast<int>(result), static_cast<unsigned>(XR_VERSION_MAJOR(version)),
                                static_cast<unsigned>(XR_VERSION_MINOR(version)), static_cast<unsigned>(XR_VERSION_PATCH(version)),
                                recommendations.data());
        }
    }  // namespace

    /** @copydoc OpenXRDiagnosticHost::OpenXRDiagnosticHost */
    OpenXRDiagnosticHost::OpenXRDiagnosticHost() noexcept = default;

    /** @copydoc OpenXRDiagnosticHost::~OpenXRDiagnosticHost */
    OpenXRDiagnosticHost::~OpenXRDiagnosticHost() = default;

    /** @copydoc OpenXRDiagnosticHost::Probe */
    void OpenXRDiagnosticHost::Probe(android_app &app, [[maybe_unused]] const Input::RawInputSnapshot &raw) {
        using namespace Platform::Android;
        using namespace XR::OpenXRInternal;
        auto observed = AcquireGameActivityJniApplication(app);
        const auto *references = std::get_if<GameActivityJniApplication>(&observed);
        if (!references) {
            Report("host-application", XR_ERROR_INITIALIZATION_FAILED);
            return;
        }
        const auto application = std::make_shared<GameActivityJniApplication>(*references);
        const auto digest = ParseSha256(OpenXRLoaderPin);
        if (digest.HasError()) {
            Report("bundled-loader", XR_ERROR_FILE_CONTENTS_INVALID);
            return;
        }
        auto loader = LoadBundledOpenXRLoader(*application, digest.Value());
        if (loader.HasError()) {
            Report("bundled-loader", XR_ERROR_FILE_ACCESS_ERROR);
            return;
        }
        const NativeOpenXRAndroidApplication native{application->vm, application->applicationContext.get(), application->activity.get(),
                                                    application};
        auto loaderLease = std::move(loader).Value();
        discovery_ = std::make_unique<AndroidOpenXRColdDiscovery>(loaderLease, native);
        const auto result = discovery_->Probe(XR_MAKE_VERSION(1, 0, 0));
        if (result.stage != AndroidOpenXRProbeStage::InstanceRetirement)
            discovery_.reset();
        Report(StageName(result.stage), result.result, result.runtimeVersion, result.recommendedViews);
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
        if (result.stage == AndroidOpenXRProbeStage::Discovered && result.result == XR_SUCCESS) {
            session_ = std::make_unique<OpenXRSessionProbe>(loaderLease, native, digest.Value());
            ReportSession(session_->Run());
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
            if (const auto retired = session_->Retire(); retired.HasError()) {
                ReportRendererSession(Result<OpenXRRendererSessionObservation>::Failure(retired.ErrorValue()));
                return;
            }
            session_.reset();
            rendererSession_ = std::make_unique<OpenXRRendererSessionProbe>(std::move(loaderLease), native, digest.Value());
            rendererSession_->Run(raw);
#endif
        }
#endif
    }

    /** @copydoc OpenXRDiagnosticHost::Command */
    void OpenXRDiagnosticHost::Command(std::int32_t command) noexcept {
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        if (command == APP_CMD_RESUME)
            resumed_ = true;
        else if (command == APP_CMD_PAUSE || command == APP_CMD_STOP || command == APP_CMD_DESTROY)
            resumed_ = false;
        if (command == APP_CMD_LOST_FOCUS)
            inputFocusInterrupted_ = true;
#endif
        if (state_ == State::Attempted)
            return;
        if (command == APP_CMD_RESUME)
            state_ = State::Queued;
        else if (command == APP_CMD_PAUSE || command == APP_CMD_STOP || command == APP_CMD_DESTROY)
            state_ = State::Waiting;
    }

    /** @copydoc OpenXRDiagnosticHost::Pump */
    void OpenXRDiagnosticHost::Pump(android_app &app, const Input::RawInputSnapshot &raw) noexcept {
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        if (rendererSession_) {
            const auto focusInterrupted = std::exchange(inputFocusInterrupted_, false);
            if (!rendererSession_->PumpFrame(resumed_ && !app.destroyRequested, raw, focusInterrupted))
                return;
        }
#endif
        if (!PollRetirement())
            return;
        if (state_ != State::Queued || app.destroyRequested)
            return;
        state_ = State::Attempted;
        try {
            Probe(app, raw);
        } catch (...) {  // Native entry must not unwind into GameActivity.
            Report("host-application", XR_ERROR_INITIALIZATION_FAILED);
        }
    }

    /** @copydoc OpenXRDiagnosticHost::PollRetirement */
    bool OpenXRDiagnosticHost::PollRetirement() noexcept {
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
        if (rendererSession_) {
            const auto retired = rendererSession_->Retire();
            if (retired.HasError() || !retired.Value())
                return false;
            if (const auto *result = rendererSession_->CompletedObservation()) {
                ReportRendererSession(*result);
                if (const auto *target = rendererSession_->CompletedProjectionTarget(); result->HasValue() && target)
                    ReportProjectionTarget(*target);
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
                if (const auto *input = rendererSession_->CompletedInput(); result->HasValue() && input)
                    ReportInput(*input);
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
                if (const auto *frame = rendererSession_->CompletedFrame(); result->HasValue() && frame)
                    ReportFrame(*frame);
#endif
            }
            rendererSession_.reset();
        }
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
        if (session_) {
            if (session_->Retire().HasError())
                return false;
            session_.reset();
        }
#endif
        if (!discovery_)
            return true;
        if (discovery_->Retire() != XR_SUCCESS)
            return false;
        discovery_.reset();
        return true;
    }
}  // namespace Horo::AndroidQualification
