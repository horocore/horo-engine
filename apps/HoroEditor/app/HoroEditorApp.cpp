#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif
#include "HoroEditorApp.h"

#include "EditorCloudModelProfile.h"
#include "EditorColorOptions.h"
#include "EditorConsoleExecution.h"
#include "EditorConsoleLaunch.h"
#include "EditorDirectionalShadowOptions.h"
#include "EditorImageProviderHost.h"
#include "EditorLightingOptions.h"
#include "EditorLocalAgentPanel.h"
#include "EditorMcpCommandPanel.h"
#include "EditorMcpWorkspaceHost.h"
#include "Horo/AI/EnvironmentQueryGenerators.h"
#include "Horo/Accessibility/VisualAccessibility.h"
#include "Horo/Accessibility/VisualSafety.h"
#include "Horo/Editor/NavigationViewportAccess.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/XRSimulatorModel.h"
#include "Horo/Platform/NativeProjectIoOwners.h"
#include "ProductSourceRevision.h"
#include "SimulatorPlayHost.h"
#include "SimulatorProjectArtifacts.h"
#if defined(HORO_HAS_RENDER_METAL) || defined(HORO_HAS_RENDER_VULKAN)
#include "EditorColorPipelineStartup.h"
#endif
#if defined(HORO_HAS_RENDER_METAL)
#include "EditorBaselineLightingAssets.h"
#include "EditorClusteredLightingStartup.h"
#include "Horo/Runtime/Render/SceneColorEncoding.h"
#endif
#include "Horo/Runtime/Render/DirectionalShadowErrors.h"
#if defined(HORO_HAS_OPENXR_HOST)
#include "EditorOpenXRBootstrap.h"
#include "EditorOpenXRHostServices.h"
#endif
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
#include "Horo/XR/XRSessionErrors.h"
#include "ImmersiveCommandEnvelope.h"
#include "OpenXRApplicationSession.h"
#include "OpenXRPackageProbeWire.h"
#include "OpenXRPlayHost.h"
#endif

#include "EditorSdl3AudioPreviewOutput.h"
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION)
#include "EditorMicrophonePermission.h"
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
#include "EditorImmersiveListening.h"
#include "EditorMicrophoneSpeechSession.h"
#endif
#endif
#include "EditorFrameAdmission.h"
#include "EditorGuiLiveReload.h"
#include "EditorGuiLiveReloadBuildConfig.h"
#include "EditorNavigationBakeHost.h"
#include "EditorPresentationSurface.h"
#include "EditorProjectSceneHost.h"
#include "EditorTerrainPreparation.h"
#include "EditorUiStylePreparation.h"
#include "Horo/Editor/UiInspectorResources.h"
#include "Horo/Extensions/EditorSurfaceContext.h"
#include "Horo/Gameplay/GameModuleRetirement.h"
#include "Horo/Gameplay/GameplayAccessibility.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/WorldStreaming/WorldArtifactErrors.h"
#include "ScenePhysicsHost.h"
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
#include "EditorSurfaceLifecycleQualification.h"
#endif
#include "ApprovedGameplayPackageHost.h"
#include "EditorPlaySaveRetirement.h"
#include "EditorUserStateMigration.h"
#include "EditorWindowChrome.h"
#include "EditorWorkerShutdown.h"
#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Application/GameplayTestService.h"
#include "Horo/Application/HostObservability.h"
#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Application/ProjectAssetRegistrySource.h"
#include "Horo/Application/ProjectCollisionSettings.h"
#include "Horo/Application/ProjectCompatibility.h"
#include "Horo/Application/ShaderBuildService.h"
#include "Horo/Application/WorldBakeProjectCapture.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Debug/ConsoleConfiguration.h"
#include "Horo/Editor/CollisionProjectSettingsSession.h"
#include "Horo/Editor/DefaultScreenFactories.h"
#include "Horo/Editor/DefaultWorkspacePanels.h"
#include "Horo/Editor/EditorConfiguration.h"
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorIcons.h"
#include "Horo/Editor/EditorMenuModel.h"
#include "Horo/Editor/EditorSettingsEvents.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorSettingsStore.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/GuiRoute.h"
#include "Horo/Editor/GuiScreenHost.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Editor/NativeAssetRegistrySource.h"
#include "Horo/Editor/ProjectCreationService.h"
#include "Horo/Editor/ProjectOpenService.h"
#include "Horo/Editor/RecentProjectInspectionService.h"
#include "Horo/Editor/WelcomeController.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Editor/WorkspaceReadSources.h"
#include "Horo/Editor/WorldStreamingPreview.h"
#include "Horo/Editor/WorldStreamingPreviewRuntime.h"
#include "Horo/Extensions/ExtensionInventory.h"
#include "Horo/Extensions/ExtensionMarketplace.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "Horo/Foundation/DataBus.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Logging/StructuredLogStore.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Foundation/Paths.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Physics/PhysicsSceneActivation.h"
#include "Horo/Platform/ExternalProcess.h"
#include "Horo/Platform/NativeCredentialBackend.h"
#include "Horo/Platform/NativeProjectReadFiles.h"
#include "Horo/Platform/SecureRandom.h"
#include "Horo/PlatformServices/PlatformProjectSettings.h"
#include "Horo/Runtime/Input.h"
#include "Horo/Runtime/Render/FramePacingErrors.h"
#include "Horo/Runtime/Render/RenderFrontend.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "Horo/Runtime/Save/SaveTelemetry.h"
#include "Horo/Runtime/Ui/UiCaptionSettings.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "HostModuleComposition.h"
#include "PackageHostPolicy.h"
#include "PackageProjectHost.h"
#include "RenderGraphInspectionPane.h"
#include "RuntimeConsoleView.h"
#include "RuntimeUiPaintHost.h"
#include "RuntimeUiPaintProjectSources.h"
#include "ShaderHotReloadHost.h"
#include "editor/EditorServiceErrors.h"
#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/input/EditorInputActions.h"
#include "editor/project_model/RendererAvailability.h"
#include "editor/renderer/EditorGuiComposition.h"
#include "editor/renderer/EditorGuiRenderer.h"
#include "editor/renderer/EditorRenderMemoryScopes.h"
#include "editor/renderer/EditorViewportRenderer.h"
#include "editor/screens/GuiScreenHostGameplayRetirement.h"
#include "editor/screens/GuiScreenHostXrSetup.h"
#include "editor/screens/workspace/panels/viewport/ViewportPlayCaptions.h"
#include "editor/update/UpdateExperienceSession.h"
#include "runtime/input/sdl/SdlInputBackend.h"

#if defined(HORO_HAS_RENDER_OPENGL)
#include "OpenGLBackendModule.h"
#endif
#if defined(HORO_HAS_RENDER_METAL)
#include "runtime/renderer/modules/metal/MetalBackendModule.h"
#endif

#include "Horo/Editor/SettingsModal.h"
#include "editor/menu/EditorMenuPlatform.h"
#if defined(HORO_HAS_RENDER_OPENGL)
#include "editor/renderer/opengl/EditorGuiRendererOpenGL.h"
#include "editor/renderer/opengl/EditorViewportRendererOpenGL.h"
#include "editor/renderer/opengl/SdlOpenGLPresentationPort.h"
#endif
#if defined(HORO_HAS_RENDER_METAL)
#include "editor/renderer/metal/EditorGuiRendererMetal.h"
#include "editor/renderer/metal/EditorViewportRendererMetal.h"
#include "editor/renderer/metal/SdlMetalPresentationPort.h"
#endif

#if defined(HORO_HAS_RENDER_VULKAN)
#include "EditorVulkanShaderAssets.h"
#include "VulkanBackendModule.h"
#include "VulkanEditorGraphicsBridge.h"
#include "editor/renderer/vulkan/EditorGuiRendererVulkan.h"
#include "editor/renderer/vulkan/EditorViewportRendererVulkan.h"
#include "editor/renderer/vulkan/SdlVulkanPresentationPort.h"
#endif

#if defined(HORO_HAS_OPENXR_HOST)
#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRProjectSettings.h"
#endif

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#if defined(_WIN32)
#include "QuestPanelLink.h"
#endif
#include <limits>
#include <memory>
#include <new>
#include <numeric>
#include <optional>
#include <portable-file-dialogs.h>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#include <filesystem>
#include <stb_image.h>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace Horo::Editor {
    namespace {
        using Theme::Fonts;

        /** @brief Desktop picker adapter composed only by the graphical editor host. */
        class PfdNativeDialogs final : public NativeDialogs {
        public:
            std::vector<std::filesystem::path> ChooseOpenFiles(const std::string_view title) override {
                std::vector<std::filesystem::path> selected;
                for (const std::string &utf8Path :
                     pfd::open_file(std::string{title}, "", {"All Files", "*"}, pfd::opt::multiselect).result())
                    selected.push_back(FromUtf8(utf8Path));
                return selected;
            }

            std::optional<std::filesystem::path> ChooseFolder(const std::string_view title) override {
                const std::string utf8Path = pfd::select_folder(std::string{title}).result();
                if (utf8Path.empty())
                    return std::nullopt;
                return FromUtf8(utf8Path);
            }

        private:
            /** @brief Converts the UTF-8 path returned by the picker to the native path representation. */
            [[nodiscard]] static std::filesystem::path FromUtf8(const std::string_view utf8Path) {
                std::u8string bytes;
                bytes.reserve(utf8Path.size());
                for (const char byte : utf8Path)
                    bytes.push_back(static_cast<char8_t>(byte));
                return std::filesystem::path{bytes};
            }
        };

        class PreparedAssetRegistryState final : public IPreparedProjectOpenDerivedState {
        public:
            PreparedAssetRegistryState(Assets::AssetRegistry &registry, CollisionInventoryEvidence &evidence,
                                       std::filesystem::path projectRoot, Assets::AssetRegistryCandidate candidate,
                                       Application::ProjectCollisionFileSnapshot collision)
                : registry_(registry), evidence_(evidence), projectRoot_(std::move(projectRoot)), candidate_(std::move(candidate)),
                  collision_(std::move(collision)) {}

            Result<std::string> Install() override {
                evidence_ = {};
                auto collision = Application::LoadProjectCollisionSettings(projectRoot_, collision_.settings->Input().projectId);
                if (collision.HasError())
                    return Result<std::string>::Failure(collision.ErrorValue());
                if (collision.Value().identity != collision_.identity)
                    return Result<std::string>::Failure(
                        MakeError(ProjectOpenErrors::DerivedStateFailed,
                                  "Collision settings changed after project preparation; retry project open."));
                Assets::AssetRegistry validationRegistry;
                Assets::AssetRegistryCandidate diskCandidate = candidate_;
                if (const Assets::AssetRegistryBuildReport validated = validationRegistry.Publish(std::move(diskCandidate));
                    validated.status == Assets::AssetRegistryBuildStatus::Failed)
                    return Result<std::string>::Failure(
                        MakeError(ProjectOpenErrors::DerivedStateFailed, "Asset registry candidate was rejected."));
                if (const auto saved =
                        Assets::AssetIndexStore::SaveAtomically(projectRoot_ / std::filesystem::path{ProjectLayout::AssetIndexPath},
                                                                validationRegistry.Snapshot());
                    saved.HasError())
                    return Result<std::string>::Failure(saved.ErrorValue());
                const Assets::AssetRegistryBuildReport report = registry_.Publish(std::move(candidate_));
                if (report.status == Assets::AssetRegistryBuildStatus::Failed)
                    return Result<std::string>::Failure(
                        MakeError(ProjectOpenErrors::DerivedStateFailed, "Validated asset registry publication failed."));
                evidence_ = {report.publishedRevision, report.status};
                return Result<std::string>::Success(std::to_string(report.publishedRevision.value));
            }

        private:
            Assets::AssetRegistry &registry_;
            CollisionInventoryEvidence &evidence_;
            std::filesystem::path projectRoot_;
            Assets::AssetRegistryCandidate candidate_;
            Application::ProjectCollisionFileSnapshot collision_;
        };

        class AssetRegistryProjectOpenContributor final : public IProjectOpenDerivedStateContributor {
        public:
            AssetRegistryProjectOpenContributor(Assets::AssetRegistry &registry, CollisionInventoryEvidence &evidence)
                : registry_(registry), evidence_(evidence) {}

            std::string_view Id() const noexcept override {
                return "horo.assets.registry";
            }

            Result<std::unique_ptr<IPreparedProjectOpenDerivedState>> Prepare(const std::filesystem::path &projectRoot,
                                                                              const CancellationToken &cancellation) override {
                if (cancellation.IsCancellationRequested())
                    return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Failure(MakeError(ProjectOpenErrors::Cancelled));
                auto metadata = Application::LoadProjectMetadata(projectRoot);
                if (metadata.HasError())
                    return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Failure(metadata.ErrorValue());
                auto collision = Application::LoadProjectCollisionSettings(projectRoot, metadata.Value().projectId);
                if (collision.HasError())
                    return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Failure(collision.ErrorValue());
                auto candidate = Assets::PrepareAssetRegistryCandidate(projectRoot);
                if (candidate.HasError())
                    return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Failure(candidate.ErrorValue());
                return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Success(
                    std::make_unique<PreparedAssetRegistryState>(registry_, evidence_, projectRoot, std::move(candidate).Value(),
                                                                 std::move(collision).Value()));
            }

        private:
            Assets::AssetRegistry &registry_;
            CollisionInventoryEvidence &evidence_;
        };

        /** @brief Admits project scope before any new project's registry is installed. */
        class SceneScopeProjectOpenContributor final : public IProjectOpenDerivedStateContributor {
        public:
            SceneScopeProjectOpenContributor(std::filesystem::path root, const Physics::PhysicsRuntimeMode mode)
                : root_(std::move(root)), mode_(mode) {}

            std::string_view Id() const noexcept override {
                return "horo.scene.project_scope";
            }

            Result<std::unique_ptr<IPreparedProjectOpenDerivedState>> Prepare(const std::filesystem::path &root,
                                                                              const CancellationToken &cancellation) override {
                if (cancellation.IsCancellationRequested())
                    return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Failure(MakeError(ProjectOpenErrors::Cancelled));
                if (const auto admitted = Application::Internal::ValidateEditorPreviewProjectScope(root_, root, mode_); admitted.HasError())
                    return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Failure(admitted.ErrorValue());
                return Result<std::unique_ptr<IPreparedProjectOpenDerivedState>>::Success(std::make_unique<PreparedScope>());
            }

        private:
            class PreparedScope final : public IPreparedProjectOpenDerivedState {
            public:
                Result<std::string> Install() override {
                    return Result<std::string>::Success("startup-project-scope");
                }
            };

            std::filesystem::path root_;
            Physics::PhysicsRuntimeMode mode_;
        };

        struct EditorGuiOptions {
            bool textPreview = false;
            bool exitAfterFirstFrame = false;
            std::uint64_t exitAfterFrames = 0;
            std::uint32_t frameRateLimit = 0;
            std::string rendererBackend;
            std::optional<EditorImageProviderInspection> imageProviderInspection;
            std::string projectRoot;
            std::optional<Application::Internal::ApprovedGameplayPackageArguments> gameplayPackages;
            std::optional<Physics::PhysicsRuntimeMode> physicsMode{Physics::PhysicsRuntimeMode::Null};
            std::string cookedRoot;
            std::string cookTarget;
            bool cookOptionsValid{true};
            std::optional<Assets::AssetId> playNavigationScene;
            std::optional<Assets::AssetId> playDecisionScene;
            std::vector<Application::Internal::CookedDecisionSceneBinding> playDecisionBindings;
            std::vector<Application::Internal::EditorPlayInspectionKey> playInspectionKeys;
            std::string playPerceptionPolicy;
            bool playDecisionDebug{};
            bool playDecisionSelectionValid{true};
            std::optional<Application::Internal::CommittedWorldSelection> playWorld;
            std::optional<Error> playWorldError;
            std::optional<Application::Internal::CommittedWorldInitialCell> playWorldCell;
            std::optional<Application::Internal::CommittedWorldLiveSelection> playWorldLiveCell;
            Runtime::SceneObjectId playWorldCamera;
            std::vector<Runtime::SceneObjectId> playWorldMeshes;
            bool playNavigationSceneValid{true};
            std::optional<Render::DirectionalShadowProfile> directionalShadows;
            bool cameraPreviewCrossFade{};
            std::optional<EditorViewportLightingProfile> lighting;
            Detail::EditorColorOptions color;
            std::optional<std::filesystem::path> lightingRoot;
            bool lightingRootValid{true};
            std::optional<Runtime::SceneObjectId> xrTrackingRoot;
            bool xrTrackingRootValid{true};
            std::optional<EditorXrInputPlayerSelection> xrInputPlayer;
            bool xrInputPlayerValid{true};
            bool xrSimulator{};
            bool xrEdit{};
            bool localAgent{true};
            EditorModelProviderOptions aiProviders;
            bool aiOperationLimitsValid{true};
            std::optional<bool> prefabGranted{false};
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
            bool qualifySurfaceLifecycle = false;
#endif
        };

#if defined(HORO_HAS_OPENXR_HOST)
        /** @brief Joins explicit invocation selection with installer selection before any native XR preparation. */
        [[nodiscard]] Result<Runtime::SceneObjectId> SelectedXrTrackingRoot(const EditorGuiOptions &options,
                                                                            const EditorOpenXRHostServices &host) {
            const auto selected = options.xrTrackingRoot.value_or(host.trackingRoot);
            if (!options.xrTrackingRootValid || !selected.IsValid() ||
                (options.xrTrackingRoot && host.trackingRoot.IsValid() && *options.xrTrackingRoot != host.trackingRoot))
                return Result<Runtime::SceneObjectId>::Failure(
                    MakeError(XR::XRErrors::OperationInvalid,
                              "Selected XR Play requires one explicit consistent authored tracking-root identity"));
            return Result<Runtime::SceneObjectId>::Success(selected);
        }
#endif

        struct EditorTextures {
            std::uintptr_t logo{0};
        };

        /** @brief Resolves packaged assets relative to the executable or application bundle. */
        [[nodiscard]] const std::filesystem::path &EditorAssetRoot() {
            static const std::filesystem::path root = [] {
                if (const char *basePath = SDL_GetBasePath(); basePath != nullptr && basePath[0] != '\0') {
                    return (std::filesystem::path{basePath} / HORO_EDITOR_PACKAGED_ASSET_ROOT_RELATIVE).lexically_normal();
                }
                return std::filesystem::path{};
            }();
            return root;
        }

        /** @brief Resolves one editor asset below the active asset root. */
        [[nodiscard]] std::string AssetPath(const char *rel) {
            return (EditorAssetRoot() / rel).string();
        }

        /** @brief Applies the shared Horo logo through SDL on window systems that support runtime icons. */
        void ApplyEditorWindowIcon(SDL_Window &window) {
            const std::string path = AssetPath("launcher/logo.png");
            int width = 0;
            int height = 0;
            int channels = 0;
            const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{stbi_load(path.c_str(), &width, &height, &channels, 4),
                                                                              &stbi_image_free};
            if (pixels == nullptr) {
                LOG_WARN("platform.assets", "Window icon not found at '%s'.", path.c_str());
                return;
            }
            if (width <= 0 || height <= 0) {
                LOG_WARN("platform.assets", "Window icon at '%s' has invalid dimensions.", path.c_str());
                return;
            }

            const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> icon{SDL_CreateSurfaceFrom(width, height,
                                                                                                         SDL_PIXELFORMAT_RGBA32,
                                                                                                         pixels.get(), width * 4),
                                                                                   &SDL_DestroySurface};
            if (icon == nullptr) {
                LOG_WARN("platform.sdl", "Unable to create the Horo Editor window icon: %s", SDL_GetError());
                return;
            }
            if (!SDL_SetWindowIcon(&window, icon.get()))
                LOG_WARN("platform.sdl", "Unable to apply the Horo Editor window icon: %s", SDL_GetError());
        }

        [[nodiscard]] bool LoadEditorCatalogResources(LocalizationService &localization) {
            const std::filesystem::path root = EditorAssetRoot() / "localization" / "editor";
            bool loadedAny = false;
            std::error_code error;
            if (!std::filesystem::exists(root, error))
                return false;
            for (const auto &entry : std::filesystem::directory_iterator(root, error)) {
                if (error || !entry.is_regular_file() || entry.path().extension() != ".json")
                    continue;
                LocalizationError loadError;
                loadedAny = localization.LoadCatalogFile(entry.path(), &loadError) || loadedAny;
            }
            return loadedAny;
        }

        [[nodiscard]] const ImWchar *BuildEditorGlyphRanges(ImFontAtlas &atlas) {
            // ImGui default ranges do not always include the small UI glyphs used
            // by the HTML mockups (arrows, multiplication sign, square icon,
            // middle dot). Without these, they render as '?' in the editor.
            static ImVector<ImWchar> ranges;
            if (ranges.empty()) {
                ImFontGlyphRangesBuilder builder;
                builder.AddRanges(atlas.GetGlyphRangesDefault());
                // Add Latin Extended-A for Turkish and other European characters
                static constexpr std::array<ImWchar, 3> latinExtendedA = {0x0100, 0x017F, 0};
                builder.AddRanges(latinExtendedA.data());

                builder.AddChar(0x00B7);  // ·
                builder.AddChar(0x00D7);  // ×
                builder.AddChar(0x2013);  // –
                builder.AddChar(0x2014);  // —
                builder.AddChar(0x2026);  // …
                builder.AddChar(0x2190);  // ←
                builder.AddChar(0x2191);  // ↑
                builder.AddChar(0x2192);  // →
                builder.AddChar(0x2193);  // ↓
                builder.AddChar(0x25A1);  // □
                builder.AddChar(0x25AA);  // ▪
                builder.AddChar(0x25AB);  // ▫
                builder.AddChar(0x2713);  // ✓
                builder.BuildRanges(&ranges);
            }
            return ranges.Data;
        }

        [[nodiscard]] float QueryRasterizerDensity(SDL_Window *window) {
#if defined(_WIN32)
            if (HoroQuest::port())
                return 2.0F;
#endif
            int windowW = 0;
            int windowH = 0;
            int drawableW = 0;
            int drawableH = 0;
            SDL_GetWindowSize(window, &windowW, &windowH);
            SDL_GetWindowSizeInPixels(window, &drawableW, &drawableH);
            if (windowW <= 0 || windowH <= 0) {
                return 1.0F;
            }
            const float scaleX = static_cast<float>(drawableW) / static_cast<float>(windowW);
            const float scaleY = static_cast<float>(drawableH) / static_cast<float>(windowH);
            const float scale = (scaleX < scaleY) ? scaleX : scaleY;
            return (scale > 1.0F) ? scale : 1.0F;
        }

        [[nodiscard]] Fonts LoadEditorFonts(ImFontAtlas &atlas, const float rasterizerDensity) {
            Fonts f;
            const ImWchar *ranges = BuildEditorGlyphRanges(atlas);
            ImFontConfig sansCfg{};
            sansCfg.OversampleH = 3;
            sansCfg.OversampleV = 2;
            sansCfg.RasterizerDensity = rasterizerDensity;
            ImFontConfig compactCfg{};
            compactCfg.OversampleH = 3;
            compactCfg.OversampleV = 2;
            compactCfg.RasterizerDensity = rasterizerDensity;
            ImFontConfig emphasisCfg{};
            emphasisCfg.OversampleH = 3;
            emphasisCfg.OversampleV = 2;
            emphasisCfg.RasterizerDensity = rasterizerDensity;
            const auto bundledSans = AssetPath("fonts/inter/InterVariable.ttf");
            auto regular = bundledSans;
            auto emphasis = bundledSans;
#if defined(_WIN32)
            if (const char *windows = std::getenv("WINDIR")) {
                const auto directory = std::filesystem::path{windows} / "Fonts";
                std::error_code error;
                if (std::filesystem::is_regular_file(directory / "segoeui.ttf", error)) {
                    regular = (directory / "segoeui.ttf").string();
                    emphasis = std::filesystem::is_regular_file(directory / "seguisb.ttf", error)
                                   ? (directory / "seguisb.ttf").string()
                                   : regular;
                }
            }
#endif
            f.sans = atlas.AddFontFromFileTTF(regular.c_str(), Theme::FontPx::Sans, &sansCfg, ranges);
            f.sansCompact = atlas.AddFontFromFileTTF(regular.c_str(), Theme::FontPx::SansCompact, &compactCfg, ranges);
            f.sansEmphasis = atlas.AddFontFromFileTTF(emphasis.c_str(), Theme::FontPx::SansEmphasis, &emphasisCfg, ranges);

            ImFontConfig iconCfg{};
            iconCfg.OversampleH = 3;
            iconCfg.OversampleV = 2;
            iconCfg.RasterizerDensity = rasterizerDensity;
            const std::span iconRanges = Ui::UiIconRegistry::MaterialSymbolGlyphRanges();
            f.monospace = atlas.AddFontFromFileTTF(AssetPath("fonts/ibm-plex-mono/IBMPlexMono-Regular.ttf").c_str(), Theme::FontPx::Sans,
                                                   &sansCfg, ranges);
            f.monospaceEmphasis = atlas.AddFontFromFileTTF(AssetPath("fonts/ibm-plex-mono/IBMPlexMono-SemiBold.ttf").c_str(),
                                                           Theme::FontPx::Sans, &sansCfg, ranges);
            f.codeFamilies.emplace_back("IBM Plex Mono", f.monospace, f.monospaceEmphasis);
            // Native font discovery stays in the executable composition root. Only loaded
            // atlas families are offered; the source widget never probes the filesystem.
            const auto addFamily = [&](const char *name, const char *path) {
                std::error_code error;
                if (!std::filesystem::is_regular_file(path, error))
                    return;
                if (auto *face = atlas.AddFontFromFileTTF(path, Theme::FontPx::Sans, &sansCfg, ranges))
                    f.codeFamilies.emplace_back(name, face, face);
            };
#if defined(__APPLE__)
            addFamily("Menlo", "/System/Library/Fonts/Menlo.ttc");
            addFamily("SF Mono", "/System/Library/Fonts/SFNSMono.ttf");
#elif defined(_WIN32)
            if (const char *windows = std::getenv("WINDIR")) {
                const auto font = std::filesystem::path{windows} / "Fonts" / "consola.ttf";
                addFamily("Consolas", font.string().c_str());
            }
#else
            addFamily("DejaVu Sans Mono", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf");
            addFamily("Liberation Mono", "/usr/share/fonts/truetype/liberation2/LiberationMono-Regular.ttf");
#endif
            f.icon = atlas.AddFontFromFileTTF(AssetPath("fonts/MaterialSymbolsOutlined.ttf").c_str(), Theme::FontPx::Icon, &iconCfg,
                                              iconRanges.data());
            return f;
        }

        /** @brief Matches the atlas allocation convention used by the Dear ImGui context. */
        struct EditorFontAtlasDeleter final {
            void operator()(ImFontAtlas *atlas) const noexcept {
                IM_DELETE(atlas);
            }
        };

        using EditorFontAtlasOwner = std::unique_ptr<ImFontAtlas, EditorFontAtlasDeleter>;

        [[nodiscard]] std::uintptr_t LoadEditorTexture(IEditorGuiRenderer &guiRenderer, const char *assetPath) {
            const std::string path = AssetPath(assetPath);
            int w = 0;
            int h = 0;
            int c = 0;
            auto *px = stbi_load(path.c_str(), &w, &h, &c, 4);
            if (!px) {
                LOG_WARN("platform.assets", "Editor texture not found at '%s'.", path.c_str());
                return 0;
            }
            if (w <= 0 || h <= 0) {
                stbi_image_free(px);
                LOG_WARN("platform.assets", "Editor texture at '%s' has invalid dimensions.", path.c_str());
                return 0;
            }
            const std::span pixels{px, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4U};
            const Result<std::uintptr_t> uploaded = guiRenderer.CreateTexture(EditorRgba8ImageView{
                .width = static_cast<std::uint32_t>(w),
                .height = static_cast<std::uint32_t>(h),
                .pixels = pixels,
            });
            stbi_image_free(px);
            if (uploaded.HasError()) {
                LOG_WARN("platform.assets", "Editor texture upload failed for '%s': %s", path.c_str(),
                         uploaded.ErrorValue().message.c_str());
                return 0;
            }
            return uploaded.Value();
        }

        [[nodiscard]] EditorTextures LoadEditorTextures(IEditorGuiRenderer &guiRenderer) {
            EditorTextures t;
            t.logo = LoadEditorTexture(guiRenderer, "launcher/logo.png");
            return t;
        }

        void DestroyEditorTextures(EditorTextures &textures, IEditorGuiRenderer &guiRenderer) noexcept {
            if (textures.logo != 0) {
                guiRenderer.DestroyTexture(textures.logo);
                textures.logo = 0;
            }
        }

        /** @brief Captures explicit host Physics ownership without claiming activation of an unknown world. */
        [[nodiscard]] CollisionActivationEvidence CaptureCollisionActivation(const Physics::PhysicsRuntimeMode mode) {
            CollisionActivationEvidence evidence{.revision = 1};
            if (mode == Physics::PhysicsRuntimeMode::Null)
                evidence.state = CollisionActivationState::NoPhysics;
            return evidence;
        }

        [[nodiscard]] std::string CurrentSystemErrorMessage() {
#if defined(_MSC_VER)
            if (std::array<char, 256> buffer{}; strerror_s(buffer.data(), buffer.size(), errno) == 0)
                return buffer.data();
            return "unknown system error";
#else
            return std::strerror(errno);
#endif
        }

        /** @brief Composes the editor's single local logging, metrics and profiler runtime. */
        [[nodiscard]] std::unique_ptr<Application::HostObservabilitySession> InitializeEditorObservability() {
            const char *sourceRevision = Application::Internal::ProductSourceRevision();
            Application::HostObservabilityConfiguration hostConfiguration{.logging = {.logDirectory = "~/.horo/logs",
                                                                                      .baseName = "horo-editor",
                                                                                      .hostName = "HoroEditor",
                                                                                      .hostVersion = HORO_ENGINE_VERSION_STRING,
                                                                                      .captureProcessFaults = true},
                                                                          .identity = {.processRole = "editor",
                                                                                       .engineVersion = HORO_ENGINE_VERSION_STRING,
                                                                                       .buildConfiguration = HORO_BUILD_CONFIGURATION,
                                                                                       .sourceRevision = sourceRevision}};
            hostConfiguration.summaries.push_back(&Runtime::SummarizeSaveTelemetry);
            hostConfiguration.summaryOnlyNamespaces.emplace_back(Runtime::SaveTelemetryDiagnosticNamespace);
            hostConfiguration.summaryOnlyNamespaces.emplace_back(Runtime::SaveDiagnosticErrorDomain);
            hostConfiguration.summaryOnlyNamespaces.emplace_back(Runtime::SaveDiagnosticCodeNamespace);
            auto session = Application::HostObservabilitySession::Start(std::move(hostConfiguration));
            if (session == nullptr)
                std::fprintf(stderr, "[Observability] local runtime initialization failed; emergency logging remains available\n");
            return session;
        }

        struct EditorTelemetry {
            Telemetry::Gauge frameNumber;
            Telemetry::Gauge frameDuration;
            Telemetry::Gauge presentCallDuration;
            Telemetry::Gauge nativeFeedbackSupported;
            Telemetry::Gauge pacingMissedDeadlines;
            Telemetry::Gauge droppedRecords;
            Telemetry::Gauge sinkFailures;
            Prefab::PrefabMetricHandles prefab;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            XR::OpenXRInternal::NativeFrameMetricHandles xr;
#endif
        };

        [[nodiscard]] EditorTelemetry RegisterEditorTelemetry() {
            using enum Telemetry::MetricUnit;
            return {
                .frameNumber =
                    Telemetry::Runtime::RegisterGauge({.name = "horo.editor.frame.number", .subsystem = "Editor.Runtime", .unit = Count}),
                .frameDuration = Telemetry::Runtime::RegisterGauge(
                    {.name = "horo.editor.frame.duration", .subsystem = "Editor.Runtime", .unit = Seconds}),
                .presentCallDuration = Telemetry::Runtime::RegisterGauge(
                    {.name = "horo.editor.present.call_duration", .subsystem = "Editor.Runtime", .unit = Seconds}),
                .nativeFeedbackSupported = Telemetry::Runtime::RegisterGauge(
                    {.name = "horo.editor.present.native_feedback_supported", .subsystem = "Editor.Runtime", .unit = Count}),
                .pacingMissedDeadlines = Telemetry::Runtime::RegisterGauge(
                    {.name = "horo.editor.pacing.missed_deadlines", .subsystem = "Editor.Runtime", .unit = Count}),
                .droppedRecords = Telemetry::Runtime::RegisterGauge(
                    {.name = "horo.observability.records.dropped", .subsystem = "Foundation.Observability", .unit = Count}),
                .sinkFailures = Telemetry::Runtime::RegisterGauge(
                    {.name = "horo.observability.sink.failures", .subsystem = "Foundation.Observability", .unit = Count}),
                .prefab = Prefab::RegisterPrefabMetricHandles(Telemetry::MetricCollectionLevel::Detailed, true),
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                .xr = XR::OpenXRInternal::RegisterNativeFrameMetricHandles(),
#endif
            };
        }

        // Shared components and the welcome screen renderer live under src/editor/design_system and src/editor/screens.
        // Modal implementations live under src/editor/modals.
    }  // namespace

    /** @brief Parses one cap value; the invalid sentinel is rejected by the typed pacing policy. */
    [[nodiscard]] static std::uint32_t ParseFrameRateLimit(const std::string_view value) noexcept {
        std::uint32_t limit{};
        if (const auto parsed = std::from_chars(value.data(), value.data() + value.size(), limit);
            parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size())
            return limit;
        return 1001;
    }

    /** @brief Identifies the one pending option value without stringly typed parser state. */
    enum class PendingEditorOption : std::uint8_t {
        None,
        Renderer,
        Project,
        Physics,
        Prefab,
        CookedRoot,
        CookTarget,
        PlayNavigationScene,
        PlayDecisionScene,
        FrameRateLimit,
        ExitAfterFrames,
        XrTrackingRoot,
        XrInputPlayer,
        AiSessionOperations,
        AiProjectOperations
    };

    /** @brief Consumes one value before interpreting flag syntax, preserving existing argument ordering. */
    [[nodiscard]] static bool ConsumeEditorOptionValue(const std::string_view value, PendingEditorOption &pending,
                                                       EditorGuiOptions &opts) noexcept {
        using enum PendingEditorOption;
        const auto option = std::exchange(pending, None);
        switch (option) {
            case Renderer:
                opts.rendererBackend = value;
                return true;
            case Project:
                opts.projectRoot = value;
                return true;
            case Physics:
                opts.physicsMode = Application::Internal::ParseScenePhysicsHostMode(value);
                return true;
            case Prefab:
                if (value == "grant")
                    opts.prefabGranted = true;
                else if (value == "deny")
                    opts.prefabGranted = false;
                else
                    opts.prefabGranted.reset();
                return true;
            case CookedRoot:
                opts.cookedRoot = value;
                opts.cookOptionsValid = !value.empty();
                return true;
            case CookTarget:
                opts.cookTarget = value;
                opts.cookOptionsValid = !value.empty();
                return true;
            case PlayNavigationScene: {
                const auto selected = Assets::AssetId::Parse(value);
                opts.playNavigationSceneValid =
                    opts.playNavigationSceneValid && !opts.playNavigationScene && selected.HasValue() && selected.Value().IsValid();
                if (opts.playNavigationSceneValid)
                    opts.playNavigationScene = selected.Value();
                return true;
            }
            case PlayDecisionScene: {
                const auto selected = Assets::AssetId::Parse(value);
                opts.playDecisionSelectionValid =
                    opts.playDecisionSelectionValid && !opts.playDecisionScene && selected.HasValue() && selected.Value().IsValid();
                if (opts.playDecisionSelectionValid)
                    opts.playDecisionScene = selected.Value();
                return true;
            }
            case FrameRateLimit:
                opts.frameRateLimit = ParseFrameRateLimit(value);
                return true;
            case ExitAfterFrames:
                if (const auto parsed = std::from_chars(value.data(), value.data() + value.size(), opts.exitAfterFrames);
                    parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
                    opts.exitAfterFrames = 0;
                return true;
            case XrTrackingRoot: {
                std::uint64_t identity{};
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), identity);
                opts.xrTrackingRootValid = opts.xrTrackingRootValid && !opts.xrTrackingRoot && identity != 0 && parsed.ec == std::errc{} &&
                                           parsed.ptr == value.data() + value.size();
                if (opts.xrTrackingRootValid)
                    opts.xrTrackingRoot = Runtime::SceneObjectId{identity};
                return true;
            }
            case XrInputPlayer: {
                unsigned player{};
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), player);
                opts.xrInputPlayerValid = opts.xrInputPlayerValid && !opts.xrInputPlayer && parsed.ec == std::errc{} &&
                                          parsed.ptr == value.data() + value.size() &&
                                          player <= (std::numeric_limits<Input::PlayerId>::max)();
                if (opts.xrInputPlayerValid)
                    opts.xrInputPlayer = EditorXrInputPlayerSelection{static_cast<Input::PlayerId>(player)};
                return true;
            }
            case AiSessionOperations:
            case AiProjectOperations: {
                auto &limit = option == AiSessionOperations ? opts.aiProviders.limits.session : opts.aiProviders.limits.project;
                std::uint32_t count{};
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), count);
                opts.aiOperationLimitsValid =
                    opts.aiOperationLimitsValid && !limit && parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size();
                if (opts.aiOperationLimitsValid)
                    limit = count;
                return true;
            }
            case None:
                return false;
        }
        return false;
    }

    /** @brief Applies one independent flag or records which value the next argument owns. */
    static void ApplyEditorOptionFlag(const std::string_view argument, PendingEditorOption &pending, EditorGuiOptions &opts) noexcept {
        using enum PendingEditorOption;
        if (argument == "--text-preview")
            opts.textPreview = true;
        else if (argument == "--exit-after-first-frame")
            opts.exitAfterFirstFrame = true;
        else if (argument == "--camera-preview-cross-fade")
            opts.cameraPreviewCrossFade = true;
        else if (argument == "--local-agent")
            opts.localAgent = true;
        else if (argument == "--ai-local-only")
            opts.aiProviders.policy = EditorModelProviderPolicy::LocalOnly;
        else if (argument == "--ai-session-operations")
            pending = AiSessionOperations;
        else if (argument == "--ai-project-operations")
            pending = AiProjectOperations;
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
        else if (argument == "--qualify-opengl-surface-lifecycle")
            opts.qualifySurfaceLifecycle = true;
#endif
        else if (argument == "--frame-rate-limit")
            pending = FrameRateLimit;
        else if (argument == "--exit-after-frames")
            pending = ExitAfterFrames;
        else if (argument == "--xr-edit")
            opts.xrEdit = true;
        else if (argument == "--xr-tracking-root")
            pending = XrTrackingRoot;
        else if (argument.starts_with("--xr-tracking-root=")) {
            pending = XrTrackingRoot;
            static_cast<void>(ConsumeEditorOptionValue(argument.substr(std::string_view{"--xr-tracking-root="}.size()), pending, opts));
        } else if (argument == "--xr-input-player")
            pending = XrInputPlayer;
        else if (argument.starts_with("--xr-input-player=")) {
            pending = XrInputPlayer;
            static_cast<void>(ConsumeEditorOptionValue(argument.substr(std::string_view{"--xr-input-player="}.size()), pending, opts));
        } else if (argument.starts_with("--renderer="))
            opts.rendererBackend = std::string{argument.substr(std::string_view{"--renderer="}.size())};
        else if (argument == "--renderer")
            pending = Renderer;
        else if (argument == "--project")
            pending = Project;
        else if (argument.starts_with("--physics="))
            opts.physicsMode = Application::Internal::ParseScenePhysicsHostMode(argument.substr(std::string_view{"--physics="}.size()));
        else if (argument == "--physics")
            pending = Physics;
        else if (argument == "--prefab")
            pending = Prefab;
        else if (argument == "--cooked-root")
            pending = CookedRoot;
        else if (argument == "--cook-target")
            pending = CookTarget;
        else if (argument == "--play-navigation-scene")
            pending = PlayNavigationScene;
        else if (argument == "--play-ai-scene")
            pending = PlayDecisionScene;
        else if (argument.starts_with("--play-navigation-scene=")) {
            pending = PlayNavigationScene;
            static_cast<void>(
                ConsumeEditorOptionValue(argument.substr(std::string_view{"--play-navigation-scene="}.size()), pending, opts));
        } else if (argument.starts_with("--cooked-root="))
            opts.cookedRoot = argument.substr(std::string_view{"--cooked-root="}.size());
        else if (argument.starts_with("--cook-target="))
            opts.cookTarget = argument.substr(std::string_view{"--cook-target="}.size());
    }

    /** @brief Reads one explicit Metal lighting family root, independent of executable-relative default assets. */
    static void ParseEditorLightingRoot(EditorGuiOptions &options, std::span<char *const> arguments) {
        const auto root = Detail::ReadLightingOption(arguments, "--lighting-root");
        if (root.state == Detail::LightingOptionState::Invalid) {
            options.lightingRootValid = false;
            return;
        }
        if (root.state == Detail::LightingOptionState::Value) {
            options.lightingRoot = std::filesystem::path{root.value};
            options.lightingRootValid = options.lightingRoot->is_absolute();
        }
    }

    /** @brief Reads the startup cell and exact camera and draw object identities for canonical Play. */
    static Result<void> ReadEditorPlayWorldCell(const std::span<char *> arguments, std::size_t &index, EditorGuiOptions &options) {
        using namespace Application::Internal;
        const auto invalid = [] {
            return Result<void>::Failure(
                MakeError(WorldStreaming::WorldArtifactErrors::Invalid,
                          "Use --play-world-cell <x> <y> <z> <lod> <layer> <occurrence> <definition> <revision> <camera> <draw-ids>."));
        };
        constexpr std::size_t Arguments = CommittedWorldCellArgumentCount + 2;
        if (options.playWorldCell || arguments.size() - index <= Arguments)
            return invalid();
        auto cell = ParseCommittedWorldInitialCell(arguments.subspan(index + 1, CommittedWorldCellArgumentCount));
        if (cell.HasError())
            return Result<void>::Failure(cell.ErrorValue());
        const auto object = [](const std::string_view text) {
            Runtime::SceneObjectId id;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id.value);
            return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() ? id : Runtime::SceneObjectId{};
        };
        const auto camera = object(arguments[index + Arguments - 1]);
        std::string_view input{arguments[index + Arguments]};
        std::vector<Runtime::SceneObjectId> meshes;
        while (!input.empty()) {
            const auto separator = input.find(',');
            const auto id = object(input.substr(0, separator));
            if (!id.IsValid() || meshes.size() == 64 || (!meshes.empty() && meshes.back() >= id))
                return invalid();
            meshes.push_back(id);
            if (separator == std::string_view::npos)
                break;
            input.remove_prefix(separator + 1);
            if (input.empty())
                return invalid();
        }
        if (!camera.IsValid() || meshes.empty())
            return invalid();
        options.playWorldCell = cell.Value();
        options.playWorldCamera = camera;
        options.playWorldMeshes = std::move(meshes);
        index += Arguments;
        return Result<void>::Success();
    }

    /** @brief Reads one explicitly bounded live cell demand independently of the mount option order. */
    static Result<void> ReadEditorPlayWorldLiveCell(std::span<char *> arguments, std::size_t &index, EditorGuiOptions &options) {
        using namespace Application::Internal;
        constexpr auto Count = CommittedWorldCellArgumentCount + 3;
        if (options.playWorldLiveCell || arguments.size() - index <= Count)
            return Result<void>::Failure(
                MakeError(WorldStreaming::WorldArtifactErrors::Invalid,
                          "Use --play-world-live-cell <x> <y> <z> <lod> <layer> <occurrence> <definition> <revision> "
                          "<frame-ns> <unit-ns> <maximum-entities> once."));
        const auto selected = ParseCommittedWorldInitialCell(arguments.subspan(index + 1, CommittedWorldCellArgumentCount));
        if (selected.HasError())
            return Result<void>::Failure(selected.ErrorValue());
        const auto limits = ParseMountedWorldLiveLimits(arguments.subspan(index + 1 + CommittedWorldCellArgumentCount, 3));
        if (limits.HasError())
            return Result<void>::Failure(limits.ErrorValue());
        options.playWorldLiveCell = CommittedWorldLiveSelection{limits.Value(), selected.Value()};
        index += Count;
        return Result<void>::Success();
    }

    /** @brief Parses one exact durable controller-to-Decision activation selection. */
    [[nodiscard]] static bool ReadEditorPlayDecision(std::span<char *> args, std::size_t &index, EditorGuiOptions &options) {
        if (args.size() - index <= 2 || options.playDecisionBindings.size() == AI::MaximumAiSceneAgents)
            return false;
        const std::string_view controller{args[index + 1]};
        std::uint64_t id{};
        const auto parsed = std::from_chars(controller.data(), controller.data() + controller.size(), id);
        if (parsed.ec != std::errc{} || parsed.ptr != controller.data() + controller.size())
            return false;
        const auto type = AI::ControllerTypeId::Create(id);
        const auto asset = Assets::AssetId::Parse(args[index + 2]);
        if (type.HasError() || asset.HasError() || !asset.Value().IsValid() ||
            std::ranges::any_of(options.playDecisionBindings, [&](const auto &binding) {
            return binding.controller == type.Value();
        }))
            return false;
        options.playDecisionBindings.push_back({type.Value(), asset.Value(), {}});
        index += 2;
        return true;
    }

    /** @brief Admits one explicit schema-scoped Blackboard disclosure for the same cooked Play project. */
    [[nodiscard]] static bool ReadEditorPlayInspectionKey(std::span<char *> args, std::size_t &index, EditorGuiOptions &options) {
        if (args.size() - index <= 2 || options.playInspectionKeys.size() >= AI::MaximumBlackboardKeys)
            return false;
        const auto decimal = [](const std::string_view text, std::uint64_t &value) {
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
            return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
        };
        std::uint64_t schemaId{}, keyId{};
        if (!decimal(args[index + 1], schemaId) || !decimal(args[index + 2], keyId))
            return false;
        const auto schema = AI::BlackboardSchemaId::Create(schemaId);
        const auto key = AI::BlackboardKeyId::Create(keyId);
        if (schema.HasError() || key.HasError())
            return false;
        const Application::Internal::EditorPlayInspectionKey selected{schema.Value(), key.Value()};
        if (std::ranges::find(options.playInspectionKeys, selected) != options.playInspectionKeys.end())
            return false;
        options.playInspectionKeys.push_back(selected);
        index += 2;
        return true;
    }

    [[nodiscard]] static EditorGuiOptions ParseOptions(const std::span<char *> args) noexcept {
        using enum PendingEditorOption;
        EditorGuiOptions opts;
        opts.directionalShadows = Detail::ParseDirectionalShadowArguments(args);
        opts.lighting = Detail::ParseEditorLightingArguments(args);
        opts.color = Detail::ParseEditorColorArguments(args);
        ParseEditorLightingRoot(opts, args);
        opts.xrSimulator = std::ranges::any_of(args, [](const char *value) {
            return std::string_view{value} == "--xr-simulator";
        });
        PendingEditorOption pending = None;
        for (std::size_t index = 1; index < args.size(); ++index) {
            const std::string_view argument{args[index]};
            if (ConsumeEditorOptionValue(argument, pending, opts))
                continue;
            if (argument == "--play-ai-decision") {
                if (!ReadEditorPlayDecision(args, index, opts)) {
                    opts.playDecisionSelectionValid = false;
                    break;
                }
                continue;
            }
            if (argument == "--play-ai-inspect-key") {
                if (!ReadEditorPlayInspectionKey(args, index, opts)) {
                    opts.playDecisionSelectionValid = false;
                    break;
                }
                continue;
            }
            if (argument == "--play-ai-debug") {
                opts.playDecisionDebug = true;
                continue;
            }
            if (argument == "--play-ai-perception-policy") {
                if (index + 1 >= args.size() || !opts.playPerceptionPolicy.empty() || !*args[index + 1] ||
                    std::string_view{args[index + 1]}.starts_with("--")) {
                    opts.playDecisionSelectionValid = false;
                    break;
                }
                opts.playPerceptionPolicy = args[++index];
                continue;
            }
            if (argument == "--play-world-cell") {
                if (auto cell = ReadEditorPlayWorldCell(args, index, opts); cell.HasError()) {
                    opts.playWorldError = cell.ErrorValue();
                    break;
                }
                continue;
            }
            if (argument == "--play-world-live-cell") {
                if (auto cell = ReadEditorPlayWorldLiveCell(args, index, opts); cell.HasError()) {
                    opts.playWorldError = cell.ErrorValue();
                    break;
                }
                continue;
            }
            if (argument != "--play-world-mount") {
                ApplyEditorOptionFlag(argument, pending, opts);
                continue;
            }
            using namespace Application::Internal;
            if (opts.playWorld || args.size() - index <= CommittedWorldSelectionArgumentCount) {
                opts.playWorldError = MakeError(WorldStreaming::WorldArtifactErrors::Invalid,
                                                "Use --play-world-mount <root> <target> <manifest SHA-256> <index AssetId> <dependency "
                                                "AssetId> <x-mm> <y-mm> <z-mm> once.");
                break;
            }
            auto selected = ParseCommittedWorldSelection(args.subspan(index + 1, CommittedWorldSelectionArgumentCount));
            if (selected.HasError()) {
                opts.playWorldError = selected.ErrorValue();
                break;
            }
            opts.playWorld.emplace(std::move(selected).Value());
            index += CommittedWorldSelectionArgumentCount;
        }
        if (pending == FrameRateLimit)
            opts.frameRateLimit = 1001;
        if (pending == Physics)
            opts.physicsMode.reset();
        if (pending == Prefab)
            opts.prefabGranted.reset();
        if (pending == XrTrackingRoot)
            opts.xrTrackingRootValid = false;
        if (pending == XrInputPlayer)
            opts.xrInputPlayerValid = false;
        if (pending == AiSessionOperations || pending == AiProjectOperations)
            opts.aiOperationLimitsValid = false;
        if (pending == PlayNavigationScene)
            opts.playNavigationSceneValid = false;
        if (pending == PlayDecisionScene)
            opts.playDecisionSelectionValid = false;
        if (pending == CookedRoot || pending == CookTarget || opts.cookedRoot.empty() != opts.cookTarget.empty())
            opts.cookOptionsValid = false;
        return opts;
    }

    namespace {
        [[nodiscard]] const Render::RenderBackendModuleInfo *ResolveCompiledBackendModuleInfo(
            const std::string_view requestedBackend) noexcept {
#if defined(HORO_HAS_RENDER_OPENGL)
            if (requestedBackend.empty() || requestedBackend == "opengl")
                return &Render::GetOpenGLRenderBackendModuleInfo();
#endif
#if defined(HORO_HAS_RENDER_METAL)
            if (requestedBackend.empty() || requestedBackend == "metal")
                return &Render::GetMetalRenderBackendModuleInfo();
#endif
#if defined(HORO_HAS_RENDER_VULKAN)
            if (requestedBackend == "vulkan")
                return &Render::GetVulkanRenderBackendModuleInfo();
#endif
            return nullptr;
        }

        [[nodiscard]] RendererAvailabilitySnapshot BuildRendererAvailabilitySnapshot(const std::string_view activeBackendId) {
            std::vector<RendererBackendAvailability> entries;
            entries.reserve(3);
#if defined(HORO_HAS_RENDER_OPENGL)
            entries.push_back(RendererBackendAvailability{"opengl",
                                                          "OpenGL",
                                                          activeBackendId == "opengl" ? RendererAvailabilityState::Active
                                                                                      : RendererAvailabilityState::Available,
                                                          {}});
#else
            entries.push_back(RendererBackendAvailability{"opengl", "OpenGL", RendererAvailabilityState::NotInstalled,
                                                          "OpenGL renderer component is not installed in this editor build."});
#endif
#if defined(HORO_HAS_RENDER_METAL)
            entries.push_back(RendererBackendAvailability{"metal",
                                                          "Metal",
                                                          activeBackendId == "metal" ? RendererAvailabilityState::Active
                                                                                     : RendererAvailabilityState::Available,
                                                          {}});
#else
            entries.emplace_back("metal", "Metal", RendererAvailabilityState::NotInstalled,
                                 "Metal renderer component is not installed in this editor build.");
#endif
#if defined(HORO_HAS_RENDER_VULKAN)
            entries.emplace_back("vulkan", "Vulkan", RendererAvailabilityState::InstalledUnchecked,
                                 "Vulkan interactive presentation qualification is pending.");
#else
            entries.emplace_back("vulkan", "Vulkan", RendererAvailabilityState::NotInstalled,
                                 "Vulkan renderer component is not installed in this editor build.");
#endif
            return RendererAvailabilitySnapshot{std::move(entries), std::string{activeBackendId}};
        }

        [[nodiscard]] int RelaunchEditorForProject(const char *executable, const EditorRendererRestartRequest &request,
                                                   const EditorGuiOptions &options) {
            if (options.xrEdit) {
                std::fprintf(stderr, "Restart with the explicitly authorized native XR host and --xr-edit to preserve XR Edit.\n");
                return 1;
            }
            if (options.playWorld) {
                const auto error = MakeError(WorldStreaming::WorldArtifactErrors::Unsupported,
                                             "Restart with the same explicitly authorized project and committed World selection to "
                                             "preserve mounted World Play.");
                std::fprintf(stderr, "[%s/%s] %s\n", error.domain.Value().c_str(), error.code.Value().c_str(), error.message.c_str());
                return 1;
            }
            if (options.color.root || options.color.lookRoot || options.color.settingsRequested || options.lightingRoot) {
                const auto error = MakeError(Render::ColorPipelineErrors::IncompatibleInput,
                                             "Project restart would replace an explicitly requested color/lighting profile. Start the "
                                             "project with compatible renderer settings and the complete explicit profile.");
                std::fprintf(stderr, "[%s/%s] %s\n", error.domain.Value().c_str(), error.code.Value().c_str(), error.message.c_str());
                return 1;
            }
            std::vector<std::string> arguments{executable,
                                               "--renderer",
                                               request.backendId,
                                               "--project",
                                               request.projectRoot,
                                               "--physics",
                                               std::string{Application::Internal::ScenePhysicsHostModeName(options.physicsMode.value())}};
            arguments.insert(arguments.end(), {"--prefab", options.prefabGranted.value() ? "grant" : "deny"});
            if (options.localAgent)
                arguments.emplace_back("--local-agent");
            if (options.aiProviders.policy == EditorModelProviderPolicy::LocalOnly)
                arguments.emplace_back("--ai-local-only");
            if (options.aiProviders.limits.session)
                arguments.insert(arguments.end(), {"--ai-session-operations", std::to_string(*options.aiProviders.limits.session)});
            if (options.aiProviders.limits.project)
                arguments.insert(arguments.end(), {"--ai-project-operations", std::to_string(*options.aiProviders.limits.project)});
            if (!options.cookedRoot.empty()) {
                arguments.insert(arguments.end(), {"--cooked-root", options.cookedRoot, "--cook-target", options.cookTarget});
            }
            if (options.playNavigationScene)
                arguments.insert(arguments.end(), {"--play-navigation-scene", options.playNavigationScene->ToString()});
            std::error_code identityError;
            if (options.playDecisionScene && std::filesystem::equivalent(options.projectRoot, request.projectRoot, identityError) &&
                !identityError) {
                arguments.insert(arguments.end(), {"--play-ai-scene", options.playDecisionScene->ToString()});
                for (const auto &binding : options.playDecisionBindings)
                    arguments.insert(arguments.end(),
                                     {"--play-ai-decision", std::to_string(binding.controller.Value()), binding.artifact.ToString()});
                for (const auto &key : options.playInspectionKeys)
                    arguments.insert(arguments.end(),
                                     {"--play-ai-inspect-key", std::to_string(key.schema.Value()), std::to_string(key.key.Value())});
                if (!options.playPerceptionPolicy.empty())
                    arguments.insert(arguments.end(), {"--play-ai-perception-policy", options.playPerceptionPolicy});
                if (options.playDecisionDebug)
                    arguments.emplace_back("--play-ai-debug");
            }
            std::vector<char *> nativeArguments;
            nativeArguments.reserve(arguments.size() + 1);
            for (std::string &argument : arguments) {
                nativeArguments.emplace_back(argument.data());
            }
            nativeArguments.emplace_back(nullptr);

#if defined(_WIN32)
            _execvp(executable, nativeArguments.data());
#else
            execvp(executable, nativeArguments.data());
#endif
            const std::string errorMessage = CurrentSystemErrorMessage();
            std::fprintf(stderr, "Unable to restart HoroEditor for renderer '%s': %s\n", request.backendId.c_str(), errorMessage.c_str());
            return 1;
        }

        [[nodiscard]] bool InitializeSdlAndCreateWindow(SDL_Window *&window,
                                                        const Render::RenderHostWindowRequirements &windowRequirements) {
            SDL_WindowFlags rendererWindowFlag = 0;
            switch (windowRequirements.presentation) {
                case Render::RenderPresentationKind::OpenGL:
                    rendererWindowFlag = SDL_WINDOW_OPENGL;
                    break;
                case Render::RenderPresentationKind::Metal:
                    rendererWindowFlag = SDL_WINDOW_METAL;
                    break;
                case Render::RenderPresentationKind::Vulkan:
                    rendererWindowFlag = SDL_WINDOW_VULKAN;
                    break;
                default:
                    LOG_CRITICAL("editor.renderer", "Selected renderer does not describe an interactive host window.");
                    return false;
            }

            if (!SDL_SetAppMetadata("Horo Editor", HORO_ENGINE_VERSION_STRING, HORO_EDITOR_APP_ID))
                LOG_WARN("platform.sdl", "Unable to set Horo Editor application metadata: %s", SDL_GetError());
            if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
                const char *err = SDL_GetError();
                LOG_CRITICAL("platform.sdl", "SDL_Init failed: %s", err);
                std::fprintf(stderr, "SDL_Init: %s\n", err);
                return false;
            }
            if (windowRequirements.presentation == Render::RenderPresentationKind::OpenGL) {
                SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
                SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
                SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
            }

            SDL_WindowFlags windowFlags = rendererWindowFlag;
            if (windowRequirements.resizable)
                windowFlags |= SDL_WINDOW_RESIZABLE;
            if (windowRequirements.highPixelDensity)
                windowFlags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
            window = SDL_CreateWindow("Horo Editor", 1000, 760, windowFlags);
            if (!window) {
                LOG_CRITICAL("platform.sdl", "SDL_CreateWindow failed: %s", SDL_GetError());
                SDL_Quit();
                return false;
            }
            ApplyEditorWindowIcon(*window);

            return true;
        }

        void ApplySavedThemePreference(const ConfigurationSnapshot &configuration, const EditorSettings &settings) {
            const auto &overridePath = std::get<std::string>(configuration.Get(SettingKey{"editor.theme.override_path"}));
            if (const int active = Theme::GetActiveThemeIndex();
                !overridePath.empty() && active >= 0 && static_cast<std::size_t>(active) < Theme::GetThemeList().size() &&
                Theme::GetThemeList()[static_cast<std::size_t>(active)].sourcePath == overridePath)
                return;
            int selected = static_cast<int>(settings.themePreset);
            const auto &themes = Theme::GetThemeList();
            for (std::size_t index = 0; index < themes.size(); ++index) {
                if (!settings.themeId.empty() && themes[index].id == settings.themeId)
                    selected = static_cast<int>(index);
            }
            Theme::SelectThemeByIndex(selected);
        }

        void ActivateInitialLocale(const EditorSettings &initialSettings, LocalizationService &localization) {
            LocalizationError localizationError;
            if (const auto locale = LocaleTag::Parse(initialSettings.languageTag); locale.has_value()) {
                if (localization.Prepare(*locale, &localizationError)) {
                    (void)localization.ActivatePrepared(&localizationError);
                    LOG_INFO("editor.startup", "Activated language tag: '%s'", locale->value.c_str());
                } else {
                    LOG_WARN("editor.startup", "Failed to prepare language tag '%s': %s", locale->value.c_str(),
                             localizationError.message.c_str());
                }
            } else {
                LOG_WARN("editor.startup", "Failed to parse language tag: '%s'", initialSettings.languageTag.c_str());
            }
        }

        struct EditorRenderComposition {
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            Application::Internal::OpenXRApplicationSession *xrSession{}; /**< Startup-owned native parents survive this renderer. */
#endif
#if defined(HORO_HAS_RENDER_OPENGL)
            std::unique_ptr<Render::IOpenGLPresentationPort> openGlPresentationPort;
#endif
#if defined(HORO_HAS_RENDER_METAL)
            std::unique_ptr<Render::IMetalPresentationPort> metalPresentationPort;
            std::unique_ptr<Render::MetalEditorGraphicsBridge> metalGraphicsBridge;
#endif
#if defined(HORO_HAS_RENDER_VULKAN)
            std::unique_ptr<SdlVulkanPresentationPort> vulkanPresentationPort;
            std::unique_ptr<Render::Detail::VulkanEditorGraphicsBridge> vulkanGraphicsBridge;
            EditorViewportRendererVulkan *desktopCanvasViewport{}; /**< Borrows the installed base Vulkan viewport. */
            std::optional<EditorVulkanWorldCanvasCook> sceneCanvasConsumer;
#endif
            std::unique_ptr<Render::RenderFrontend> frontend;
            std::unique_ptr<IEditorGuiRenderer> guiRenderer;
            std::unique_ptr<IEditorViewportRenderer> viewportRenderer;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            EditorViewportRendererVulkan *xrViewport{}; /**< Borrow of the exact selected concrete viewport, never a downcast. */
            std::unique_ptr<Application::Internal::OpenXRPlayHost> xrPlay;
#endif
            std::shared_ptr<Application::Internal::SimulatorPlayHost> simulator;
            std::unique_ptr<XRSimulatorModel> simulatorModel;
            EditorSimulatorSelection simulatorSelection;
            Render::RenderTargetHandle viewportTarget;
            std::optional<Application::Internal::RuntimeUiPaintPort> uiRetirement;
            bool retirementBegun{false};
            std::optional<Error> retirementFailure;
        };

        [[nodiscard]] Error MakeEditorRendererError(const char *code, std::string message) {
            return Error{.code = ErrorCode{code},
                         .domain = ErrorDomainId{"horo.editor.renderer"},
                         .severity = ErrorSeverity::Critical,
                         .message = std::move(message)};
        }

        /** @brief Preserves the independently reported finite binary display scale as an exact reduced rational. */
        [[nodiscard]] Result<Runtime::Ui::UiCanvasDeviceScale> RuntimeUiDisplayScale(const float scale) {
            using Scale = Result<Runtime::Ui::UiCanvasDeviceScale>;
            if (!std::isfinite(scale) || scale <= 0.0F)
                return Scale::Failure(MakeError(Runtime::Ui::UiErrors::CanvasSpaceInvalid, SDL_GetError()));
            int exponent{};
            const auto fraction = std::frexp(scale, &exponent);
            exponent -= std::numeric_limits<float>::digits;
            std::uint64_t numerator = static_cast<std::uint32_t>(std::ldexp(fraction, std::numeric_limits<float>::digits));
            while ((numerator & 1U) == 0U) {
                numerator >>= 1;
                ++exponent;
            }
            if (exponent < -32 || exponent > 32)
                return Scale::Failure(MakeError(Runtime::Ui::UiErrors::CanvasSpaceOverflow));
            std::uint64_t denominator = 1;
            if (exponent >= 0)
                numerator <<= exponent;
            else
                denominator <<= -exponent;
            const auto common = std::gcd(numerator, denominator);
            numerator /= common;
            denominator /= common;
            if (numerator > (std::numeric_limits<std::uint32_t>::max)() || denominator > (std::numeric_limits<std::uint32_t>::max)())
                return Scale::Failure(MakeError(Runtime::Ui::UiErrors::CanvasSpaceOverflow));
            return Scale::Success({static_cast<std::uint32_t>(numerator), static_cast<std::uint32_t>(denominator)});
        }

        /** @brief Converts actual logical-window safe bounds into the same committed drawable's physical coordinate space. */
        [[nodiscard]] Result<Runtime::Ui::UiCanvasViewportEvidence> CaptureRuntimeUiOutput(SDL_Window &window,
                                                                                           const Render::FramebufferExtent pixels) {
            using Output = Result<Runtime::Ui::UiCanvasViewportEvidence>;
            int width{};
            int height{};
            SDL_Rect safe{};
            if (!SDL_GetWindowSize(&window, &width, &height) || !SDL_GetWindowSafeArea(&window, &safe))
                return Output::Failure(MakeError(Runtime::Ui::UiErrors::CanvasSpaceInvalid, SDL_GetError()));
            if (width <= 0 || height <= 0 || safe.x < 0 || safe.y < 0 || safe.w <= 0 || safe.h <= 0 || safe.x > width || safe.y > height ||
                safe.w > width - safe.x || safe.h > height - safe.y)
                return Output::Failure(MakeError(Runtime::Ui::UiErrors::CanvasSpaceInvalid));
            const auto scale = RuntimeUiDisplayScale(SDL_GetWindowDisplayScale(&window));
            if (scale.HasError())
                return Output::Failure(scale.ErrorValue());
            const auto inset = [](const int logical, const std::uint32_t physical, const int extent) {
                return static_cast<std::uint32_t>((static_cast<std::uint64_t>(logical) * physical + extent - 1) / extent);
            };
            return Output::Success(
                {{pixels.width, pixels.height},
                 scale.Value(),
                 {inset(safe.x, pixels.width, width), inset(safe.y, pixels.height, height),
                  inset(width - safe.x - safe.w, pixels.width, width), inset(height - safe.y - safe.h, pixels.height, height)}});
        }

        /** @brief Registers this real viewport once and admits only actual prepared lighting predicates. */
        [[nodiscard]] Result<void> BindInitialViewportLighting(EditorRenderComposition &composition,
                                                               const EditorViewportLightingProfile &profile,
                                                               const Render::RenderLightPreparationReadiness &readiness) {
            const auto view = composition.frontend->CreateRenderViewIdentity();
            if (view.HasError())
                return Result<void>::Failure(view.ErrorValue());
            if (const auto bound = composition.viewportRenderer->BindLightingViewIdentity(view.Value()); bound.HasError())
                return bound;
            const auto selected = composition.frontend->ResolveLightPreparation(profile.requested, profile.fallback, readiness);
            if (selected.HasError())
                return Result<void>::Failure(selected.ErrorValue());
            return composition.viewportRenderer->RequestLightingProfile(profile, selected.Value());
        }

        /** @brief Non-compute peers report no prepared native inputs; the frontend still owns fallback admission. */
        struct NoClusteredLightingInputs final {
            Result<Render::RenderLightPreparationReadiness> operator()(IEditorViewportRenderer &, Render::RenderFrontend &,
                                                                       const EditorViewportLightingProfile &) const {
                return Result<Render::RenderLightPreparationReadiness>::Success({});
            }
        };

        /** @brief Retains both native renderer owners before initialization so failures use explicit host retirement. */
        template <typename GuiRenderer, typename ViewportRenderer, typename LightingPreparer = NoClusteredLightingInputs>
        [[nodiscard]] Result<void> InstallEditorRenderers(EditorRenderComposition &composition, std::unique_ptr<GuiRenderer> guiRenderer,
                                                          std::unique_ptr<ViewportRenderer> viewportRenderer,
                                                          const Render::DirectionalShadowProfile &shadows,
                                                          const EditorViewportLightingProfile &lighting,
                                                          LightingPreparer prepareLighting = {}) {
            ViewportRenderer *viewport = viewportRenderer.get();
            // Publish partial owners before initialization: failure may still leave native uploads in flight.
            composition.guiRenderer = std::move(guiRenderer);
            composition.viewportRenderer = std::move(viewportRenderer);
            if (auto admitted = viewport->RequestDirectionalShadowProfile(shadows); admitted.HasError())
                return admitted;
            if (const Result<void> initialized = composition.guiRenderer->Initialize(); initialized.HasError())
                return initialized;
            if (const Result<void> initialized = viewport->Initialize(); initialized.HasError())
                return initialized;
            const auto readiness = prepareLighting(*viewport, *composition.frontend, lighting);
            if (readiness.HasError())
                return Result<void>::Failure(readiness.ErrorValue());
            return BindInitialViewportLighting(composition, lighting, readiness.Value());
        }

        /** @brief Registers only the explicitly selected host backend and retains its native presentation parents. */
        [[nodiscard]] Result<void> RegisterEditorPresentationBackend(SDL_Window &window, const EditorGuiOptions &options,
                                                                     EditorRenderComposition &composition,
                                                                     Render::RenderBackendRegistry &registry) {
            if (options.rendererBackend == "opengl") {
#if defined(HORO_HAS_RENDER_OPENGL)
                auto port = std::make_unique<SdlOpenGLPresentationPort>(window);
                if (const Result<void> registered = Render::RegisterOpenGLRenderBackend(registry, *port); registered.HasError()) {
                    return Result<void>::Failure(registered.ErrorValue());
                }
                composition.openGlPresentationPort = std::move(port);
#else
                return Result<void>::Failure(MakeEditorRendererError("editor.renderer.component_missing",
                                                                     "OpenGL renderer component is not present in this build."));
#endif
            } else if (options.rendererBackend == "metal") {
#if defined(HORO_HAS_RENDER_METAL)
                if (!SDL_SetHint(SDL_HINT_VIDEO_METAL_AUTO_RESIZE_DRAWABLE, "0") ||
                    SDL_GetHintBoolean(SDL_HINT_VIDEO_METAL_AUTO_RESIZE_DRAWABLE, true)) {
                    return Result<void>::Failure(MakeEditorRendererError("editor.renderer.resize_policy",
                                                                         "Metal requires backend-owned drawable sizing; the SDL "
                                                                         "host policy could not be installed."));
                }
                auto port = std::make_unique<SdlMetalPresentationPort>(window);
                auto graphicsBridge = std::make_unique<Render::MetalEditorGraphicsBridge>();
                if (const Result<void> registered = Render::RegisterMetalRenderBackend(registry, *port, *graphicsBridge);
                    registered.HasError()) {
                    return Result<void>::Failure(registered.ErrorValue());
                }
                composition.metalPresentationPort = std::move(port);
                composition.metalGraphicsBridge = std::move(graphicsBridge);
#else
                return Result<void>::Failure(
                    MakeEditorRendererError("editor.renderer.component_missing", "Metal renderer component is not present in this build."));
#endif
            } else if (options.rendererBackend == "vulkan") {
#if defined(HORO_HAS_RENDER_VULKAN)
                auto port = std::make_unique<SdlVulkanPresentationPort>(window);
                auto bridge = std::make_unique<Render::Detail::VulkanEditorGraphicsBridge>();
                Render::IVulkanLoaderPort *selectedPort = port.get();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (composition.xrSession) {
                    if (auto attached = composition.xrSession->AttachGraphics(*port, *bridge); attached.HasError())
                        return attached;
                    selectedPort = &composition.xrSession->LoaderPort();
                }
#endif
                if (const auto registered = Render::RegisterVulkanRenderBackend(registry, *selectedPort, bridge.get());
                    registered.HasError())
                    return registered;
                composition.vulkanPresentationPort = std::move(port);
                composition.vulkanGraphicsBridge = std::move(bridge);
#else
                return Result<void>::Failure(MakeEditorRendererError("editor.renderer.component_missing",
                                                                     "Vulkan renderer component is not present in this build."));
#endif
            } else {
                return Result<void>::Failure(
                    MakeEditorRendererError("editor.renderer.unsupported_backend", "Requested renderer backend is unsupported."));
            }
            return Result<void>::Success();
        }

#if defined(HORO_HAS_RENDER_METAL)
        /** @brief Loads the exact selected raster family, without substituting a culling kernel in baseline mode. */
        Result<Render::RenderLightPreparationReadiness> PrepareEditorMetalLighting(EditorViewportRendererMetal &owner,
                                                                                   Render::RenderFrontend &frontend,
                                                                                   const EditorViewportLightingProfile &profile,
                                                                                   const EditorGuiOptions &options, bool color) {
            using Output = Result<Render::RenderLightPreparationReadiness>;
            const auto lightingRoot = options.lightingRoot.value_or(EditorAssetRoot());
            if (color && profile.requested == Render::LightPreparationMode::BaselineForwardCpu) {
                const auto assets = LoadPackagedMetalBaselineLighting(lightingRoot);
                if (assets.HasError())
                    return Output::Failure(assets.ErrorValue());
                const auto family = assets.Value().ProgramViews();
                if (const auto prepared = owner.PrepareBaselineLighting(family, profile); prepared.HasError())
                    return Output::Failure(prepared.ErrorValue());
                return Output::Success({});
            }
            return PreparePackagedMetalViewportLighting(owner, frontend, profile, lightingRoot);
        }

        /** @brief Loads explicit color data before the actual Metal lighting family, preserving one cold startup boundary. */
        Result<Render::RenderLightPreparationReadiness> PrepareEditorMetalProducts(EditorViewportRendererMetal &owner,
                                                                                   Render::RenderFrontend &frontend,
                                                                                   const EditorViewportLightingProfile &profile,
                                                                                   const EditorGuiOptions &options) {
            using Output = Result<Render::RenderLightPreparationReadiness>;
            const auto root = ResolveEditorColorPipelineRoot(options.color.root, EditorAssetRoot());
            if (root.HasError())
                return Output::Failure(root.ErrorValue());
            if (!root.Value() && (options.color.settingsRequested || options.color.lookRoot))
                return Output::Failure(
                    MakeError(Render::ColorPipelineErrors::InvalidTransform,
                              "Requested exposure/look controls require an installed core color package or --color-pipeline-root."));
            if (root.Value()) {
                const auto color = PrepareEditorColorPipeline(owner, *root.Value(), options.color.exposure, options.color.lookRoot);
                if (color.HasError())
                    return Output::Failure(color.ErrorValue());
            }
            return PrepareEditorMetalLighting(owner, frontend, profile, options, root.Value().has_value());
        }

        /** @brief Composes only the already-selected Metal GUI/viewport owners and genuine cold product preparation. */
        Result<void> InstallEditorMetalRenderers(SDL_Window &window, const EditorGuiOptions &options,
                                                 EditorRenderComposition &composition) {
            auto &bridge = *composition.metalGraphicsBridge;
            return InstallEditorRenderers(composition, std::make_unique<EditorGuiRendererMetal>(window, bridge, *composition.frontend),
                                          std::make_unique<EditorViewportRendererMetal>(*composition.frontend, bridge),
                                          *options.directionalShadows, *options.lighting,
                                          [&options](EditorViewportRendererMetal &owner, Render::RenderFrontend &frontend,
                                                     const EditorViewportLightingProfile &profile) {
                return PrepareEditorMetalProducts(owner, frontend, profile, options);
            });
        }
#endif

        /** @brief Admits explicit color/lighting asset options only on the currently implemented native product route. */
        Result<void> ValidateColorBackendSelection(const EditorGuiOptions &options) {
            if (options.imageProviderInspection && options.imageProviderInspection->activateViewport &&
                (options.rendererBackend != "vulkan" || !options.color.root))
                return Result<void>::Failure(MakeError(Render::NativeReconstructionErrors::Unsupported));
            if (options.rendererBackend == "vulkan" && options.color.root && !options.color.lookRoot && !options.lightingRoot &&
                options.color.exposure.mode == Render::ExposureMode::Manual)
                return Result<void>::Success();
            if ((options.color.root || options.color.lookRoot || options.color.settingsRequested || options.lightingRoot) &&
                options.rendererBackend != "metal")
                return Result<void>::Failure(MakeError(Render::ExposureGpuErrors::Unsupported));
            return Result<void>::Success();
        }

#if defined(HORO_HAS_RENDER_VULKAN)
        [[nodiscard]] Result<EditorSignedSpatialProvider> LoadSelectedEditorSpatialProvider(Render::RenderFrontend &frontend,
                                                                                            const EditorImageProviderInspection &request);
        [[nodiscard]] Result<void> PrepareSelectedEditorTemporalProvider(EditorViewportRendererVulkan &viewport,
                                                                         Render::RenderFrontend &frontend,
                                                                         const EditorImageProviderInspection &request,
                                                                         const EditorViewportColorInputs &inputs,
                                                                         const Render::ExposureSettings &settings);

        /** @brief Prepares the explicit Vulkan manual color recipe on the normal selected viewport. */
        Result<Render::RenderLightPreparationReadiness> PrepareVulkanEditorColor(EditorViewportRendererVulkan &viewport,
                                                                                 Render::RenderFrontend &frontend,
                                                                                 const EditorGuiOptions &options) {
            using Outcome = Result<Render::RenderLightPreparationReadiness>;
            if (!options.color.root)
                return Outcome::Success({});
            const auto root = ResolveEditorColorPipelineRoot(options.color.root, EditorAssetRoot());
            if (root.HasError())
                return Outcome::Failure(root.ErrorValue());
            if (!root.Value())
                return Outcome::Failure(MakeError(Render::ExposureGpuErrors::Unsupported));
            const auto inputs = LoadEditorVulkanManualColorInputs(*root.Value());
            if (inputs.HasError())
                return Outcome::Failure(inputs.ErrorValue());
            if (options.imageProviderInspection && options.imageProviderInspection->activateViewport) {
                if (options.imageProviderInspection->mode == Render::ReconstructionKind::Temporal) {
                    const auto temporal = PrepareSelectedEditorTemporalProvider(viewport, frontend, *options.imageProviderInspection,
                                                                                inputs.Value(), options.color.exposure);
                    return temporal.HasError() ? Outcome::Failure(temporal.ErrorValue()) : Outcome::Success({});
                }
                auto selected = LoadSelectedEditorSpatialProvider(frontend, *options.imageProviderInspection);
                if (selected.HasError())
                    return Outcome::Failure(selected.ErrorValue());
                auto scene = LoadEditorVulkanSceneLinearCook(selected.Value().scenePayload, selected.Value().sceneReflection);
                if (scene.HasError())
                    return Outcome::Failure(scene.ErrorValue());
                const auto applied =
                    viewport.PrepareManualColor(std::move(scene).Value(), inputs.Value(), options.color.exposure, &selected.Value().kernel);
                return applied.HasError() ? Outcome::Failure(applied.ErrorValue()) : Outcome::Success({});
            }
            auto scene = LoadPackagedVulkanSceneLinearShader(EditorAssetRoot());
            if (scene.HasError())
                return Outcome::Failure(scene.ErrorValue());
            const auto applied = viewport.PrepareManualColor(std::move(scene).Value(), inputs.Value(), options.color.exposure);
            return applied.HasError() ? Outcome::Failure(applied.ErrorValue()) : Outcome::Success({});
        }
#endif

        /** @brief Installs the concrete GUI/viewport pair for the already selected and owned frontend. */
        [[nodiscard]] Result<void> InstallSelectedEditorRenderers(SDL_Window &window, const EditorGuiOptions &options,
                                                                  EditorRenderComposition &composition) {
            if (const auto admitted = ValidateColorBackendSelection(options); admitted.HasError())
                return admitted;
            if (options.rendererBackend == "opengl") {
#if defined(HORO_HAS_RENDER_OPENGL)
                const auto &port = static_cast<const SdlOpenGLPresentationPort &>(*composition.openGlPresentationPort);
                auto guiRenderer = std::make_unique<EditorGuiRendererOpenGL>(window, port.Context(), *composition.frontend);
                auto viewportRenderer = std::make_unique<EditorViewportRendererOpenGL>(*composition.frontend);
                if (const Result<void> initialized =
                        InstallEditorRenderers(composition, std::move(guiRenderer), std::move(viewportRenderer),
                                               *options.directionalShadows, *options.lighting);
                    initialized.HasError()) {
                    return Result<void>::Failure(initialized.ErrorValue());
                }
                if (options.cameraPreviewCrossFade)
                    return composition.viewportRenderer->EnableCameraCrossFade();
#endif
            } else if (options.rendererBackend == "metal") {
                if (options.cameraPreviewCrossFade)
                    return Result<void>::Failure(MakeError(RendererErrors::ViewportCrossFadeUnsupported));
#if defined(HORO_HAS_RENDER_METAL)
                return InstallEditorMetalRenderers(window, options, composition);
#endif
            } else if (options.rendererBackend == "vulkan") {
#if defined(HORO_HAS_RENDER_VULKAN)
                auto cooked = LoadPackagedVulkanViewportShader(EditorAssetRoot());
                if (cooked.HasError())
                    return Result<void>::Failure(cooked.ErrorValue());
                auto viewportCook = std::move(cooked).Value();
                if (options.cameraPreviewCrossFade) {
                    auto fade = LoadPackagedVulkanCameraCrossFadeShader(EditorAssetRoot());
                    if (fade.HasError())
                        return Result<void>::Failure(fade.ErrorValue());
                    viewportCook.cameraCrossFade.emplace(std::move(fade).Value());
                }
                auto &bridge = *composition.vulkanGraphicsBridge;
                const auto prepare = [&options, &composition](EditorViewportRendererVulkan &viewport, Render::RenderFrontend &frontend,
                                                              const EditorViewportLightingProfile &) {
                    auto prepared = PrepareVulkanEditorColor(viewport, frontend, options);
                    if (prepared.HasValue() && !options.color.root)
                        composition.desktopCanvasViewport = &viewport;
                    if (prepared.HasError() || !options.cameraPreviewCrossFade)
                        return prepared;
                    if (const auto fade = viewport.EnableCameraCrossFade(); fade.HasError())
                        return decltype(prepared)::Failure(fade.ErrorValue());
                    return prepared;
                };
                return InstallEditorRenderers(composition, std::make_unique<EditorGuiRendererVulkan>(window, *composition.frontend, bridge),
                                              std::make_unique<EditorViewportRendererVulkan>(*composition.frontend, bridge,
                                                                                             std::move(viewportCook)),
                                              *options.directionalShadows, *options.lighting, prepare);
#endif
            }
            return Result<void>::Success();
        }

        /** @brief Keeps selected XR native/program composition outside the parent's unchanged desktop renderer installation. */
        [[nodiscard]] Result<void> InstallSelectedEditorHostRenderers(SDL_Window &window, const EditorGuiOptions &options,
                                                                      EditorRenderComposition &composition) {
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (composition.xrSession) {
                if (options.cameraPreviewCrossFade)
                    return Result<void>::Failure(MakeError(RendererErrors::ViewportCrossFadeUnsupported));
                if ((options.imageProviderInspection && options.imageProviderInspection->activateViewport) || options.color.root ||
                    options.color.lookRoot || options.color.settingsRequested || options.lightingRoot)
                    return Result<void>::Failure(MakeError(Render::ExposureGpuErrors::Unsupported));
                if (options.rendererBackend != "vulkan" || !composition.vulkanGraphicsBridge)
                    return Result<void>::Failure(
                        MakeEditorRendererError("editor.xr.renderer_unavailable",
                                                "Selected XR requires the same admitted Vulkan renderer and device bridge."));
                auto cooked = LoadPackagedVulkanViewportShader(EditorAssetRoot());
                if (cooked.HasError())
                    return Result<void>::Failure(cooked.ErrorValue());
                auto multiview = LoadPackagedVulkanXrProjection(EditorAssetRoot());
                if (multiview.HasError())
                    return Result<void>::Failure(multiview.ErrorValue());
                auto &bridge = *composition.vulkanGraphicsBridge;
                auto viewport = std::make_unique<EditorViewportRendererVulkan>(*composition.frontend, bridge, std::move(cooked).Value());
                composition.xrViewport = viewport.get();
                if (const auto installed =
                        InstallEditorRenderers(composition,
                                               std::make_unique<EditorGuiRendererVulkan>(window, *composition.frontend, bridge),
                                               std::move(viewport), *options.directionalShadows, *options.lighting);
                    installed.HasError())
                    return installed;
                auto selectedProjection = std::move(multiview).Value();
                if (const auto projection =
                        composition.xrViewport->PrepareXrProgram(std::move(selectedProjection.cook), selectedProjection.program);
                    projection.HasError())
                    return projection;
                if (composition.xrSession->WantsComfortOverlay()) {
                    if (auto comfort = LoadPackagedVulkanXrComfortShader(EditorAssetRoot()); comfort.HasValue()) {
                        if (auto prepared = composition.xrViewport->PrepareXrComfortProgram(std::move(comfort).Value());
                            prepared.HasError())
                            return prepared;
                    }
                }
                auto motion = LoadPackagedVulkanMultiviewMotionShader(EditorAssetRoot());
                if (motion.HasValue())
                    composition.xrViewport->StageXrMotionProgram(std::move(motion).Value());
                auto coverage = LoadPackagedVulkanMultiviewCoverageShader(EditorAssetRoot());
                if (coverage.HasValue())
                    composition.xrViewport->StageXrCoverageProgram(std::move(coverage).Value());
                auto reduction = LoadPackagedVulkanCoverageReductionShader(EditorAssetRoot());
                if (reduction.HasValue())
                    composition.xrViewport->StageXrCoverageReductionProgram(std::move(reduction).Value());
                return Result<void>::Success();
            }
#endif
            return InstallSelectedEditorRenderers(window, options, composition);
        }

        /** @brief Starts explicit native readiness preparation only after the caller owns the complete frontend. */
        [[nodiscard]] Result<void> PrepareInitialEditorPresentation(SDL_Window &window, Render::RenderFrontend &frontend) {
            int initialWidth = 0;
            int initialHeight = 0;
            if (!SDL_GetWindowSizeInPixels(&window, &initialWidth, &initialHeight))
                return Result<void>::Failure(MakeEditorRendererError("editor.renderer.extent_unavailable", SDL_GetError()));
            if (initialWidth > 0 && initialHeight > 0) {
                const Render::FramebufferExtent extent{static_cast<std::uint32_t>(initialWidth), static_cast<std::uint32_t>(initialHeight)};
                if (const auto resized = frontend.Resize(extent); resized.HasError())
                    return resized;
                const auto prepared = frontend.PollPresentationAvailability(extent);
                if (prepared.HasError())
                    return Result<void>::Failure(prepared.ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Resolves the executing editor's actual release tuple for installed artifact admission. */
        Result<EditorProviderProductIdentity> EditorImageProviderProduct() {
            using Outcome = Result<EditorProviderProductIdentity>;
            using enum Release::DistributionPlatform;
            const auto platform = Application::Internal::NativePackagePlatform();
            if (platform.HasError())
                return Outcome::Failure(platform.ErrorValue());
            auto version = Release::ParseReleaseVersion(HORO_ENGINE_VERSION_STRING);
            if (version.HasError())
                return Outcome::Failure(version.ErrorValue());
            using PlatformName = std::pair<std::string_view, Release::DistributionPlatform>;
            constexpr std::array systems{PlatformName{"windows", Windows}, PlatformName{"macos", MacOS}, PlatformName{"linux", Linux}};
            using Architecture = Release::DistributionArchitecture;
            using ArchitectureName = std::pair<std::string_view, Architecture>;
            constexpr std::array architectures{ArchitectureName{"x64", Architecture::X64}, ArchitectureName{"arm64", Architecture::Arm64}};
            const auto system = std::ranges::find(systems, platform.Value().operatingSystem, &PlatformName::first);
            const auto architecture = std::ranges::find(architectures, platform.Value().architecture, &ArchitectureName::first);
            if (system == systems.end() || architecture == architectures.end())
                return Outcome::Failure(MakeEditorRendererError("editor.image_provider.platform_unavailable",
                                                                "The host platform has no supported release identity."));
            return Outcome::Success({Release::EngineProductVersion{std::move(version).Value()}, system->second, architecture->second});
        }

        /** @brief Binds independent publisher trust to the host wall clock for installation inspection or activation. */
        Result<Security::ArtifactVerifier> EditorImageProviderTrust(const NativeDurableFileSystem &files,
                                                                    const EditorImageProviderInspection &request) {
            const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(SystemWallClock{}.UtcNow().time_since_epoch()).count();
            if (now < 0)
                return Result<Security::ArtifactVerifier>::Failure(
                    MakeEditorRendererError("editor.image_provider.clock_unavailable", "Publisher trust requires valid wall time."));
            return ReadEditorImageProviderTrust(files, request.trustedPublishers, static_cast<std::uint64_t>(now));
        }

#if defined(HORO_HAS_RENDER_VULKAN)
        /** @brief Uses one verified inventory to admit the normal viewport's exact temporal and scene-linear programs. */
        Result<void> PrepareSelectedEditorTemporalProvider(EditorViewportRendererVulkan &viewport, Render::RenderFrontend &frontend,
                                                           const EditorImageProviderInspection &request,
                                                           const EditorViewportColorInputs &inputs,
                                                           const Render::ExposureSettings &settings) {
            const auto product = EditorImageProviderProduct();
            if (product.HasError())
                return Result<void>::Failure(product.ErrorValue());
            const NativeDurableFileSystem files;
            const auto trust = EditorImageProviderTrust(files, request);
            if (trust.HasError())
                return Result<void>::Failure(trust.ErrorValue());
            const auto installed = LoadEditorSignedTemporalProvider(frontend, request, product.Value(), files, trust.Value());
            if (installed.HasError())
                return Result<void>::Failure(installed.ErrorValue());
            const auto &family = installed.Value();
            auto scene = LoadEditorVulkanSceneLinearCook(family.sceneLinear.payload, family.sceneLinear.reflection);
            if (scene.HasError())
                return Result<void>::Failure(scene.ErrorValue());
            const auto prepared = viewport.PrepareTemporalColor(std::move(scene).Value(), inputs, settings,
                                                                {family.linearDepth.payload, family.linearDepth.reflection},
                                                                {family.motion.payload, family.motion.reflection}, family.kernels,
                                                                family.upscaleFallback ? &*family.upscaleFallback : nullptr);
            if (prepared.HasError() || !request.viewportGpuBudget)
                return prepared;
            const auto lowerAbove = std::chrono::duration_cast<std::chrono::nanoseconds>(*request.viewportGpuBudget);
            constexpr std::uint16_t initialPermille = 667;
            return viewport.EnableDynamicResolution({.raiseBelow = lowerAbove * 4 / 5, .lowerAbove = lowerAbove}, initialPermille);
        }

        /** @brief Reads the exact independently signed provider and scene stage on the selected Vulkan owner. */
        Result<EditorSignedSpatialProvider> LoadSelectedEditorSpatialProvider(Render::RenderFrontend &frontend,
                                                                              const EditorImageProviderInspection &request) {
            using Outcome = Result<EditorSignedSpatialProvider>;
            const auto product = EditorImageProviderProduct();
            if (product.HasError())
                return Outcome::Failure(product.ErrorValue());
            const NativeDurableFileSystem files;
            const auto trust = EditorImageProviderTrust(files, request);
            if (trust.HasError())
                return Outcome::Failure(trust.ErrorValue());
            return LoadEditorSignedSpatialProvider(frontend, request, product.Value(), files, trust.Value());
        }
#endif

        /** @brief Reports installed readiness without realizing a native provider. */
        Result<void> ReportEditorImageProvider(Render::RenderFrontend &frontend, const EditorImageProviderInspection &request) {
            const auto product = EditorImageProviderProduct();
            if (product.HasError())
                return Result<void>::Failure(product.ErrorValue());
            const NativeDurableFileSystem files;
            const auto trust = EditorImageProviderTrust(files, request);
            if (trust.HasError())
                return Result<void>::Failure(trust.ErrorValue());
            const auto selected = InspectEditorImageProvider(frontend, request, product.Value(), files, trust.Value());
            if (selected.HasError())
                return Result<void>::Failure(selected.ErrorValue());
            const auto &report = selected.Value();
            const auto inventory = FormatSha256(report.inventory);
            LOG_INFO("editor.renderer.image_provider", "Provider %s/%s on %s has readiness %s (inventory %s).",
                     report.route.provider.c_str(), report.route.mode.c_str(), frontend.Capabilities().backend.Value().c_str(),
                     EditorImageProviderReadinessName(report.support.readiness), inventory.c_str());
            if (request.mode == Render::ReconstructionKind::Temporal)
                LOG_INFO("editor.renderer.image_provider", "Signed temporal guides %s.",
                         report.temporalGuidesVerified ? "verified" : "not packaged");
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> CreateEditorRenderComposition(SDL_Window &window, const EditorGuiOptions &options,
                                                                 EditorRenderComposition &composition) {
            Render::RenderBackendRegistry registry;

            if (const auto registered = RegisterEditorPresentationBackend(window, options, composition, registry); registered.HasError())
                return registered;

            if (const Result<void> sealed = registry.Seal(); sealed.HasError()) {
                return Result<void>::Failure(sealed.ErrorValue());
            }
            bool immediateOutput = options.exitAfterFirstFrame || options.exitAfterFrames > 0;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            immediateOutput = immediateOutput || composition.xrSession != nullptr;
#endif
            auto backendConfig =
                Render::RenderBackendConfig{.requirePresentation = true,
                                            .enableValidation = false,
                                            .maxFramesInFlight = 2,
                                            .presentMode = immediateOutput ? Render::PresentMode::Immediate : Render::PresentMode::Fifo};
            if (options.imageProviderInspection && options.rendererBackend == "vulkan") {
                using Render::RenderQueueRole;
                const auto graphics =
                    std::ranges::find(backendConfig.queueAssignments, RenderQueueRole::Graphics, &Render::RenderQueueAssignment::role);
                if (graphics == backendConfig.queueAssignments.end())
                    return Result<void>::Failure(MakeEditorRendererError("editor.image_provider.graphics_queue_unavailable",
                                                                         "Provider admission requires a selected graphics queue."));
                backendConfig.queueAssignments.push_back({RenderQueueRole::Compute, graphics->queue});
            }
            // Two frames of dedicated Vulkan draw/shadow buffers exceed 1024 blocks; match the finite allocation table.
            auto frontendResult =
                Render::RenderFrontend::Create(registry, Render::RenderBackendId{options.rendererBackend}, backendConfig,
                                               Render::RenderResourceUploadLimits{},
                                               Render::RenderFrontendMemoryConfig{.budget = {.hardCapBytes = 1024U * 1024U * 1024U,
                                                                                             .defaultBlockBytes = 16U * 1024U * 1024U,
                                                                                             .maximumBlockBytes = 128U * 1024U * 1024U,
                                                                                             .maximumBlocks = 4096},
                                                                                  .defaultResourceScope =
                                                                                      RenderMemoryScopes::HostResources});
            if (frontendResult.HasError()) {
                return Result<void>::Failure(frontendResult.ErrorValue());
            }
            composition.frontend = std::move(frontendResult).Value();
            if (options.imageProviderInspection && !options.imageProviderInspection->activateViewport) {
                if (auto report = ReportEditorImageProvider(*composition.frontend, *options.imageProviderInspection); report.HasError())
                    return report;
            }

            if (const auto prepared = PrepareInitialEditorPresentation(window, *composition.frontend); prepared.HasError())
                return prepared;

            if (const auto installed = InstallSelectedEditorHostRenderers(window, options, composition); installed.HasError())
                return installed;

            if (const Result<void> attached = composition.frontend->AttachStaticMeshPassExecutor(*composition.viewportRenderer);
                attached.HasError()) {
                return Result<void>::Failure(attached.ErrorValue());
            }
            return Result<void>::Success();
        }

        struct EditorPresentationPorts {
            SDL_Window *window;
            ImGuiIO &io;
            Render::RenderFrontend &renderFrontend;
            IEditorGuiRenderer &guiRenderer;
            IEditorViewportRenderer &viewportRenderer;
            Render::RenderTargetHandle viewportTarget;
            EditorRenderComposition &composition;
            std::optional<Application::Internal::RuntimeUiPaintPort> &uiRetirement;
        };

        struct EditorOperationServices {
            BuildOutputStore &buildOutputStore;
            OperationStore &operationStore;
            Application::ShaderBuildService &shaderBuild;
            std::shared_ptr<const Render::ShaderCompilerTargetDescriptor> uiPaintTarget;
            Application::Internal::ShaderHotReloadHost *shaderReload{};
            std::shared_ptr<OperationStore> owner;
        };

        struct EditorBackgroundServices {
            JobSystem &jobs;
            const EditorUpdateHostServices *updates;
            const EditorOpenXRHostServices *xrHost;
        };

        /** @brief Reloads the active project's authored layers after a committed global Settings change. */
        Result<Input::InputBindingProfile> LoadProjectInputLayers(const std::filesystem::path &projectRoot) {
            const auto metadata = Application::LoadProjectMetadata(projectRoot);
            if (metadata.HasError())
                return Result<Input::InputBindingProfile>::Failure(metadata.ErrorValue());
            const auto paths =
                Input::ResolveBindingProfilePaths(projectRoot, ResolveEditorSettingsHomeDirectory(), metadata.Value().projectId);
            if (paths.HasError())
                return Result<Input::InputBindingProfile>::Failure(paths.ErrorValue());
            const std::array ordered{paths.Value().projectDefaults, paths.Value().editorUser, paths.Value().projectUser};
            return Input::LoadBindingProfileLayers(ordered);
        }

        struct RunEditorMainLoopParams {
            const EditorGuiOptions &options;
            EditorTelemetry &telemetry;
            EditorPresentationPorts presentation;
            Fonts &fonts;
            const EditorTextures &textures;
            ProjectCreationService &projectCreationService;
            EditorBackgroundServices background;
            EditorSettingsService &settings;
            EngineDataBus &engineEvents;
            EditorDataBus &editorEvents;
            LocalizationService &localization;
            const RendererAvailabilitySnapshot &rendererAvailability;
            GuiRoute initialRoute;
            EditorModalHost &modalHost;
            Input::SdlInputBackend &inputBackend;
            Input::InputRouter &inputRouter;
            const Log::IStructuredLogQuery &logQuery;
            EditorOperationServices operationServices;
            std::optional<Application::Internal::EditorConsolePreparation> &consolePreparation;
            const Debug::ConsoleLaunchConfiguration &consoleLaunch;
            const ConfigurationService &configuration;
            std::shared_ptr<ConfigurationService> configurationOwner;
            bool healthy{false}; /**< Set only after runtime startup and a normal, completed main-loop closure. */
            EditorWindowCaption caption{};
        };

        /** @brief Independent presentation values from one visual accessibility revision. */
        struct EditorVisualPreferences final {
            Runtime::Ui::UiVisualPresentationPolicy ui;
            float cameraShakeScale;
            float accessibilityScale;
            int editorScalePercent;
        };

        /** @brief Resolves the UI and effect preferences from one configuration revision. */
        Result<EditorVisualPreferences> CaptureEditorVisualSettings(const ConfigurationSnapshot &config) {
            using Outcome = Result<EditorVisualPreferences>;
            const auto visual = Runtime::Ui::UiVisualAccessibilitySnapshot::Capture(config);
            if (visual.HasError())
                return Outcome::Failure(visual.ErrorValue());
            const auto safety = Accessibility::VisualSafetySnapshot::Capture(config);
            if (safety.HasError())
                return Outcome::Failure(safety.ErrorValue());
            return Outcome::Success(
                {{config.Revision(), visual.Value().HighContrast(), safety.Value().ReduceMotion(), visual.Value().ScaleFactor(),
                  Runtime::Ui::DefaultUiAccessibleTargetDips, safety.Value().SuppressFlash()},
                 safety.Value().Scale(Accessibility::VisualEffectIntent::CameraShake),
                 visual.Value().UiScale(),
                 ResolveEditorUiScalePercent(config)});
        }

        /** @brief Projects one committed revision into each attached presentation owner. */
        Result<void> RefreshRuntimeVisualAccessibility(const ConfigurationSnapshot &config,
                                                       const Application::Internal::RuntimeUiPaintPort &port,
                                                       std::optional<EditorVisualPreferences> &applied,
                                                       Runtime::RuntimeSceneService *scene = nullptr,
                                                       EditorViewportSceneState *viewport = nullptr) {
            if (applied && config.Revision() == applied->ui.revision)
                return Result<void>::Success();
            const auto visual = CaptureEditorVisualSettings(config);
            if (visual.HasError())
                return Result<void>::Failure(visual.ErrorValue());
            if (const auto update = port.UpdateVisualAccessibility(visual.Value().ui); update.HasError())
                return update;
            if (scene)
                scene->StageVfxFlashPolicy(visual.Value().ui.suppressFlash ? Vfx::VfxFlashPolicy::Suppress : Vfx::VfxFlashPolicy::Present);
            if (viewport)
                viewport->SetCameraShakeScale(visual.Value().cameraShakeScale);
            applied = visual.Value();
            return Result<void>::Success();
        }

        /** @brief Retains the last admitted content scale if the window system has no current report. */
        float RefreshDisplayToWindowScale(SDL_Window &window, const float previous) noexcept {
            const float density = SDL_GetWindowPixelDensity(&window);
            const float scale = SDL_GetWindowDisplayScale(&window);
            if (!(density > 0.0F && scale > 0.0F))
                return previous;
            const float logical = scale / density;
            return std::isfinite(logical) && logical > 0.0F ? logical : previous;
        }

        /** @brief Applies the admitted frame revision with the latest logical display density. */
        void ApplyEditorThemeAccessibility(const EditorVisualPreferences &visual, SDL_Window &window, float &displayToWindowScale) {
            const auto &ui = visual.ui;
            Theme::ApplyVisualPreferences({ui.highContrast, ui.reduceMotion, ui.suppressFlash});
            displayToWindowScale = RefreshDisplayToWindowScale(window, displayToWindowScale);
            Theme::ApplyUiScale(visual.editorScalePercent, displayToWindowScale, visual.accessibilityScale);
        }

        /** @brief Owner-thread pacing state bound to the current editor host and its selected backend. */
        struct EditorPacingState {
            explicit EditorPacingState(Clock &hostClock) noexcept : clock(hostClock) {}

            Clock &clock;
            std::optional<CancellationToken> hostCancellation;
            Render::FramePacer pacer;
            std::optional<EditorPresentationSurface> surface;
            std::uint64_t presentingFrameNumber{};
            bool focused{};
            bool nativeFeedbackSupported{};
            Render::FramebufferExtent committedOutputExtent{};
        };

        class EditorXrAgentPointing;

        /** @brief Borrowed lifecycle authorities; all remain bound until participant shutdown completes. */
        struct EditorRuntimeAuthorities final {
            Runtime::RuntimeHost *runtime;
            Application::Internal::PackageProjectHost *packages;
            EditorNavigationBakeHost *navigation;
            Application::Internal::RuntimeUiPaintPort ui;
            Runtime::RuntimeSceneService *scene;
            std::shared_ptr<const Application::INetworkDebuggerQuery> network;
            std::shared_ptr<Application::Internal::EditorMountedWorldViewport> mountedViewport;
            const std::function<void()> &pollWorkspaceClients;
            EditorXrAgentPointing *agentPointing{};
        };

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        /** @brief Resolves one explicitly requested controller press without Audio or model authority. */
        class EditorXrAgentPointing final {
            using Frame = Application::Internal::OpenXRWorldUiPointerFrame;
            using Port = EditorLocalAgentXrPointingPort;
            using Route = ImmersivePointingPressEdge::Route;

        public:
            EditorXrAgentPointing(const Application::Internal::OpenXRPlayHost &xr, const Input::PlayerId player)
                : xr_(xr), player_(player) {}

            /** @brief Exposes only a bounded local capture whose lifetime is scoped to the Agent panel. */
            Port Access() {
                return {[this] {
                    return xr_.ReadWorldUiPointer(player_).has_value();
                }, [this](const CancellationToken lifetime) {
                    return Start(lifetime);
                }, [this](const std::uint64_t id) {
                    return Read(id);
                }, [this](const std::uint64_t id) {
                    if (capture_ && capture_->id == id)
                        Reset();
                }};
            }

            /** @brief Uses the same current routing and tracking cutoff as World UI and immersive speech. */
            void Observe(const std::optional<Frame> &frame, const Route route) {
                if (!capture_)
                    return;
                if (!Matches(frame)) {
                    Reset();
                    return;
                }
                if (!std::holds_alternative<std::monostate>(capture_->preview))
                    return;
                using enum ImmersivePointingPressEdge::Outcome;
                const auto edge = press_.Observe(capture_->id, frame->sample.selectDown, route);
                if (edge == Ignored)
                    return;
                if (edge == Unresolved) {
                    Reset();
                    return;
                }
                ResolveScenePress(*frame);
            }

            /** @brief Withdraws all evidence before publishing a replacement/input failure or shutting down. */
            void Reset() noexcept {
                capture_.reset();
                press_.Reset();
            }

        private:
            /** @brief Owns the exact controller and scene lineage admitted when requesting review. */
            struct Active final {
                std::uint64_t id{};
                Application::Internal::OpenXRWorldUiPointerSource source;
                XR::XRSessionId session;
                CancellationToken lifetime;
                Port::Capture preview;
            };

            /** @brief Admits one request and uses the committed button state to seed the next edge. */
            std::optional<std::uint64_t> Start(const CancellationToken lifetime) {
                Reset();
                const auto frame = xr_.ReadWorldUiPointer(player_);
                if (!frame || lifetime.IsCancellationRequested() || lastId_ == (std::numeric_limits<std::uint64_t>::max)())
                    return std::nullopt;
                capture_.emplace(++lastId_, frame->source, frame->cutoff.session, lifetime, Port::Capture{});
                static_cast<void>(press_.Observe(lastId_, frame->sample.selectDown, Route::Unresolved));
                return lastId_;
            }

            /** @brief Requires the original XR session, assignment, origin, binding and controller. */
            bool Matches(const std::optional<Frame> &frame) const noexcept {
                return frame && !capture_->lifetime.IsCancellationRequested() && capture_->source == frame->source &&
                       capture_->session == frame->cutoff.session;
            }

            /** @brief Verifies the source again before returning any retained evidence to the workspace. */
            std::optional<Port::Capture> Read(const std::uint64_t id) {
                if (!capture_ || capture_->id != id)
                    return std::nullopt;
                if (!Matches(xr_.ReadWorldUiPointer(player_))) {
                    Reset();
                    return std::nullopt;
                }
                return capture_->preview;
            }

            /** @brief Copies only complete authored identities from the exact pressed native sample. */
            void ResolveScenePress(const Frame &frame) {
                std::array<EditorXrGeometryHit, PreparedEditorXrGeometry::MaximumInstances> hits;
                const auto query = xr_.QueryPlayPointing(frame, hits);
                if (query.HasError() || query.Value().count > hits.size()) {
                    Reset();
                    return;
                }
                Port::Capture review{EditorLocalAgentXrPointingEvidence{.worldGeneration = frame.source.scene.value,
                                                                        .structuralRevision = query.Value().structuralRevision,
                                                                        .mounted = query.Value().mounted}};
                for (const auto &hit : std::span{hits}.first(query.Value().count))
                    if (!Port::AppendCandidate(review, hit.object.value))
                        break;
                capture_->preview = std::move(review);
            }

            const Application::Internal::OpenXRPlayHost &xr_;
            Input::PlayerId player_;
            std::uint64_t lastId_{};
            std::optional<Active> capture_;
            ImmersivePointingPressEdge press_;
        };

#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION)
        /** @brief Retains a pointer pose only on a new press during the same listening and XR source. */
        class EditorXrSpeechPointing final {
            using PointerFrame = Application::Internal::OpenXRWorldUiPointerFrame;
            using Source = Application::Internal::OpenXRWorldUiPointerSource;
            using Interval = Application::Internal::OpenXRInputCaptureInterval;

        public:
            /** @brief Observes one committed input frame. Pointing contributes evidence only. */
            void Update(EditorMicrophoneSpeechSession &speech, const Application::Internal::OpenXRPlayHost &xr,
                        const std::optional<PointerFrame> &frame, const ImmersivePointingPressEdge::Route route) {
                if (!frame || source_ != frame->source) {
                    if (source_)
                        speech.RetirePointingSource();
                    Reset();
                    if (!frame)
                        return;
                    source_ = frame->source;
                }
                const auto clock = speech.ReadCaptureClock();
                if (!clock) {
                    actionTime_.reset();
                    pressEdge_.Reset();
                    return;
                }
                const auto capture = clock->generation;
                const auto &actions = frame->captureTime.actions;
                const auto previousAction = std::exchange(actionTime_, MatchesClock(actions, *clock) ? actions : std::nullopt);
                using enum ImmersivePointingPressEdge::Outcome;
                const auto edge = pressEdge_.Observe(capture, frame->sample.selectDown, route);
                if (edge == Ignored)
                    return;

                const auto press = PressTime(previousAction, actionTime_);
                const auto &poses = frame->captureTime.poses;
                if (edge == Unresolved || !press || !MatchesClock(poses, *clock)) {
                    static_cast<void>(speech.RecordUnlocatedPress(frame->cutoff, frame->source.device, press, capture));
                    return;
                }

                const auto &time = *poses;
                const auto &pointer = frame->sample;
                const ImmersiveSpatialObservation observation{frame->cutoff,
                                                              {frame->source.device, XR::XRControllerInteractionPose::Aim, pointer.space,
                                                               pointer.confidence, pointer.ray},
                                                              {time.earliest.clockDomain, time.earliest.nanoseconds},
                                                              {time.latest.clockDomain, time.latest.nanoseconds},
                                                              press,
                                                              QueryPlayHits(xr, *frame),
                                                              QuerySurfaceHits(xr, *frame)};
                static_cast<void>(speech.RecordPointing(observation, capture));
            }

            /** @brief Disarms edges until the replacement input source reports a new neutral sample. */
            void Reset() noexcept {
                source_.reset();
                actionTime_.reset();
                pressEdge_.Reset();
            }

        private:
            /** @brief Cross-checks a measured interval with the still-live Audio clock, without using the new time as evidence. */
            static bool MatchesClock(const std::optional<Interval> &interval, const EditorSpeechClockSample &clock) noexcept {
                return interval && interval->earliest.captureGeneration == clock.generation &&
                       interval->earliest.clockDomain == clock.timestamp.clockDomain;
            }

            /** @brief Retains only bounded hit coordinates under the current plane grant. */
            static std::optional<ImmersiveSurfaceHits> QuerySurfaceHits(const Application::Internal::OpenXRPlayHost &xr,
                                                                        const PointerFrame &frame) {
                const auto result = xr.QueryPointedPlanes(frame, ImmersiveSurfaceHits::MaximumHits);
                if (result.HasError())
                    return std::nullopt;
                const auto &batch = result.Value();
                if (!batch.IsRetained())
                    return std::nullopt;
                ImmersiveSurfaceHits captured{.scope = batch.Source(),
                                              .sampledAt = batch.SampledAt(),
                                              .worldGeneration = frame.source.scene.value};
                for (const auto &hit : batch.Hits())
                    captured.hits[captured.count++] = {hit.plane, hit.classification, hit.intersection.distance, hit.intersection.position};
                return batch.IsRetained() ? std::optional{captured} : std::nullopt;
            }

            /** @brief Captures copied Scene identities at the press cutoff while both owners are live. */
            static std::optional<ImmersivePointingHits> QueryPlayHits(const Application::Internal::OpenXRPlayHost &xr,
                                                                      const PointerFrame &frame) {
                std::array<EditorXrGeometryHit, ImmersivePointingHits::MaximumObjects> hits;
                const auto result = xr.QueryPlayPointing(frame, hits);
                if (result.HasError())
                    return std::nullopt;
                ImmersivePointingHits copied{.worldGeneration = frame.source.scene.value,
                                             .structuralRevision = result.Value().structuralRevision,
                                             .mounted = result.Value().mounted,
                                             .count = result.Value().count};
                for (std::size_t index = 0; index < copied.count; ++index)
                    copied.hits[index] = {{hits[index].object.value}, hits[index].distanceMeters, hits[index].worldPosition};
                return copied;
            }

            /** @brief Bounds the observed change without attributing the pose's timestamp to the button. */
            static std::optional<ImmersiveControllerPress> PressTime(const std::optional<Interval> &released,
                                                                     const std::optional<Interval> &pressed) noexcept {
                if (!released || !pressed || released->latest.nanoseconds > pressed->earliest.nanoseconds)
                    return std::nullopt;
                const auto transition = Interval::Between(released->earliest, pressed->latest);
                if (!transition)
                    return std::nullopt;
                return ImmersiveControllerPress{{transition->earliest.clockDomain, transition->earliest.nanoseconds},
                                                {transition->latest.clockDomain, transition->latest.nanoseconds}};
            }

            std::optional<Source> source_;
            std::optional<Interval> actionTime_;
            ImmersivePointingPressEdge pressEdge_;
        };
#endif

        /** @brief Composes the selected XR input source with the shared World UI route. */
        class EditorXrWorldUiPointer final : private Runtime::Ui::UiEventHandler {
            using Route = ImmersivePointingPressEdge::Route;

        public:
            /** @brief Routes the current pointer and reports ownership of its interaction. */
            [[nodiscard]] Result<Route> Update(const std::optional<Application::Internal::OpenXRWorldUiPointerFrame> &frame,
                                               const Application::Internal::OpenXRPlayHost &xr,
                                               const Application::Internal::RuntimeUiPaintPort &port, std::uint64_t milliseconds) {
                if (!frame)
                    return CancelToRoute(port, Route::Scene);
                const auto target = port.ReadWorldPointerTarget(frame->source.scene);
                if (target.HasError()) {
                    const auto cancelled = Cancel(port);
                    return Result<Route>::Failure(cancelled.HasError() ? WithCause(target.ErrorValue(), cancelled.ErrorValue())
                                                                       : target.ErrorValue());
                }
                const auto *canvas = std::get_if<Application::Internal::RuntimeUiPaintPresentedWorldCanvas>(&target.Value());
                if (!canvas)
                    return CancelToRoute(port, std::holds_alternative<std::monostate>(target.Value()) ? Route::Scene : Route::Unresolved);
                if (!canvas->headsetFrame)
                    return CancelToRoute(port, Route::Unresolved);
                const auto ray = xr.ClipWorldUiRay(*frame, *canvas->headsetFrame);
                if (ray.HasError()) {
                    const auto cancelled = Cancel(port);
                    return Result<Route>::Failure(cancelled.HasError() ? WithCause(ray.ErrorValue(), cancelled.ErrorValue())
                                                                       : ray.ErrorValue());
                }
                if (current_ != frame->source) {
                    if (const auto cancelled = Cancel(port); cancelled.HasError())
                        return Result<Route>::Failure(cancelled.ErrorValue());
                    current_ = frame->source;
                }
                const auto applied =
                    pointer_.Update(port, frame->source.scene, *canvas, ray.Value(), frame->sample.selectDown, milliseconds, *this);
                if (applied.HasError())
                    return Result<Route>::Failure(applied.ErrorValue());
                return Result<Route>::Success(pointer_.ReservesScenePress(applied.Value()) ? Route::WorldUi : Route::Scene);
            }

            /** @brief Neutralizes the existing gesture before focus, presentation or source ownership changes. */
            [[nodiscard]] Result<void> Cancel(const Application::Internal::RuntimeUiPaintPort &port) {
                if (!current_)
                    return Result<void>::Success();
                const auto cancelled = pointer_.Cancel(port);
                if (cancelled.HasValue())
                    current_.reset();
                return cancelled;
            }

        private:
            /** @brief Releases any previous canvas capture before reporting the new route. */
            Result<Route> CancelToRoute(const Application::Internal::RuntimeUiPaintPort &port, const Route route) {
                const auto result = Cancel(port);
                return result.HasError() ? Result<Route>::Failure(result.ErrorValue()) : Result<Route>::Success(route);
            }

            Result<Runtime::Ui::UiEventResponse> Handle(Runtime::Ui::UiElementHandle, Runtime::Ui::UiEventPhase,
                                                        const Runtime::Ui::UiRoutedEvent &) override {
                return Result<Runtime::Ui::UiEventResponse>::Success({});
            }

            Result<void> ApplyDefault(Runtime::Ui::UiElementHandle, const Runtime::Ui::UiRoutedEvent &) override {
                return Result<void>::Success();
            }

            Application::Internal::RuntimeUiPaintWorldPointer pointer_;
            std::optional<Application::Internal::OpenXRWorldUiPointerSource> current_;
        };
#endif

        /** @brief Value-owned prepared viewport/GUI workload and the mesh generation used to assemble it. */
        struct EditorPreparedPasses final {
            std::array<Render::RenderPassDescriptor, 2> descriptors{};
            std::size_t count{};
            std::uint64_t viewportMeshResourceGeneration{};
            Application::Internal::EditorMountedWorldViewportView world;
        };

        /** @brief Accepts process Quit or Close belonging to the explicitly borrowed primary host window. */
        [[nodiscard]] bool IsHostCloseRequest(const SDL_Event &event, SDL_Window *window) noexcept {
            if (event.type == SDL_EVENT_QUIT)
                return true;
            return event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window);
        }

        /** @brief Distinguishes unavailable native size queries from minimized/zero-size output without changing owner state. */
        Result<std::optional<Render::FramebufferExtent>> QuerySurfaceExtent(SDL_Window *window) {
            int width = 0;
            int height = 0;
            if (!SDL_GetWindowSizeInPixels(window, &width, &height))
                return Result<std::optional<Render::FramebufferExtent>>::Failure(
                    MakeEditorRendererError("editor.renderer.extent_unavailable", SDL_GetError()));
            if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0 || width <= 0 || height <= 0)
                return Result<std::optional<Render::FramebufferExtent>>::Success(std::nullopt);
            return Result<std::optional<Render::FramebufferExtent>>::Success(
                Render::FramebufferExtent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)});
        }

        class EditorRuntimeParticipant final : public Runtime::RuntimeLifecycleParticipant, public EditorSurfaceRealizer {
        public:
            EditorRuntimeParticipant(RunEditorMainLoopParams &params, GuiScreenHost &screenHost,
                                     EditorViewportSceneState &viewportSceneState, EditorSettingsSnapshot &settingsSnapshot,
                                     EditorGuiLiveReload &liveGui, std::optional<EditorRendererRestartRequest> &rendererRestart,
                                     Clock &clock, const EditorRuntimeAuthorities &authorities)
                : p_(&params), screenHost_(&screenHost), viewportSceneState_(&viewportSceneState), settingsSnapshot_(&settingsSnapshot),
                  themeReload_(params.background.jobs, params.editorEvents), liveGui_(liveGui), rendererRestart_(&rendererRestart),
                  authorities_(authorities), pacing_{clock}, gameplayAssistHints_(params.engineEvents)
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                  ,
                  qualification_{params.options.qualifySurfaceLifecycle}
#endif
            {
            }

            void BindHost(Runtime::RuntimeHost &host) noexcept {
                authorities_.runtime = &host;
            }

            /** @brief Activates the existing prepared core once, retaining view-before-dispatcher destruction order. */
            Result<void> StartRuntimeConsole() {
                if (console_)
                    return Result<void>::Success();
                if (!p_->consolePreparation || p_->operationServices.owner.get() != &p_->operationServices.operationStore ||
                    p_->configurationOwner.get() != &p_->configuration)
                    return Result<void>::Failure(Debug::MakeCommandError(Debug::CommandError::InvalidDescriptor));
                const auto preferences = Debug::ReadConsoleConfiguration(p_->configuration.Snapshot());
                if (preferences.HasError())
                    return Result<void>::Failure(preferences.ErrorValue());
                std::span<const Debug::OverlaySource> panels = p_->consoleLaunch.panels;
                if (!p_->consoleLaunch.overlays)
                    panels = preferences.Value().panels;
                auto started = Application::Internal::EditorConsoleExecution::Start(*p_->consolePreparation, p_->background.jobs,
                                                                                    p_->operationServices.owner, p_->configurationOwner,
                                                                                    std::string("Horo Engine ") +
                                                                                        HORO_ENGINE_VERSION_STRING + " / Editor",
                                                                                    panels, authorities_.network);
                if (started.HasError())
                    return Result<void>::Failure(started.ErrorValue());
                console_ = std::move(started).Value();
                const auto consoleVisible = console_->ConsoleVisible();
                if (consoleVisible.HasError())
                    return Result<void>::Failure(consoleVisible.ErrorValue());
                consoleView_ = std::make_unique<RuntimeConsoleView>(RuntimeConsoleViewPorts{p_->inputRouter,
                                                                                            console_->Dispatcher(),
                                                                                            *p_->consolePreparation->history,
                                                                                            *p_->consolePreparation->registry,
                                                                                            p_->operationServices.operationStore,
                                                                                            p_->configuration,
                                                                                            p_->logQuery,
                                                                                            {3, false, false},
                                                                                            &console_->Variables(),
                                                                                            true,
                                                                                            authorities_.network},
                                                                    RuntimeConsoleViewPresentation{consoleVisible.Value(),
                                                                                                   p_->consoleLaunch.overlays, panels});
                for (const auto &receipt : console_->Accepted())
                    if (!receipt.output.text.empty())
                        LOG_INFO("runtime.console", "%s", receipt.output.text.c_str());
                return Result<void>::Success();
            }

            /** @brief Submits UI visibility intents without treating an admission rejection as a fatal process-frame error. */
            void RequestRuntimeConsoleVisibility(const bool visible) {
                const auto requested = console_->RequestConsoleVisibility(visible);
                if (requested.HasError()) {
                    consoleView_->ReportRequestFailure(requested.ErrorValue());
                    LOG_WARN("runtime.console", "Visibility request rejected: %s", requested.ErrorValue().code.Value().c_str());
                }
            }

            /** @brief Uses the same Developer admission for panel-close and control-hub visibility intents. */
            void RequestRuntimeStoreOverlayVisibility(const Debug::OverlayVisibilityIntent &intent) {
                const auto requested = console_->RequestStoreOverlayVisibility(intent.source, intent.visible, {3, false, false});
                if (requested.HasError()) {
                    consoleView_->ReportPanelRequestFailure(requested.ErrorValue());
                    LOG_WARN("runtime.console", "Panel request rejected: %s", requested.ErrorValue().code.Value().c_str());
                }
            }

            /** @brief Reports pending activation errors once without preventing replacement requests from reaching the owner. */
            Result<void> DrainRuntimeConsoleOwner() {
                if (!console_)
                    return Result<void>::Success();
                const auto scene = authorities_.scene ? authorities_.scene->ActiveScene() : std::optional<Runtime::RuntimeSceneView>{};
                const auto drained = console_->OwnerSafePoint(std::chrono::steady_clock::now(), scene ? &*scene : nullptr);
                const auto &activation = console_->VariableActivationError();
                if (!activation) {
                    consoleActivationErrorCode_.clear();
                } else if (consoleActivationErrorCode_ != activation->code.Value()) {
                    consoleActivationErrorCode_ = activation->code.Value();
                    LOG_WARN("runtime.console", "Variable activation remains pending: %s", consoleActivationErrorCode_.c_str());
                }
                if (drained.HasError())
                    return drained;
                const auto publishedScene = consoleView_->PublishScene(scene ? &*scene : nullptr);
                if (publishedScene.HasError())
                    return publishedScene;
                const auto visible = console_->ConsoleVisible();
                if (visible.HasError())
                    return Result<void>::Failure(visible.ErrorValue());
                consoleView_->SetVisible(visible.Value());
                for (const auto source :
                     {Debug::OverlaySource::Logs, Debug::OverlaySource::Jobs, Debug::OverlaySource::Scene, Debug::OverlaySource::Network}) {
                    const auto preference = console_->StoreOverlayVisible(source, {3, false, false});
                    if (preference.HasError())
                        return Result<void>::Failure(preference.ErrorValue());
                    const auto projected = consoleView_->SetPanelVisibility(source, preference.Value());
                    if (projected.HasError())
                        return projected;
                }
                consoleView_->SynchronizeFocus(ConsolePresentationBlocked());
                return Result<void>::Success();
            }

            /** @brief Uses actual modal/native/window facts; requested console visibility cannot override these barriers. */
            bool ConsolePresentationBlocked() const {
                if (!pacing_.surface)
                    return true;
                const auto surface = pacing_.surface->Snapshot();
                if (surface.HasError() || surface.Value().state != Render::RenderSurfaceState::Ready)
                    return true;
                return p_->modalHost.TopModal() != nullptr || !p_->inputRouter.Snapshot().window.focused ||
                       (SDL_GetWindowFlags(p_->presentation.window) & SDL_WINDOW_MINIMIZED) != 0 || frameState_.nativePresentationPending ||
                       p_->inputRouter.HasHigherPriorityContext(Input::InputContextKind::ModalRoot);
            }

            /** @brief Uses the committed configurable action without installing a competing workspace input context. */
            Result<void> UpdateRuntimeConsoleShortcut() {
                const bool blocked = ConsolePresentationBlocked();
                const bool eligible = (consoleView_ && consoleView_->Interactive()) ||
                                      !p_->inputRouter.HasHigherPriorityContext(Input::InputContextKind::EditorWorkspace);
                if (frameState_.guiFrameStarted && !blocked && eligible && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                    const bool terminal =
                        Ui::ShortcutPressed(EditorActionBindings(kActionRuntimeConsoleToggle, settingsSnapshot_->settings.keymap.profile));
                    const bool overlays =
                        Ui::ShortcutPressed(EditorActionBindings(kActionRuntimeOverlaysToggle, settingsSnapshot_->settings.keymap.profile));
                    if (terminal || overlays) {
                        if (const auto started = StartRuntimeConsole(); started.HasError())
                            return started;
                    }
                    if (terminal)
                        RequestRuntimeConsoleVisibility(!consoleView_->Visible());
                    if (overlays)
                        consoleView_->SetOverlaysVisible(!consoleView_->OverlaysVisible());
                }
                if (consoleView_)
                    consoleView_->SynchronizeFocus(blocked);
                return Result<void>::Success();
            }

            Result<void> Startup(const CancellationToken &cancellation) override {
                if (auto bound = screenHost_->BindRuntimeDispatch(authorities_.runtime->DispatchSource()); bound.HasError())
                    return bound;
                if (auto liveUi = liveGui_.Start(BuildEditorGuiLiveReloadConfiguration()); liveUi.HasError())
                    return liveUi;
                if (p_->consoleLaunch.console || p_->consoleLaunch.overlays || !p_->consoleLaunch.startup.empty()) {
                    if (const auto started = StartRuntimeConsole(); started.HasError())
                        return started;
                }
                pacing_.hostCancellation = cancellation;
                const auto timing = p_->presentation.renderFrontend.PollNativePresentTiming();
                if (timing.HasError() &&
                    timing.ErrorValue().code.Value() != Render::FramePacingErrors::NativeTimingUnsupported.code.Value())
                    return Result<void>::Failure(timing.ErrorValue());
                // The selected backend remains fixed for this participant's lifetime.
                pacing_.nativeFeedbackSupported = timing.HasValue();
                p_->telemetry.nativeFeedbackSupported.Set(pacing_.nativeFeedbackSupported ? 1.0 : 0.0);
                auto created = EditorPresentationSurface::Create(1, *this);
                if (created.HasError())
                    return Result<void>::Failure(created.ErrorValue());
                pacing_.surface.emplace(std::move(created).Value());
                return UpdatePacingSurface();
            }

            /** @brief Services the host cap before the scheduler samples its independent clock. */
            Result<void> WaitForFrame() {
                for (;;) {
                    SDL_PumpEvents();
                    if (SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED))
                        return Result<void>::Success();  // Runtime event phase performs the actual close operation.
                    if (auto updated = UpdatePacingSurface(); updated.HasError())
                        return updated;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                    if (const auto *xr = p_->presentation.composition.xrPlay.get();
                        xr && xr->PresentationState() == Application::Internal::OpenXRPlayPresentation::FrameAdmitted)
                        return Result<void>::Success();  // SAME native xrWaitFrame later supplies selected-XR pacing.
#endif
                    const auto decision = pacing_.pacer.Poll(pacing_.clock.MonotonicNow(), *pacing_.hostCancellation,
                                                             screenHost_->IsApplicationCloseRequested());
                    if (decision.HasError())
                        return Result<void>::Failure(decision.ErrorValue());
                    if (decision.Value().disposition == Render::FramePacingDisposition::Ready)
                        return Result<void>::Success();
                    // A suspended surface still pumps runtime/events; it never admits native rendering.
                    const auto wait = decision.Value().disposition == Render::FramePacingDisposition::Suspended
                                          ? Duration::FromMilliseconds(2)
                                          : decision.Value().wait;
                    SDL_DelayNS(static_cast<Uint64>(wait.ToNanoseconds()));
                    if (decision.Value().disposition == Render::FramePacingDisposition::Suspended)
                        return Result<void>::Success();
                }
            }

            Result<void> OnPhase(const Runtime::RuntimePhase phase, const Runtime::FrameContext &context) override {
                return phase <= Runtime::RuntimePhase::VariableUpdate ? DispatchControlPhase(phase, context)
                                                                      : DispatchRenderPhase(phase, context);
            }

            /** @brief Samples committed configuration on the frame owner before dispatching queued notification hints. */
            Result<void> RefreshAccessibility() {
                const auto snapshot = p_->configuration.Snapshot();
                if (auto updated = RefreshRuntimeVisualAccessibility(snapshot, authorities_.ui, visualAccessibility_, authorities_.scene,
                                                                     viewportSceneState_);
                    updated.HasError())
                    return updated;
                try {
                    gameplayAssistHints_.NotifyCommitted(snapshot);
                } catch (const std::bad_alloc &) {
                    // A hint is optional. The publisher retains the revision for retry on the next frame.
                }
                return Result<void>::Success();
            }

            Result<void> DispatchControlPhase(const Runtime::RuntimePhase phase, const Runtime::FrameContext &context) {
                switch (phase) {
                    case Runtime::RuntimePhase::BeginFrame:
                        if (auto updated = RefreshAccessibility(); updated.HasError())
                            return updated;
                        PollShaderReload();
#if !defined(NDEBUG)
                        themeReload_.Update(static_cast<double>(context.variableDelta.ToNanoseconds()) / 1'000'000'000.0);
#endif
                        liveGui_.Update(static_cast<double>(context.variableDelta.ToNanoseconds()) / 1'000'000'000.0);
                        SyncControllerGyroscopeInterest();
                        p_->inputBackend.BeginFrame(frameState_.inputFrameNumber++);
                        return Result<void>::Success();
                    case Runtime::RuntimePhase::PollPlatformEvents:
                        return PollPlatformEvents();
                    case Runtime::RuntimePhase::BuildInputSnapshot:
                        return BuildEditorInput(context);
                    case Runtime::RuntimePhase::ApplyQueuedOwnerThreadCommands:
                        return DrainRuntimeConsoleOwner();
                    case Runtime::RuntimePhase::VariableUpdate:
                        return UpdatePresentation(context);
                    default:
                        return Result<void>::Success();
                }
            }

            Result<void> DispatchRenderPhase(const Runtime::RuntimePhase phase, const Runtime::FrameContext &context) {
                switch (phase) {
                    case Runtime::RuntimePhase::RenderExtraction:
                        return ExtractFrame();
                    case Runtime::RuntimePhase::RenderExecution:
                        if (console_) {
                            if (const auto drained = console_->RenderSafePoint(); drained.HasError())
                                return drained;
                        }
                        return ExecuteFrame(context);
                    case Runtime::RuntimePhase::RenderGui:
                        if (!frameState_.frame.has_value())
                            return Result<void>::Success();
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                        qualification_.RecordFrameWork(EditorSurfaceLifecycleQualification::FrameWork::GuiRender);
#endif
                        return ComposeGuiFrame();
                    case Runtime::RuntimePhase::Presentation:
                        return PresentFrame();
                    case Runtime::RuntimePhase::CommitDeferredLifecycleChanges:
                        screenHost_->OnRuntimeSceneCutoff(context);
                        return Result<void>::Success();
                    case Runtime::RuntimePhase::EndFrame:
                        return EndRuntimeFrame(context);
                    default:
                        return Result<void>::Success();
                }
            }

            Result<void> OnFixedUpdate(const Runtime::FixedStepContext &context) override {
                return screenHost_->OnRuntimeFixedUpdate(context);
            }

            Result<void> PrepareFixedCommit(const Runtime::FixedStepContext &context) override {
                return screenHost_->PrepareRuntimeFixedCommit(context);
            }

            void CommitFixedUpdate(const Runtime::FixedStepContext &context) noexcept override {
                screenHost_->CommitRuntimeFixedUpdate(context);
            }

            void AbortFixedUpdate(const Runtime::FixedStepContext &context) noexcept override {
                screenHost_->AbortRuntimeFixedUpdate(context);
            }

            void Shutdown() noexcept override {
                if (consoleView_) {
                    consoleView_->SetOverlaysVisible(false);
                    consoleView_->SetVisible(false);
                }
                if (console_)
                    console_->Stop();
                ShutdownShaderReload();
                themeReload_.Shutdown();
                try {
                    static_cast<void>(authorities_.packages->Close());
                } catch (...) {
                    // Retain the package owner until scheduler cancellation joins borrowed callbacks.
                    std::fputs("Package close raised before scheduler cancellation; retaining the owner.\n", stderr);
                }
                p_->background.jobs.StopAccepting();
                static_cast<void>(pacing_.pacer.Stop());
                try {
                    const auto canceled = CancelPreparedXrFrame();
                    if (canceled.HasError())
                        LOG_ERROR("editor.xr", "XR shutdown retains retirement debt: %s", canceled.ErrorValue().message.c_str());
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                    if (authorities_.agentPointing)
                        authorities_.agentPointing->Reset();
                    if (const auto pointer = xrWorldUiPointer_.Cancel(authorities_.ui); pointer.HasError())
                        LOG_ERROR("editor.xr", "XR World UI pointer shutdown: %s", pointer.ErrorValue().message.c_str());
#endif
                } catch (...) {
                    // Keep the app-owned XR/device parents for checked presentation teardown; never fake retirement here.
                    frameState_.frame.reset();
                    std::fputs("XR cancellation raised during shutdown; retaining native retirement ownership.\n", stderr);
                }
                if (frameState_.guiFrameStarted) {
                    ImGui::EndFrame();
                    frameState_.guiFrameStarted = false;
                }
                frameState_.extractedFrameReady = false;
                if (pacing_.surface) {
                    const auto closed = pacing_.surface->Close();
                    surfaceClosed_ = closed.HasValue();
                    if (closed.HasError()) {
                        const Error &error = closed.ErrorValue();
                        LOG_ERROR("editor.renderer.surface", "Surface Close failed [%s/%s]: %s", error.domain.Value().c_str(),
                                  error.code.Value().c_str(), error.message.c_str());
                    }
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                    qualificationPassed_ = closed.HasValue() && qualification_.Complete(closed.Value());
                    if (p_->options.qualifySurfaceLifecycle && qualificationPassed_)
                        std::puts("HoroEditor surface lifecycle qualification passed");
#endif
                }
                *rendererRestart_ = screenHost_->RendererRestartRequest();
                p_->inputRouter.CancelCapture(Input::CaptureCancellationReason::OwnerDestroyed);
                p_->modalHost.ForceDetachAllForShutdown();
                auto *playRetirement = screenHost_->Services().TryGet<EditorPlaySaveRetirement>();
                screenHost_->Shutdown();
                p_->operationServices.shaderBuild.Shutdown();
                p_->background.jobs.Shutdown(ShutdownPolicy::Cancel);
                ClosePlaySaveRetirementAfterJobs(playRetirement);
                (void)screenHost_->GameplayRetirements()->Close();
                try {
                    if (authorities_.packages->Close().HasError())
                        std::terminate();
                } catch (...) {
                    std::terminate();
                }
            }

            /** @brief Runs one explicit setup test between full RuntimeHost frames. */
            void PumpXrSetupTest() {
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (auto *xr = p_->presentation.composition.xrPlay.get()) {
                    xr->PumpSetupTest();
                    xr->PumpHapticPreview();
                }
#endif
            }

            /** @brief Reports actual successful native presentation, excluding acquisition-pending runtime ticks. */
            [[nodiscard]] bool HasPresentedFrame() const noexcept {
                return presentedFrames_ != 0;
            }

            /** @brief Reports whether shutdown published Close before backend teardown. */
            [[nodiscard]] bool SurfaceClosed() const noexcept {
                return surfaceClosed_;
            }

#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
            /** @brief Returns the real shutdown qualification result after RuntimeHost::Shutdown. */
            [[nodiscard]] bool QualificationPassed() const noexcept {
                return !p_->options.qualifySurfaceLifecycle || qualificationPassed_;
            }
#endif

        private:
            /** @brief Qualifies the completed frame before telemetry and bounded-process exit admission. */
            Result<void> EndRuntimeFrame(const Runtime::FrameContext &context) {
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (auto *xr = p_->presentation.composition.xrPlay.get()) {
                    if (const auto tail = xr->ProgressRenderTail(); tail.HasError())
                        return tail;
                    if (const auto applied = ApplyXrCanvasCompletion(*xr); applied.HasError())
                        return applied;
                }
#endif
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                if (const auto checked = QualifySurfaceFrame(); checked.HasError())
                    return checked;
#endif
                if (context.frameNumber % 60U == 1U) {
                    p_->telemetry.frameNumber.Set(static_cast<double>(context.frameNumber));
                    p_->telemetry.frameDuration.Set(static_cast<double>(context.variableDelta.ToNanoseconds()) / 1'000'000'000.0);
                    const Telemetry::Statistics statistics = Telemetry::Runtime::GetStatistics();
                    p_->telemetry.droppedRecords.Set(static_cast<double>(statistics.droppedRecords));
                    p_->telemetry.sinkFailures.Set(static_cast<double>(statistics.sinkFailures));
                }
                RequestBoundedCloseIfReady();
                return Result<void>::Success();
            }

            /** @brief Applies only the existing requested bounded-exit policy after actual successful presentations. */
            void RequestBoundedCloseIfReady() {
                if ((p_->options.exitAfterFirstFrame && HasPresentedFrame()) ||
                    (p_->options.exitAfterFrames > 0 && presentedFrames_ >= p_->options.exitAfterFrames)) {
                    ReportColorAtBoundedExit();
                    static_cast<void>(screenHost_->RequestCloseApplication());
                }
            }

            /** @brief Emits one bounded factual owner snapshot at an already-requested bounded exit, never per-frame GPU values. */
            void ReportColorAtBoundedExit() {
                if (colorExitReported_)
                    return;
                colorExitReported_ = true;
                const auto color = p_->presentation.viewportRenderer.ColorDiagnostics();
                const auto scene = viewportSceneState_->View();
                LOG_INFO("editor.color",
                         "status=%u active=%d automatic=%d accepted=%llu exposure_generation=%llu settings_generation=%llu reset=%d "
                         "output_revision=%llu unmanaged_sdr_preview=%d viewport_scene_domain=%llu viewport_instances=%zu",
                         static_cast<unsigned>(color.status), color.active, color.automatic,
                         static_cast<unsigned long long>(color.acceptedSubmission),
                         static_cast<unsigned long long>(color.exposureGeneration),
                         static_cast<unsigned long long>(color.settingsGeneration), color.resetPending,
                         static_cast<unsigned long long>(color.outputRevision), color.unmanagedSdrPreview,
                         static_cast<unsigned long long>(scene.lightSceneDomain), scene.instances.size());
            }

            /** @brief Invokes the retained frontend resize only from the frozen surface safe point. */
            Result<void> Resize(const Render::FramebufferExtent extent) override {
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                if (const auto admitted = qualification_.BeforeResize(); admitted.HasError())
                    return admitted;
#endif
                return p_->presentation.renderFrontend.Resize(extent);
            }

#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
            /** @brief Inspects the actual participant after all presentation phases without creating a parallel host. */
            Result<void> QualifySurfaceFrame() {
                const auto snapshot = pacing_.surface->Snapshot();
                if (snapshot.HasError())
                    return Result<void>::Failure(snapshot.ErrorValue());
                return qualification_.EndFrame(snapshot.Value());
            }
#endif

            /** @brief Resolves desired physical collection only when canonical effective bindings change. */
            void SyncControllerGyroscopeInterest() {
                const auto revision = p_->inputRouter.RoutingState({}).configurationRevision;
                if (revision == frameState_.inputGyroscopeRevision)
                    return;
                frameState_.inputGyroscopeRevision = revision;
                bool enabled = false;
                if (revision != 0) {
                    for (const auto &action : p_->inputRouter.Actions()) {
                        const auto &overrides = p_->inputRouter.Profile().overrides;
                        const auto overrideValue = std::ranges::find(overrides, action.id, &Input::BindingOverride::action);
                        const auto &bindings = overrideValue == overrides.end() ? action.defaultBindings : overrideValue->bindings;
                        enabled = std::ranges::any_of(bindings, [](const auto &binding) {
                            return binding.kind == Input::BindingControlKind::GyroscopeAxis &&
                                   binding.gyroscope.source == Input::GyroscopeSource::Gamepad;
                        });
                        if (enabled)
                            break;
                    }
                }
                p_->inputBackend.SetGamepadGyroscopeEnabled(enabled);
            }

            Result<void> BuildEditorInput(const Runtime::FrameContext &context) {
                auto &composition = p_->presentation.composition;
                // The router borrows this snapshot through the later GUI/update phases; a local copy would expire on return.
                const Input::RawInputSnapshot &raw = p_->inputBackend.Commit();
                if (composition.simulator && (!composition.simulatorSelection.bind || composition.simulatorSelection.selected)) {
                    if (auto built = composition.simulator->BuildInputSnapshot(context, raw); built.HasError())
                        return built;
                }
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                else if (composition.xrPlay) {
                    if (auto built = composition.xrPlay->BuildInputSnapshot(context, raw); built.HasError()) {
                        if (authorities_.agentPointing)
                            authorities_.agentPointing->Reset();
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION)
                        if (auto *speech = screenHost_->Services().TryGet<EditorMicrophoneSpeechSession>())
                            speech->RetirePointingSource();
                        xrSpeechPointing_.Reset();
#endif
                        if (const auto cancelled = xrWorldUiPointer_.Cancel(authorities_.ui); cancelled.HasError())
                            return Result<void>::Failure(WithCause(built.ErrorValue(), cancelled.ErrorValue()));
                        return built;
                    }
                }
#endif
                else
                    p_->inputRouter.BeginFrame(raw);
                // Removed contexts cannot receive actions. Retire their owned name leases here,
                // before a replacement screen reads actions; live/preempted contexts drain their own releases.
                for (std::size_t index = 0; index < Input::MaximumAccessibilityMappings; ++index) {
                    Input::RetiredInputActionRelease retired;
                    if (!p_->inputRouter.TryDequeueRetiredActionRelease(retired))
                        break;
                }
                if (consoleView_)
                    consoleView_->SynchronizeFocus(ConsolePresentationBlocked());
                screenHost_->OnInputSnapshot();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (composition.xrPlay && p_->options.xrInputPlayer) {
                    constexpr auto nanosecondsPerMillisecond = 1'000'000;
                    const auto milliseconds =
                        static_cast<std::uint64_t>(context.presentationAdmittedDuration.ToNanoseconds() / nanosecondsPerMillisecond);
                    const auto pointer = composition.xrPlay->ReadWorldUiPointer(p_->options.xrInputPlayer->player);
                    const auto routed = xrWorldUiPointer_.Update(pointer, *composition.xrPlay, authorities_.ui, milliseconds);
                    const auto route = routed.HasError() ? ImmersivePointingPressEdge::Route::Unresolved : routed.Value();
                    using PressRouting = Application::Internal::OpenXRWorldUiPressRouting;
                    const auto ownership = route == ImmersivePointingPressEdge::Route::WorldUi      ? PressRouting::WorldUi
                                           : route == ImmersivePointingPressEdge::Route::Unresolved ? PressRouting::Unresolved
                                                                                                    : PressRouting::Scene;
                    composition.xrPlay->ObserveWorldUiPressRouting(context, p_->options.xrInputPlayer->player, pointer, ownership);
                    if (authorities_.agentPointing)
                        authorities_.agentPointing->Observe(pointer, route);
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION)
                    if (auto *speech = screenHost_->Services().TryGet<EditorMicrophoneSpeechSession>())
                        xrSpeechPointing_.Update(*speech, *composition.xrPlay, pointer, route);
#endif
                    if (routed.HasError())
                        return Result<void>::Failure(routed.ErrorValue());
                    return Result<void>::Success();
                }
#endif
                return Result<void>::Success();
            }

            Result<void> PollPlatformEvents() {
                while (const std::optional<EditorMenuInvocation> invocation = PollNativeEditorMenuAction()) {
                    screenHost_->DispatchMenuInvocation(*invocation);
                }
                p_->projectCreationService.PumpMainThread();
                p_->engineEvents.DispatchQueued();
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                if (const auto prepared = qualification_.BeforeEvents(*p_->presentation.window); prepared.HasError())
                    return prepared;
#endif
                SDL_Event event;
                while (SDL_PollEvent(&event))
                    DispatchPlatformEvent(event);

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (auto *xr = p_->presentation.composition.xrPlay.get()) {
                    if (auto events = xr->PollEvents(); events.HasError())
                        return events;
                }
#endif
                if (!nativeMenuInstalled_) {
                    InstallNativeEditorMenuBar(GetEditorMenuModel(), p_->localization);
                    nativeMenuInstalled_ = true;
                }
                return Result<void>::Success();
            }

            /** @brief Routes one event while retaining window-specific recovery and close ownership. */
            void DispatchPlatformEvent(const SDL_Event &event) {
                DispatchShaderReloadCommand(event);
                ObserveSurfaceRecoveryEvent(event);
                ImGui_ImplSDL3_ProcessEvent(&event);
                p_->inputBackend.ProcessEvent(event);

                // SDL3 drag-and-drop: forward dropped file paths to the active import modal.
                if (event.type == SDL_EVENT_DROP_FILE) {
                    const char *droppedPath = event.drop.data;
                    if (droppedPath && droppedPath[0]) {
                        screenHost_->HandleDropFiles({std::filesystem::path(droppedPath)});
                    }
                }

                if (IsHostCloseRequest(event, p_->presentation.window)) {
                    static_cast<void>(screenHost_->RequestCloseApplication());
                    authorities_.runtime->RequestShutdown();
                }
            }

            /** @brief Pumps completed shader work before native frame admission. */
            void PollShaderReload() {
                if (!p_->operationServices.shaderReload)
                    return;
                const auto pumped = p_->operationServices.shaderReload->Poll();
                if (pumped.HasError())
                    LOG_ERROR("editor.shader_reload", "%s", pumped.ErrorValue().message.c_str());
            }

            /** @brief Drains the optional development producer while its compiler and graphics owners live. */
            void ShutdownShaderReload() {
                if (p_->operationServices.shaderReload)
                    static_cast<void>(p_->operationServices.shaderReload->Shutdown());
            }

            /** @brief Admits only the nonrepeating developer chord from this host window. */
            bool IsShaderReloadKeyChord(const SDL_Event &event) const {
                return event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                       event.key.windowID == SDL_GetWindowID(p_->presentation.window) && (event.key.mod & SDL_KMOD_CTRL) != 0 &&
                       (event.key.mod & SDL_KMOD_ALT) != 0;
            }

            /** @brief Explicit developer commands are available only with an injected qualified compiler/recipe. */
            void DispatchShaderReloadCommand(const SDL_Event &event) {
                auto *reload = p_->operationServices.shaderReload;
                if (!reload || !IsShaderReloadKeyChord(event))
                    return;
                if (event.key.key != SDLK_R && event.key.key != SDLK_C)
                    return;
                const auto result = event.key.key == SDLK_R ? reload->Reload() : reload->Cancel();
                if (result.HasError())
                    LOG_ERROR("editor.shader_reload", "%s", result.ErrorValue().message.c_str());
            }

            /** @brief Requests a fresh surface candidate once for all output notifications in the current event batch. */
            void QueueWindowDisplayTransition() noexcept {
                displayChangePending_ = true;
                surfaceRecovery_ = EditorSurfaceRecovery::Retry;
            }

            /** @brief Accepts owning-window notifications and mode changes of its currently attached display. */
            void ObserveSurfaceRecoveryEvent(const SDL_Event &event) {
                switch (event.type) {
                    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
                    case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED:
                        if (event.display.displayID != 0 && event.display.displayID == SDL_GetDisplayForWindow(p_->presentation.window))
                            QueueWindowDisplayTransition();
                        break;
                    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
                    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
                    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                        if (event.window.windowID == SDL_GetWindowID(p_->presentation.window))
                            QueueWindowDisplayTransition();
                        break;
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    case SDL_EVENT_WINDOW_RESTORED:
                    case SDL_EVENT_WINDOW_EXPOSED:
                        if (event.window.windowID == SDL_GetWindowID(p_->presentation.window))
                            surfaceRecovery_ = EditorSurfaceRecovery::Retry;
                        break;
                    default:
                        break;
                }
            }

            /** @brief Builds and publishes a matching atlas once per observed display generation. */
            [[nodiscard]] EditorFontAtlasOwner RefreshGuiFonts() {
                if (fontDisplayRevision_ == windowDisplayRevision_)
                    return {};
                fontDisplayRevision_ = windowDisplayRevision_;
                auto &io = p_->presentation.io;
                const auto density = QueryRasterizerDensity(p_->presentation.window);
                if (!io.Fonts->ConfigData.empty() && io.Fonts->ConfigData.front().RasterizerDensity == density)
                    return {};
                try {
                    return ReplaceGuiFonts(io, density);
                } catch (const std::filesystem::filesystem_error &error) {
                    LOG_WARN("editor.font", "Keeping the active editor font atlas: %s", error.what());
                    return {};
                } catch (const std::bad_alloc &) {
                    LOG_WARN("editor.font", "Keeping the active editor font atlas: replacement allocation failed.");
                    return {};
                }
            }

            /** @brief Commits prepared font roles after renderer admission and returns the previous CPU owner. */
            [[nodiscard]] EditorFontAtlasOwner ReplaceGuiFonts(ImGuiIO &io, float density) {
                static_assert(std::is_nothrow_move_assignable_v<Fonts>);
                EditorFontAtlasOwner candidate{IM_NEW(ImFontAtlas)()};
                auto fonts = LoadEditorFonts(*candidate, density);
                if (!fonts.sans || !fonts.sansCompact || !fonts.sansEmphasis || !fonts.monospace || !fonts.monospaceEmphasis ||
                    !fonts.icon || !candidate->Build()) {
                    LOG_WARN("editor.font", "Keeping the active editor font atlas: replacement roles or pixels are unavailable.");
                    return {};
                }
                if (const auto replaced = ReplaceEditorFontAtlas(p_->presentation.guiRenderer, *candidate); replaced.HasError()) {
                    LOG_WARN("editor.font", "Keeping the active editor font atlas: %s", replaced.ErrorValue().message.c_str());
                    return {};
                }
                EditorFontAtlasOwner previous{std::exchange(io.Fonts, candidate.release())};
                io.FontDefault = fonts.sans;
                p_->fonts = std::move(fonts);
                return previous;
            }

            Result<void> UpdatePresentation(const Runtime::FrameContext &context) {
                if (visualAccessibility_)
                    ApplyEditorThemeAccessibility(*visualAccessibility_, *p_->presentation.window, displayToWindowScale_);
                const auto surface = Theme::Bg0();
                const auto text = Theme::Text();
                windowChrome_.SyncCaption(*p_->presentation.window, p_->caption);
                windowChrome_.Update(*p_->presentation.window, {{surface.x, surface.y, surface.z}, {text.x, text.y, text.z}});
                if (const auto updated = UpdatePacingSurface(); updated.HasError())
                    return updated;
                const auto snapshot = pacing_.surface->Snapshot();
                if (snapshot.HasError())
                    return Result<void>::Failure(snapshot.ErrorValue());
                frameState_.extractedFrameReady = false;
                frameState_.focusedWidgetInputContext.Reset();
                if (!frameState_.nativePresentationPending && snapshot.Value().state == Render::RenderSurfaceState::Ready) {
                    // Consume the preceding viewport request before Draw captures its current image identity.
                    if (const auto prepared = PrepareViewportResources(); prepared.HasError())
                        return prepared;
                    viewportSceneState_->SetCameraCrossFadeCapacity(p_->presentation.viewportRenderer.CameraCrossFadeCapacity());
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                    qualification_.RecordFrameWork(EditorSurfaceLifecycleQualification::FrameWork::GuiBegin);
#endif
                    if (const Result<void> guiBegun = p_->presentation.guiRenderer.BeginFrame(); guiBegun.HasError()) {
                        return guiBegun;
                    }
                    auto previousAtlas = RefreshGuiFonts();  // Keep ImGui's cached font pointers valid through NewFrame.
#if defined(_WIN32)
                    questPanels_.input();
#endif
                    ImGui::NewFrame();
                    frameState_.guiFrameStarted = true;

                    if (p_->presentation.io.WantTextInput) {
                        frameState_.focusedWidgetInputContext = p_->inputRouter.PushContext(Input::InputContextId{"editor.focused_widget"},
                                                                                            Input::InputContextKind::FocusedGuiWidget);
                    }
                }

                *settingsSnapshot_ = p_->settings.Snapshot();
                if (settingsSnapshot_->revision != appliedKeymapRevision_) {
                    const auto projectRoot = screenHost_->CurrentProjectRoot();
                    auto profile = Result<Input::InputBindingProfile>::Success(settingsSnapshot_->settings.keymap.profile);
                    if (screenHost_->ActiveRoute().kind == GuiRouteKind::EditorWorkspace && !projectRoot.empty())
                        profile = LoadProjectInputLayers(projectRoot);
                    if (profile.HasError())
                        LOG_ERROR("editor.input", "Keeping the last valid editor keymap: %s", profile.ErrorValue().message.c_str());
                    else if (const auto applied =
                                 ActivateEditorInputProfile(p_->inputRouter, profile.Value(), p_->settings.ContributedInputActions());
                             applied.HasError())
                        LOG_ERROR("editor.input", "Unable to activate editor keymap: %s", applied.ErrorValue().message.c_str());
                    appliedKeymapRevision_ = settingsSnapshot_->revision;
                }
                const float deltaSeconds = static_cast<float>(context.variableDelta.ToNanoseconds()) / 1'000'000'000.0F;
                if (const auto console = UpdateRuntimeConsoleShortcut(); console.HasError())
                    return console;
                p_->modalHost.OnUpdate(deltaSeconds);
                screenHost_->OnUpdate(deltaSeconds);
                authorities_.pollWorkspaceClients();
                // Independent owner pumping continues after modal closure or project route departure.
                static_cast<void>(authorities_.packages->Pump(Packages::PackageActivationBoundary::Running));
                authorities_.navigation->Pump();
                return Result<void>::Success();
            }

            /** @brief Draws only the modal-owned dim surface without changing extraction or modal ownership. */
            void DrawModalBackdrop() {
                if (const EditorModal *const modal = p_->modalHost.TopModal(); modal != nullptr && modal->Presentation().dimWorkspace) {
                    const ImGuiViewport *viewport = ImGui::GetMainViewport();
                    ImGui::SetNextWindowPos(viewport->Pos);
                    ImGui::SetNextWindowSize(viewport->Size);
                    ImGui::SetNextWindowBgAlpha(0.58F);
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
                    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.0F, 0.0F, 0.0F, 1.0F});
                    ImGui::Begin("##ModalWorkspaceBackdrop", nullptr,
                                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
                    ImGui::End();
                    ImGui::PopStyleColor();
                    ImGui::PopStyleVar();
                }
            }

            /** @brief Declares the historical linear scene background's version-one ingress separately from the UI backdrop. */
            Render::ClearColor ViewportSceneClearColor() const {
                const auto rgb = viewportSceneState_->Background().value_or(Math::Vec3{0.035F, 0.045F, 0.070F});
                const Render::ClearColor legacy{rgb.x, rgb.y, rgb.z, 1.0F};
                if (!p_->presentation.viewportRenderer.ColorDiagnostics().active)
                    return legacy;
                const auto ap1 = Render::ConvertSceneColorToAcesCg({legacy.red, legacy.green, legacy.blue},
                                                                   {Render::SceneColorEncoding::LegacyLinearRec709D65, 1});
                if (ap1.HasError())
                    std::terminate();  // Fixed finite literal and pinned matrix; no fallible external data reaches this policy.
                return {ap1.Value().x, ap1.Value().y, ap1.Value().z, legacy.alpha};
            }

            Result<void> ExtractFrame() {
                if (!frameState_.guiFrameStarted)
                    return Result<void>::Success();

                p_->caption.height = 0;
                GuiLive::Invoke<&GuiScreenHost::Draw>(liveGui_.Registry(), *screenHost_);
                if (consoleView_) {
                    consoleView_->Draw(p_->localization, p_->fonts, ConsolePresentationBlocked(), std::chrono::steady_clock::now());
                    if (const auto intent = consoleView_->TakeVisibilityRequest())
                        RequestRuntimeConsoleVisibility(*intent);
                    while (const auto intent = consoleView_->TakePanelVisibilityRequest())
                        RequestRuntimeStoreOverlayVisibility(*intent);
                }
                DrawModalBackdrop();
                p_->modalHost.Draw(liveGui_.Registry());
                ImGui::Render();
#if defined(_WIN32)
                questPanels_.publish();
#endif
                frameState_.guiFrameStarted = false;
                if (auto failure = viewportSceneState_->TakeCameraPreviewError())
                    return Result<void>::Failure(std::move(*failure));
                // Draw may synchronously start Play; its cold Scene/UI preparation still precedes native admission.
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                qualification_.RecordFrameWork(EditorSurfaceLifecycleQualification::FrameWork::Extraction);
#endif
                frameState_.preparedPasses.count = 0;
                const auto &preparedWorld = frameState_.preparedPasses.world;
                const auto currentWorld = CurrentMountedViewport();
                const auto viewportScene = ReadViewportScene(currentWorld);
                const bool prepared = currentWorld.owner.IsValid()
                                          ? currentWorld.packet == preparedWorld.packet
                                          : !preparedWorld.owner.IsValid() && frameState_.preparedPasses.viewportMeshResourceGeneration ==
                                                                                  viewportSceneState_->MeshResourceGeneration();
                if (const auto viewportExtent = p_->presentation.viewportRenderer.RequestedExtent();
                    !UsesXrPresentation() && viewportScene && viewportScene->lightSceneDomain != 0 && prepared &&
                    CanSubmitViewportPass(viewportExtent)) {
                    if (const Result<void> resized = ResizeLegacyViewportTarget(viewportExtent); resized.HasError())
                        return resized;
                    const auto editorScene = currentWorld.owner.IsValid() ? EditorViewportSceneView{} : viewportSceneState_->View();
                    auto &renderer = p_->presentation.viewportRenderer;
                    renderer.RequestDaylightSky(viewportSceneState_->Background().has_value());
                    renderer.RequestSurfacePaint(currentWorld.owner.IsValid() ? std::span<const EditorViewportSurfacePaint>{}
                                                                              : viewportSceneState_->AuthoredTints());
                    if (const auto camera = renderer.PrepareCameraCrossFadeFrame(editorScene.cameraCrossFade); camera.HasError())
                        return camera;
                    if (const auto motion = renderer.PrepareTemporalMotion(editorScene.motion); motion.HasError())
                        return motion;
                    frameState_.preparedPasses.descriptors[frameState_.preparedPasses.count++] =
                        Render::RenderPassDescriptor{.id = Render::RenderPassId{1},
                                                     .kind = Render::RenderPassKind::Graphics,
                                                     .staticMesh =
                                                         Render::StaticMeshPassDescriptor{.target = p_->presentation.viewportTarget,
                                                                                          .extent = {viewportExtent.width,
                                                                                                     viewportExtent.height},
                                                                                          .scene = *viewportScene,
                                                                                          .clearColor = ViewportSceneClearColor()}};
                }
                frameState_.preparedPasses.descriptors[frameState_.preparedPasses.count++] =
                    Render::RenderPassDescriptor{.id = Render::RenderPassId{2},
                                                 .kind = Render::RenderPassKind::Graphics,
                                                 .primaryOutput =
                                                     Render::PrimaryOutputAttachment{.loadOperation =
                                                                                         Render::AttachmentLoadOperation::Clear,
                                                                                     .storeOperation =
                                                                                         Render::AttachmentStoreOperation::Store,
                                                                                     .clearColor =
                                                                                         Render::ClearColor{Theme::Bg0().x, Theme::Bg0().y,
                                                                                                            Theme::Bg0().z, 1.0F}}};
                frameState_.extractedFrameReady = true;
                return Result<void>::Success();
            }

            /** @brief Resets scheduling when focus changes without changing renderer or simulation clock. */
            Result<void> UpdateSurfaceFocus() {
                const auto flags = SDL_GetWindowFlags(p_->presentation.window);
                if (const bool focused = (flags & SDL_WINDOW_INPUT_FOCUS) != 0; focused != pacing_.focused) {
                    pacing_.focused = focused;
                    if (auto reset = pacing_.pacer.Reset(); reset.HasError())
                        return reset;
                }
                return Result<void>::Success();
            }

            /** @brief Resolves the immutable request already admitted by the selected native backend at startup. */
            Render::PresentMode SurfacePresentMode() const noexcept {
                using enum Render::PresentMode;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (p_->presentation.composition.xrSession)
                    return Immediate;  // Negotiated before acquisition; desktop FIFO cannot pace an XR mirror.
#endif
                return p_->options.exitAfterFirstFrame || p_->options.exitAfterFrames > 0 ? Immediate : Fifo;
            }

            /** @brief Samples cancellation before active-frame ownership at the native safe point. */
            EditorSurfaceAdmission SurfaceAdmission() const noexcept {
                using enum EditorSurfaceAdmission;
                if (pacing_.hostCancellation && pacing_.hostCancellation->IsCancellationRequested())
                    return Cancelled;
                if (frameState_.frame)
                    return FrameActive;
                return Idle;
            }

            /** @brief Reports the unchanged native diagnostic; qualification may reject lost error/cause evidence. */
            Result<void> ReportNativeSurfaceFailure(const Error &error) {
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                if (const auto checked = qualification_.ObserveFailure(error); checked.HasError())
                    return checked;
#endif
                LOG_ERROR("editor.renderer.surface", "Native surface lost [%s/%s]: %s; awaiting an owner-window recovery event",
                          error.domain.Value().c_str(), error.code.Value().c_str(), error.message.c_str());
                return Result<void>::Success();
            }

            /** @brief Keeps native surface loss event-pumpable while preserving its exact typed diagnostic. */
            Result<void> UpdatePacingSurface() {
                if (const auto focused = UpdateSurfaceFocus(); focused.HasError())
                    return focused;
                const auto extent = QuerySurfaceExtent(p_->presentation.window);
                if (extent.HasError())
                    return Result<void>::Failure(extent.ErrorValue());
                frameState_.nativePresentationPending = false;
                const auto mode = SurfacePresentMode();
                if (displayChangePending_) {
                    if (windowDisplayRevision_ == (std::numeric_limits<std::uint64_t>::max)())
                        return Result<void>::Failure(MakeEditorRendererError("editor.renderer.display_revision_exhausted",
                                                                             "Window display observation revision is exhausted."));
                    ++windowDisplayRevision_;
                    displayChangePending_ = false;
                }
                auto observed =
                    pacing_.surface->Observe(extent.Value(), {mode, mode, Render::PresentModeResolution::Exact, 0}, SurfaceAdmission(),
                                             std::exchange(surfaceRecovery_, EditorSurfaceRecovery::Defer), windowDisplayRevision_);
                if (observed.HasError())
                    return Result<void>::Failure(observed.ErrorValue());
                if (observed.Value().nativeFailure) {
                    if (const auto reported = ReportNativeSurfaceFailure(*observed.Value().nativeFailure); reported.HasError())
                        return reported;
                }
                if (observed.Value().snapshot.active)
                    pacing_.committedOutputExtent = observed.Value().snapshot.active->extent;
                // Realize the surface's frozen generation before borrowing a native drawable.
                // Pending resize retirement must never acquire from the superseded chain.
                if (observed.Value().snapshot.state == Render::RenderSurfaceState::Ready && observed.Value().snapshot.active &&
                    SurfaceAdmission() == EditorSurfaceAdmission::Idle) {
                    const auto available =
                        p_->presentation.renderFrontend.PollPresentationAvailability(observed.Value().snapshot.active->extent);
                    if (available.HasError()) {
                        const auto &error = available.ErrorValue();
                        if (error.domain.Value() != Render::RenderPresentationErrors::DrawableUnavailable.domain.Value() ||
                            error.code.Value() != Render::RenderPresentationErrors::DrawableUnavailable.code.Value())
                            return Result<void>::Failure(error);
                        frameState_.nativePresentationPending = true;
                    } else {
                        frameState_.nativePresentationPending = !available.Value();
                    }
                }
                if (observed.Value().snapshot.state == Render::RenderSurfaceState::Ready &&
                    SurfaceAdmission() == EditorSurfaceAdmission::Idle && !frameState_.nativePresentationPending &&
                    (authorities_.ui.Phase() == Application::Internal::RuntimeUiPaintHostPhase::Active ||
                     authorities_.ui.Phase() == Application::Internal::RuntimeUiPaintHostPhase::NoSource)) {
                    const auto output = CaptureRuntimeUiOutput(*p_->presentation.window, pacing_.committedOutputExtent);
                    if (output.HasError())
                        return Result<void>::Failure(output.ErrorValue());
                    const auto updated = authorities_.ui.UpdateOutput(output.Value());
                    if (updated.HasError())
                        return updated;
                }
                return pacing_.pacer.Configure({p_->options.frameRateLimit}, observed.Value().snapshot);
            }

            /** @brief Withdraws a frozen World pass if its exact publication retired after extraction. */
            void DropRetiredMountedViewport() {
                auto &passes = frameState_.preparedPasses;
                if (!passes.world.owner.IsValid() || passes.count != 2 || !passes.descriptors.front().staticMesh)
                    return;
                if (const auto current = CurrentMountedViewport(); current.packet == passes.world.packet && ReadViewportScene(current))
                    return;
                passes.descriptors.front() = std::move(passes.descriptors.back());
                --passes.count;
            }

            /** @brief Uses the exact post-GUI descriptors while frontend resources are still outside a native frame. */
            Result<void> PrepareViewportLightingFrame(const std::uint64_t frameId) {
                DropRetiredMountedViewport();
                const auto &world = frameState_.preparedPasses.world;
                const auto view = world.owner.IsValid() ? world.view : p_->presentation.viewportRenderer.LightingViewIdentity();
                for (const auto &descriptor : std::span{frameState_.preparedPasses.descriptors}.first(frameState_.preparedPasses.count)) {
                    if (!descriptor.staticMesh)
                        continue;
                    auto &renderer = p_->presentation.viewportRenderer;
                    if (const auto temporal = renderer.PrepareTemporalFrame(*descriptor.staticMesh, frameId); temporal.HasError())
                        return temporal;
                    const auto prepared = renderer.PrepareLightingFrame(*descriptor.staticMesh, view);
                    if (prepared.HasError())
                        return prepared;
                }
                return Result<void>::Success();
            }

            /** @brief Rechecks only frozen-output availability; extraction and projection remain unchanged. */
            Result<bool> PollFrozenPresentationFrame() {
                const auto available = p_->presentation.renderFrontend.PollPresentationAvailability(pacing_.committedOutputExtent);
                if (available.HasError()) {
                    const auto &error = available.ErrorValue();
                    if (error.domain.Value() == Render::RenderPresentationErrors::DrawableUnavailable.domain.Value() &&
                        error.code.Value() == Render::RenderPresentationErrors::DrawableUnavailable.code.Value())
                        return Result<bool>::Success(false);
                    return Result<bool>::Failure(error);
                }
                return available;
            }

            /** @brief Preserves unread normalized view time across deferred/canceled attempts without creating a clock. */
            void PrepareColorClock(const Runtime::FrameContext &context) {
                colorCandidateTime_ = context.presentationAdmittedDuration;
                const auto elapsed = colorClockAccepted_ ? (colorCandidateTime_ - colorAcceptedTime_).ToNanoseconds() : 0;
                const float seconds = std::clamp(static_cast<float>(elapsed) / 1'000'000'000.0F, 0.0F, 1.0F);
                p_->presentation.viewportRenderer.SetColorFrameDelta(seconds);
            }

            Result<bool> BeginRenderFrame(const Runtime::FrameContext &context) {
                const auto available = PollFrozenPresentationFrame();
                if (available.HasError())
                    return Result<bool>::Failure(available.ErrorValue());
                if (!available.Value())
                    return Result<bool>::Success(false);
                PrepareColorClock(context);
                if (const auto preparedLighting = PrepareViewportLightingFrame(context.frameNumber); preparedLighting.HasError()) {
                    p_->presentation.viewportRenderer.FinishColorFrame(false);
                    if (preparedLighting.ErrorValue().code.Value() == ViewportColorErrors::Pending.code.Value())
                        return Result<bool>::Success(false);
                    return IsDeferredFrameAdmission(preparedLighting.ErrorValue()) ? Result<bool>::Success(false)
                                                                                   : Result<bool>::Failure(preparedLighting.ErrorValue());
                }
#if defined(HORO_HAS_RENDER_VULKAN)
                if (const auto canvas = PrepareSceneCanvasFrame(context); canvas.HasError()) {
                    p_->presentation.viewportRenderer.FinishColorFrame(false);
                    return Result<bool>::Failure(canvas.ErrorValue());
                }
#endif
                const Render::FramebufferExtent outputExtent = pacing_.committedOutputExtent;
                pacing_.presentingFrameNumber = context.frameNumber;

#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                qualification_.RecordFrameWork(EditorSurfaceLifecycleQualification::FrameWork::NativeBegin);
#endif
                auto begun = p_->presentation.renderFrontend.BeginFrame(
                    Render::FrameDescriptor{.frameNumber = context.frameNumber, .outputExtent = outputExtent});
                if (begun.HasError() && IsDeferredFrameAdmission(begun.ErrorValue())) {
                    p_->presentation.viewportRenderer.FinishColorFrame(false);
                    return Result<bool>::Success(false);
                }
                if (begun.HasError())
                    return Result<bool>::Failure(begun.ErrorValue());
                frameState_.frame.emplace(std::move(begun).Value());
                return Result<bool>::Success(true);
            }

#if defined(HORO_HAS_RENDER_VULKAN)
            /** @brief Retains an exact submitted source and its optional shared World plane. */
            struct PreparedSceneCanvas final {
                Runtime::Ui::RuntimeUiInstanceId instance;
                std::optional<Runtime::Ui::UiWorldCanvasProjection> plane;
                std::optional<Math::Mat4> transform;
            };

            /** @brief Captures matching draw and interaction evidence from the current owner-lane World entity. */
            static Result<bool> PlaceWorldCanvas(const Application::Internal::RuntimeUiPaintSceneCanvasFrame &canvas,
                                                 PreparedSceneCanvas &placement) {
                using namespace Application::Internal;
                const auto source = canvas.worldCanvas->currentScene.lock();
                const auto scene = source ? (*source)() : std::nullopt;
                if (!scene || scene->RuntimeId() != canvas.scene)
                    return Result<bool>::Success(false);
                const auto plane = CaptureRuntimeUiPaintWorldCanvasPlane(*scene, *canvas.worldCanvas);
                if (plane.HasError())
                    return Result<bool>::Success(false);
                const auto transform = BuildRuntimeUiPaintWorldCanvasTransform(plane.Value());
                if (transform.HasError())
                    return Result<bool>::Failure(transform.ErrorValue());
                placement.plane = plane.Value();
                placement.transform = transform.Value();
                return Result<bool>::Success(true);
            }

            /** @brief Resolves one authored canvas against the exact ordinary scene pass before acquiring native output. */
            Result<void> PrepareSceneCanvasFrame(const Runtime::FrameContext &context) {
                using namespace Application::Internal;
                frameState_.sceneCanvas.reset();
                const auto &composition = p_->presentation.composition;
                auto *viewport = composition.desktopCanvasViewport;
                if (!viewport || !composition.sceneCanvasConsumer)
                    return Result<void>::Success();
                const auto &passes = frameState_.preparedPasses;
                if (UsesXrPresentation() || passes.world.owner.IsValid() || passes.count != 2 || !passes.descriptors.front().staticMesh ||
                    !viewport->CanComposeViewportCanvas())
                    return Result<void>::Success();
                const auto &pass = *passes.descriptors.front().staticMesh;
                const auto source = authorities_.ui.ReadSceneCanvasFrame(context.frameNumber, {pass.scene.lightSceneDomain});
                if (source.HasError())
                    return Result<void>::Failure(source.ErrorValue());
                if (!source.Value()) {
                    viewport->ReleaseViewportCanvas();
                    return Result<void>::Success();
                }
                const auto &canvas = *source.Value();
                PreparedSceneCanvas placement{.instance = canvas.instance};
                if (canvas.worldCanvas) {
                    const auto world = PlaceWorldCanvas(canvas, placement);
                    if (world.HasError())
                        return Result<void>::Failure(world.ErrorValue());
                    if (!world.Value())
                        return Result<void>::Success();
                } else if (canvas.program->projection.pixelExtent !=
                           Runtime::Ui::UiCanvasPixelExtent{pass.extent.width, pass.extent.height}) {
                    return Result<void>::Success();
                }
                using Render::UiRenderCompositionSpace;
                const auto space = canvas.worldCanvas ? UiRenderCompositionSpace::World : UiRenderCompositionSpace::Camera;
                Render::RenderGraphLimits limits;
                limits.maxPasses = canvas.program->maximumPasses;
                const EditorViewportRendererVulkan::ViewportCanvasPreparation request{*canvas.program,
                                                                                      *canvas.prototype,
                                                                                      canvas.textures,
                                                                                      *canvas.kernel,
                                                                                      *composition.sceneCanvasConsumer,
                                                                                      space,
                                                                                      limits};
                if (const auto prepared = viewport->PrepareViewportCanvas(pass, request, context.cancellation); prepared.HasError())
                    return prepared;
                frameState_.sceneCanvas.emplace(std::move(placement));
                return Result<void>::Success();
            }
#endif

            /** @brief Encodes the selected prepared desktop scene while retaining its normal viewport and GUI ownership. */
            Result<void> ExecuteDesktopScene(const std::uint64_t frameNumber) {
                const auto &prepared = frameState_.preparedPasses;
                const auto passes = std::span{prepared.descriptors}.first(prepared.count);
#if defined(HORO_HAS_RENDER_VULKAN)
                if (const auto &canvas = frameState_.sceneCanvas; canvas && passes.size() == 2) {
                    auto &viewport = *p_->presentation.composition.desktopCanvasViewport;
                    const auto submit = [this, instance = canvas->instance, frameNumber](const auto &program, const std::uint32_t slot) {
                        return authorities_.ui.TakeSceneCanvasSubmission(instance, frameNumber, program, slot);
                    };
                    const auto executed =
                        viewport.ExecutePreparedCanvasFrame(*frameState_.frame, passes, canvas->transform, std::cref(submit));
                    if (executed.HasError())
                        return executed;
                    return authorities_.ui.SceneCanvasEncoded(canvas->instance, frameNumber, canvas->plane);
                }
#else
                static_cast<void>(frameNumber);
#endif
                return p_->presentation.viewportRenderer.ExecutePreparedFrame(*frameState_.frame, passes);
            }

            /** @brief Observes existing app-owned Scene/debt selection; never infers native readiness from a GUI projection. */
            [[nodiscard]] bool UsesXrPresentation() const noexcept {
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                const auto *xr = p_->presentation.composition.xrPlay.get();
                return xr && xr->PresentationState() != Application::Internal::OpenXRPlayPresentation::Inactive;
#else
                return false;
#endif
            }

            /** @brief Reads the app-owned Play publication without substituting a different coordinate frame. */
            [[nodiscard]] Application::Internal::EditorMountedWorldViewportView CurrentMountedViewport() const {
                return authorities_.mountedViewport ? authorities_.mountedViewport->Current()
                                                    : Application::Internal::EditorMountedWorldViewportView{};
            }

            /** @brief Revalidates the selected origin and Scene at the graph handoff and borrows its exact data. */
            [[nodiscard]] std::optional<Render::RenderSceneView> ReadViewportScene(
                const Application::Internal::EditorMountedWorldViewportView &world) const {
                if (world.owner.IsValid()) {
                    auto borrowed = world.packet->Scene();
                    return borrowed.HasValue() ? std::optional{borrowed.Value()} : std::nullopt;
                }
                const auto scene = viewportSceneState_->View();
                return Render::RenderSceneView{ToRenderCamera(scene.camera), scene.meshResources,        scene.instances, scene.lights,
                                               scene.lightSceneDomain,       scene.lightSnapshotRevision};
            }

            Result<void> PrepareViewportResources() {
                if (UsesXrPresentation())
                    return Result<void>::Success();
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                qualification_.RecordFrameWork(EditorSurfaceLifecycleQualification::FrameWork::ViewportResources);
#endif
                frameState_.preparedPasses.world = CurrentMountedViewport();
                const auto view = ReadViewportScene(frameState_.preparedPasses.world);
                if (!view)
                    return Result<void>::Success();
                auto prepared = p_->presentation.viewportRenderer.PrepareResources(p_->presentation.renderFrontend, *view);
                if (prepared.HasError())
                    return Result<void>::Failure(prepared.ErrorValue());
                frameState_.preparedPasses.viewportMeshResourceGeneration = viewportSceneState_->MeshResourceGeneration();
                if (prepared.Value().has_value()) {
                    p_->presentation.viewportTarget = *prepared.Value();
#if defined(HORO_HAS_RENDER_VULKAN)
                    if (p_->presentation.composition.sceneCanvasConsumer && !frameState_.preparedPasses.world.owner.IsValid()) {
                        const auto extent = p_->presentation.viewportRenderer.RequestedExtent();
                        if (extent.IsValid())
                            return authorities_.ui.UpdateCameraOutput({extent.width, extent.height});
                    }
#endif
                }
                return Result<void>::Success();
            }

            [[nodiscard]] bool CanSubmitViewportPass(const EditorViewportExtent extent) const noexcept {
                return extent.IsValid() && p_->presentation.viewportTarget.IsValid() && p_->presentation.viewportRenderer.IsReady();
            }

            Result<void> ResizeLegacyViewportTarget(const EditorViewportExtent extent) {
                if (p_->presentation.renderFrontend.Capabilities().supportsRenderTargetResources)
                    return Result<void>::Success();
                return p_->presentation.renderFrontend.ResizeOffscreenTarget(p_->presentation.viewportTarget,
                                                                             {extent.width, extent.height});
            }

            /** @brief Cancels only this prepared acquisition; the retained teardown owner keeps all native/queue debt. */
            Result<void> CancelPreparedXrFrame() {
                p_->presentation.viewportRenderer.FinishColorFrame(false);
                Result<void> canceled = Result<void>::Success();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                frameState_.xrFrameSealed = false;
                if (std::exchange(frameState_.xrFramePrepared, false))
                    canceled = p_->presentation.composition.xrPlay->FinishGui(false);
#endif
                frameState_.frame.reset();
                return canceled;
            }

            /** @brief Preserves the triggering error when runtime failure immediately enters Shutdown instead of EndFrame. */
            Result<void> FailRenderFrame(const Error &error) {
                const auto canceled = CancelPreparedXrFrame();
                return Result<void>::Failure(canceled.HasError() ? WithCause(error, canceled.ErrorValue()) : error);
            }

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            struct XrCanvasFrame final {
                Runtime::Ui::RuntimeUiInstanceId instance;
                Runtime::Ui::UiWorldCanvasProjection plane;
                Application::Internal::OpenXRPlayHost::WorldCanvasFrame canvas;
            };

            struct PendingXrCanvasReceipt final {
                std::uint64_t frameNumber;
                Runtime::Ui::RuntimeUiInstanceId instance;
                Application::Internal::RuntimeUiPaintHeadsetCanvasReceipt receipt;
            };

            /** @brief Applies the headset result to the exact submitted application-side UI receipt. */
            Result<void> ApplyXrCanvasCompletion(Application::Internal::OpenXRPlayHost &xr) {
                const auto completed = xr.TakeCanvasCompletion();
                if (!completed || !frameState_.xrCanvasReceipt)
                    return Result<void>::Success();
                auto &pending = *frameState_.xrCanvasReceipt;
                if (pending.frameNumber != completed->frameNumber)
                    return Result<void>::Failure(MakeError(Runtime::Ui::UiErrors::RevisionStale));
                const auto applied =
                    authorities_.ui.HeadsetCanvasPresented(pending.instance, std::move(pending.receipt), completed->presented);
                frameState_.xrCanvasReceipt.reset();
                return applied;
            }

            /** @brief Borrows the current authored world canvas before the OpenXR frame acquires its images. */
            Result<std::optional<XrCanvasFrame>> ReadXrCanvas(const Runtime::FrameContext &context) const {
                using Outcome = Result<std::optional<XrCanvasFrame>>;
                const auto &composition = p_->presentation.composition;
                const auto scene = composition.xrPlay->CanvasScene();
                if (!scene.IsValid() || !composition.sceneCanvasConsumer)
                    return Outcome::Success(std::nullopt);
                const auto source = authorities_.ui.ReadSceneCanvasFrame(context.frameNumber, scene, Runtime::Ui::UiRenderMode::WorldSpace);
                if (source.HasError())
                    return Outcome::Failure(source.ErrorValue());
                if (!source.Value())
                    return Outcome::Success(std::nullopt);
                const auto &canvas = *source.Value();
                PreparedSceneCanvas placement{.instance = canvas.instance};
                const auto placed = PlaceWorldCanvas(canvas, placement);
                if (placed.HasError())
                    return Outcome::Failure(placed.ErrorValue());
                if (!placed.Value())
                    return Outcome::Success(std::nullopt);
                return Outcome::Success(
                    XrCanvasFrame{canvas.instance,
                                  *placement.plane,
                                  { {*canvas.program, *canvas.prototype, canvas.textures, *canvas.kernel, *composition.sceneCanvasConsumer},
                                    *placement.transform }});
            }
#endif

            Result<void> ExecuteFrame(const Runtime::FrameContext &context) {
                const bool extracted = std::exchange(frameState_.extractedFrameReady, false);
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                std::optional<XrCanvasFrame> xrCanvas;
                if (UsesXrPresentation()) {
                    auto &xr = *p_->presentation.composition.xrPlay;
                    if (const auto applied = ApplyXrCanvasCompletion(xr); applied.HasError())
                        return applied;
                    if (xr.PresentationState() != Application::Internal::OpenXRPlayPresentation::FrameAdmitted)
                        return Result<void>::Success();  // Preparation/retirement/native Idle is never a desktop camera fallback.
                    if (extracted) {
                        auto current = ReadXrCanvas(context);
                        if (current.HasError())
                            return Result<void>::Failure(current.ErrorValue());
                        if (current.Value())
                            xrCanvas.emplace(*current.Value());
                    }
                    const auto prepared = xr.PrepareRenderFrame(context, xrCanvas ? &xrCanvas->canvas : nullptr);
                    if (prepared.HasError())
                        return Result<void>::Failure(prepared.ErrorValue());
                    if (const auto applied = ApplyXrCanvasCompletion(xr); applied.HasError())
                        return applied;
                    if (!prepared.Value())
                        return Result<void>::Success();
                    frameState_.xrFramePrepared = true;
                }
#endif
                if (!extracted)
                    return CancelPreparedXrFrame();  // Minimized/unavailable mirror still services native pacing with a zero-layer tail.
                auto begun = BeginRenderFrame(context);
                if (begun.HasError())
                    return FailRenderFrame(begun.ErrorValue());
                if (!begun.Value())
                    return CancelPreparedXrFrame();
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                qualification_.RecordFrameWork(EditorSurfaceLifecycleQualification::FrameWork::Execution);
#endif
                Result<void> scene = Result<void>::Success();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (frameState_.xrFramePrepared) {
                    if (frameState_.preparedPasses.count == 0 ||
                        !frameState_.preparedPasses.descriptors[frameState_.preparedPasses.count - 1].primaryOutput)
                        return FailRenderFrame(MakeEditorRendererError("editor.xr.output_unavailable",
                                                                       "The selected XR mirror has no admitted primary output."));
                    bool canvasTaken = false;
                    const auto takeSource = [this, &xrCanvas, &context, &canvasTaken](const Render::UiPaintProgram &program,
                                                                                      const std::uint32_t slot) {
                        auto submission = authorities_.ui.TakeSceneCanvasSubmission(xrCanvas->instance, context.frameNumber, program, slot);
                        canvasTaken = submission.HasValue();
                        return submission;
                    };
                    const Editor::EditorVulkanXrViewportAccess::CanvasSource source = std::cref(takeSource);
                    auto &xr = *p_->presentation.composition.xrPlay;
                    scene =
                        xr.ExecuteRenderFrame(*frameState_.frame,
                                              *frameState_.preparedPasses.descriptors[frameState_.preparedPasses.count - 1].primaryOutput,
                                              xrCanvas ? &source : nullptr);
                    if (scene.HasValue() && canvasTaken) {
                        auto receipt = authorities_.ui.DetachHeadsetCanvas(xrCanvas->instance, context.frameNumber, xrCanvas->plane);
                        if (receipt.HasError())
                            return FailRenderFrame(receipt.ErrorValue());
                        frameState_.xrCanvasReceipt.emplace(context.frameNumber, xrCanvas->instance, std::move(receipt).Value());
                    }
                } else
#endif
                {
                    DropRetiredMountedViewport();
                    scene = ExecuteDesktopScene(context.frameNumber);
                }
                if (scene.HasError())
                    return FailRenderFrame(scene.ErrorValue());
                const auto ui = authorities_.ui.ComposeUi(*frameState_.frame, context.frameNumber);
                return ui.HasError() ? FailRenderFrame(ui.ErrorValue()) : Result<void>::Success();
            }

            /** @brief Resolves the CPU draw identity against this exact acquired eye before the SAME GUI queue tail. */
            Result<void> ComposeGuiFrame() {
                auto texture = p_->presentation.viewportRenderer.TextureView();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (frameState_.xrFramePrepared) {
                    auto &xr = *p_->presentation.composition.xrPlay;
                    const auto allowed = xr.RevalidateRenderPresentation(pacing_.presentingFrameNumber);
                    if (allowed.HasError())
                        return FailRenderFrame(allowed.ErrorValue());
                    if (!allowed.Value()) {
                        frameState_.xrFramePrepared = false;
                        return CancelPreparedXrFrame();
                    }
                    texture = xr.MirrorView(pacing_.presentingFrameNumber);
                    if (!texture.IsValid() || !texture.sampledView.IsValid())
                        return FailRenderFrame(MakeEditorRendererError("editor.xr.mirror_unavailable",
                                                                       "The selected XR mirror acquisition is stale or unavailable."));
                }
#endif
                p_->presentation.guiRenderer.BindViewportTexture(texture);
                if (const auto gui =
                        frameState_.frame->ComposeGui(p_->presentation.guiRenderer, pacing_.hostCancellation.value_or(CancellationToken{}));
                    gui.HasError())
                    return FailRenderFrame(gui.ErrorValue());
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (std::exchange(frameState_.xrFramePrepared, false)) {
                    const auto accepted = p_->presentation.composition.xrPlay->FinishGui(true);
                    if (accepted.HasError())
                        return FailRenderFrame(accepted.ErrorValue());
                    frameState_.xrFrameSealed = true;
                }
#endif
                return Result<void>::Success();
            }

            /** @brief Observes the actual native present at its owner boundary, before host timing is committed. */
            Result<void> PresentNativeFrame(const Render::PresentationTimingRequest *timing) {
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                qualification_.RecordFrameWork(EditorSurfaceLifecycleQualification::FrameWork::Presentation);
#endif
                Result<void> result = frameState_.frame->Present(timing);
                const auto beforeColor = p_->presentation.viewportRenderer.ColorDiagnostics().acceptedSubmission;
                p_->presentation.viewportRenderer.FinishColorFrame(result.HasValue());
                if (p_->presentation.viewportRenderer.ColorDiagnostics().acceptedSubmission != beforeColor) {
                    colorAcceptedTime_ = colorCandidateTime_;
                    colorClockAccepted_ = true;
                }
                if (const auto uiReceipt = authorities_.ui.Presented(pacing_.presentingFrameNumber, result.HasValue());
                    uiReceipt.HasError())
                    return result.HasError() ? Result<void>::Failure(WithCause(uiReceipt.ErrorValue(), result.ErrorValue())) : uiReceipt;
                if (result.HasValue() && presentedFrames_ != (std::numeric_limits<std::uint64_t>::max)())
                    ++presentedFrames_;
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
                qualification_.RecordPresent(result.HasValue());
#endif
                return result;
            }

            Result<void> PresentFrame() {
                if (!frameState_.frame.has_value())
                    return Result<void>::Success();
                const auto surface = pacing_.surface->Snapshot();
                if (surface.HasError())
                    return Result<void>::Failure(surface.ErrorValue());
                const Render::PresentationTimingRequest timingRequest{surface.Value().surface, pacing_.presentingFrameNumber,
                                                                      pacing_.clock};
                const Duration start = pacing_.clock.MonotonicNow();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (std::exchange(frameState_.xrFrameSealed, false)) {
                    const auto allowed = p_->presentation.composition.xrPlay->RevalidateRenderPresentation(pacing_.presentingFrameNumber);
                    if (allowed.HasError())
                        return FailRenderFrame(allowed.ErrorValue());
                    if (!allowed.Value())
                        return CancelPreparedXrFrame();
                }
#endif
                Result<void> result = PresentNativeFrame(pacing_.nativeFeedbackSupported ? &timingRequest : nullptr);
                const Duration end = pacing_.clock.MonotonicNow();
                frameState_.frame.reset();
                std::optional<Render::NativePresentTiming> native;
                if (result.HasValue() && pacing_.nativeFeedbackSupported) {
                    auto timing = p_->presentation.renderFrontend.PollNativePresentTiming();
                    if (timing.HasError())
                        return Result<void>::Failure(timing.ErrorValue());
                    native = timing.Value();
                }
                if (auto recorded = pacing_.pacer.RecordPresent(pacing_.presentingFrameNumber, start, end, result.HasValue(), native,
                                                                pacing_.clock.MonotonicNow());
                    recorded.HasError())
                    return result.HasError() ? Result<void>::Failure(WithCause(recorded.ErrorValue(), result.ErrorValue())) : recorded;
                const auto statistics = pacing_.pacer.Statistics();
                if (statistics.HasError())
                    return Result<void>::Failure(statistics.ErrorValue());
                p_->telemetry.presentCallDuration.Set(static_cast<double>(statistics.Value().lastPresentCallDuration.ToNanoseconds()) /
                                                      1'000'000'000.0);
                p_->telemetry.pacingMissedDeadlines.Set(static_cast<double>(statistics.Value().missedDeadlines));
                return result;
            }

            RunEditorMainLoopParams *p_{};
            GuiScreenHost *screenHost_{};
            EditorViewportSceneState *viewportSceneState_{};
            EditorSettingsSnapshot *settingsSnapshot_{};
            std::uint64_t appliedKeymapRevision_{};
            Theme::LiveReload themeReload_;
            EditorWindowChrome windowChrome_;
            EditorGuiLiveReload &liveGui_;
            std::optional<EditorRendererRestartRequest> *rendererRestart_{};
            EditorRuntimeAuthorities authorities_;
#if defined(_WIN32)
            HoroQuest::PanelLink questPanels_;
#endif
            EditorPacingState pacing_;
            Gameplay::GameplayAssistSettingsAdapter gameplayAssistHints_;
            std::optional<EditorVisualPreferences> visualAccessibility_;
            float displayToWindowScale_{1.0F};
            std::unique_ptr<Application::Internal::EditorConsoleExecution> console_;
            std::unique_ptr<RuntimeConsoleView> consoleView_;
            std::string consoleActivationErrorCode_;
            bool surfaceClosed_{};
            std::uint64_t presentedFrames_{};
            bool colorExitReported_{};
            Duration colorAcceptedTime_{};
            Duration colorCandidateTime_{};
            bool colorClockAccepted_{};
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
            EditorSurfaceLifecycleQualification qualification_;
            bool qualificationPassed_{};
#endif
            EditorSurfaceRecovery surfaceRecovery_{EditorSurfaceRecovery::Defer};
            std::uint64_t windowDisplayRevision_{1};
            std::uint64_t fontDisplayRevision_{1};
            bool displayChangePending_{};

            /** @brief One frame's native admission, GUI extraction and prepared scope, retaining the original lifetime order. */
            struct FrameState final {
                bool nativePresentationPending{false};
                bool guiFrameStarted{};     /**< ImGui CPU frame requiring Render or EndFrame, independent of native scope. */
                bool xrFramePrepared{};     /**< Exact acquired-frame GUI notification debt; no separate native authority. */
                bool extractedFrameReady{}; /**< Completed extraction eligible for one native admission. */
                Input::FrameNumber inputFrameNumber{1};
                std::uint64_t inputGyroscopeRevision{};
                Input::InputContextToken focusedWidgetInputContext;
                EditorPreparedPasses preparedPasses;
#if defined(HORO_HAS_RENDER_VULKAN)
                std::optional<PreparedSceneCanvas> sceneCanvas;
#endif
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                bool xrFrameSealed{}; /**< The exact XR projection still needs its final publication fence. */
                std::optional<PendingXrCanvasReceipt> xrCanvasReceipt;
#endif
                std::optional<Render::RenderFrameScope> frame;
            };

            FrameState frameState_;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            EditorXrWorldUiPointer xrWorldUiPointer_;
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION)
            EditorXrSpeechPointing xrSpeechPointing_;
#endif
#endif
            bool nativeMenuInstalled_{false};
        };

        /** @brief Applies host admission before the runtime samples its independent simulation clock. */
        [[nodiscard]] Result<void> RunPacedEditorFrame(EditorRuntimeParticipant &participant, Runtime::RuntimeHost &runtime) {
            if (const Result<void> paced = participant.WaitForFrame(); paced.HasError())
                return paced;
            return runtime.RunFrame();
        }

        /** @brief Binds an authenticated installed-host update context before the settings view is created. */
        void ConfigureUpdateExperience(RunEditorMainLoopParams &p, EditorGuiContext &guiContext,
                                       std::optional<UpdateExperienceSession> &session) {
            if (!p.background.updates)
                return;
            session.emplace(p.background.jobs, p.background.updates->backend);
            if (const auto outcome = p.background.updates->verifiedOutcome; outcome) {
                const EditorUpdatePhase phase =
                    *outcome == EditorVerifiedUpdateOutcome::Active ? EditorUpdatePhase::Active : EditorUpdatePhase::RolledBack;
                static_cast<void>(session->ReportVerifiedHostOutcome(phase));
            }
            guiContext.updates = &*session;
        }

        /** @brief Requests only a staged helper handoff during an orderly editor exit. */
        void RequestUpdateActivationOnExit(std::optional<UpdateExperienceSession> &session, const bool closing,
                                           const bool restartingRenderer) {
            if (!session || !closing || restartingRenderer)
                return;
            const Result<bool> handoff = session->ActivateOnExit();
            if (handoff.HasError())
                LOG_ERROR("editor.update", "Install-on-exit handoff failed: %s", handoff.ErrorValue().message.c_str());
        }

        /** @brief Composes cached graph inspection at the application host boundary. */
        void RegisterInspectionWorkspacePanels(WorkspacePanelRegistry &registry, const Render::RenderFrontend &frontend,
                                               IWorkspaceMcpControls &mcpControls) {
            const std::array<GlobalDockPaneFactory, 1> graphInspectionPanes{[&frontend] {
                return MakeRenderGraphInspectionPane([&frontend] {
                    return frontend.GraphInspectionSnapshot();
                });
            }};
            RegisterDefaultWorkspacePanels(registry, graphInspectionPanes, &mcpControls);
        }

        /** @brief Shuts down the runtime and collects revoked UI owners before preserving the host's prior health. */
        bool CompleteEditorRuntimeShutdown(Runtime::RuntimeHost &runtime, const EditorRuntimeParticipant &participant, const bool healthy,
                                           const Application::Internal::RuntimeUiPaintPort &uiPort) {
            runtime.Shutdown();
            bool completed = participant.SurfaceClosed();
#if defined(HORO_EDITOR_SURFACE_QUALIFICATION)
            completed = completed && participant.QualificationPassed();
#endif
            if (const auto uiDrained = uiPort.CollectRetired(); uiDrained.HasError() || !uiDrained.Value()) {
                LOG_ERROR("editor.runtime", "Runtime UI retirement has not reached quiescence.");
                return false;
            }
            return healthy && completed;
        }

        /** @brief Creates one complete native workspace read pair at the application composition boundary. */
        Result<WorkspaceReadSources> CaptureNativeWorkspaceSources(const std::filesystem::path &root) {
            std::array<std::uint8_t, 16> bytes{};
            const auto entropy = Platform::CreateNativeSecureRandomSource();
            if (const auto generated = entropy->Fill(std::as_writable_bytes(std::span(bytes))); generated.HasError())
                return Result<WorkspaceReadSources>::Failure(generated.ErrorValue());
            const auto owner = Assets::AssetId::FromBytes(bytes);
            if (!owner.IsValid())
                return Result<WorkspaceReadSources>::Failure(MakeError(Platform::ProjectReadErrors::Invalid));
            auto registry = CreateNativeAssetRegistrySource(root, owner.ToString(), 1);
            if (registry.HasError())
                return Result<WorkspaceReadSources>::Failure(registry.ErrorValue());
            auto io = Platform::CreateNativeProjectIoOwners(root, owner.ToString(), 1, ".horo/xr-simulator/cache",
                                                            Application::Internal::SimulatorProjectArtifacts::PublicationDirectory);
            if (io.HasError())
                return Result<WorkspaceReadSources>::Failure(io.ErrorValue());
            auto artifacts = Application::Internal::SimulatorProjectArtifacts::Create(
                {.source = io.Value().source,
                 .publication = io.Value().publication,
                 .context = {.projectIdentity = owner.ToString(), .projectGeneration = 1},
                 .authorizedRoot = root});
            if (artifacts.HasError())
                return Result<WorkspaceReadSources>::Failure(artifacts.ErrorValue());
            return Result<WorkspaceReadSources>::Success(
                {owner, std::move(registry).Value(), io.Value().source, std::move(artifacts).Value()});
        }

        /** @brief Captures explicit cooked selection and Physics mode before constructing Scene owners. */
        [[nodiscard]] Result<Application::Internal::EditorProjectScenePolicy> CaptureEditorScenePolicy(
            const EditorGuiOptions &options, const Runtime::RuntimeDispatchSource &dispatch) {
            Application::Internal::EditorProjectScenePolicy scenePolicy{.physicsMode = options.physicsMode.value(),
                                                                        .prefabGranted = options.prefabGranted.value()};
            if (!options.cookedRoot.empty()) {
                auto target = Horo::AssetCookTargetId::Parse(options.cookTarget);
                if (target.HasError()) {
                    LOG_ERROR("editor.runtime", "Invalid explicit cook target: %s", target.ErrorValue().message.c_str());
                    return Result<Application::Internal::EditorProjectScenePolicy>::Failure(target.ErrorValue());
                }
                auto root = Application::Internal::ParseSceneHostAbsolutePath(options.cookedRoot);
                if (root.HasError()) {
                    LOG_ERROR("editor.runtime", "Invalid cook root: %s", root.ErrorValue().message.c_str());
                    return Result<Application::Internal::EditorProjectScenePolicy>::Failure(root.ErrorValue());
                }
                scenePolicy.cooked.emplace(std::move(root).Value(), std::move(target).Value());
                scenePolicy.animation = Application::Internal::
                    SceneAnimationHostSelection{dispatch, scenePolicy.cooked->target,
                                                std::make_shared<Application::Internal::AnimationRuntimeIdentitySource>(
                                                    Application::Internal::AnimationRuntimeIdentityRange{1, (std::numeric_limits<
                                                                                                                std::uint64_t>::max)()})};
            }
            return Result<Application::Internal::EditorProjectScenePolicy>::Success(std::move(scenePolicy));
        }

        /** @brief Parses an optional startup project path without granting implicit project scope. */
        [[nodiscard]] Result<std::filesystem::path> CaptureEditorPreviewRoot(const EditorGuiOptions &options) {
            std::filesystem::path previewProjectRoot;
            if (!options.projectRoot.empty()) {
                auto root = Application::Internal::ParseSceneHostAbsolutePath(options.projectRoot);
                if (root.HasError()) {
                    LOG_ERROR("editor.runtime", "Invalid project root: %s", root.ErrorValue().message.c_str());
                    return Result<std::filesystem::path>::Failure(root.ErrorValue());
                }
                previewProjectRoot = std::move(root).Value();
            }
            return Result<std::filesystem::path>::Success(std::move(previewProjectRoot));
        }

        /** @brief Runs paced frames and retains cancellation, fatal-shutdown and requested-frame completion semantics. */
        [[nodiscard]] bool RunEditorFrames(const EditorGuiOptions &options, EditorRuntimeParticipant &participant,
                                           Runtime::RuntimeHost &runtime, GuiScreenHost &screenHost) {
            bool healthy = true;
            bool completedFrame = false;
            while (!screenHost.IsApplicationCloseRequested() && (runtime.State() == Runtime::RuntimeLifecycleState::Running ||
                                                                 runtime.State() == Runtime::RuntimeLifecycleState::Suspended)) {
                participant.PumpXrSetupTest();
                if (const Result<void> frame = RunPacedEditorFrame(participant, runtime); frame.HasError()) {
                    if (frame.ErrorValue().code.Value() != "runtime.host.cancelled" &&
                        frame.ErrorValue().code.Value() != Render::FramePacingErrors::Cancelled.code.Value()) {
                        LOG_ERROR("editor.runtime", "Host frame failed: %s", frame.ErrorValue().message.c_str());
                        screenHost.RequestFatalShutdown();
                        healthy = false;
                    }
                    break;
                }
                completedFrame = participant.HasPresentedFrame();
            }
            return healthy && screenHost.IsApplicationCloseRequested() &&
                   ((!options.exitAfterFirstFrame && options.exitAfterFrames == 0) || completedFrame);
        }

        /** @brief Registers scene and UI source owners before any editor consumer starts; retains revoked UI storage through native drain.
         */
        Result<Application::Internal::RuntimeUiPaintPort> RegisterEditorRuntimeSources(
            Runtime::RuntimeHost &runtime, std::unique_ptr<Runtime::RuntimeLifecycleParticipant> scene,
            EditorPresentationPorts &presentation, Application::Internal::RuntimeUiPaintComposition ui) {
            using Preparation = Result<Application::Internal::RuntimeUiPaintPort>;
            if (const Result<void> addedScene = runtime.AddParticipant(std::move(scene)); addedScene.HasError()) {
                LOG_ERROR("editor.runtime", "Runtime scene service registration failed: %s", addedScene.ErrorValue().message.c_str());
                return Preparation::Failure(addedScene.ErrorValue());
            }
            const auto port = ui.port;
            // Presentation owns revoked UI storage until its same native completion generation has drained.
            presentation.uiRetirement = port;
            if (const auto registered = runtime.AddParticipant(std::move(ui.participant)); registered.HasError()) {
                LOG_ERROR("editor.runtime", "Runtime UI registration failed: %s", registered.ErrorValue().message.c_str());
                return Preparation::Failure(registered.ErrorValue());
            }
            return Preparation::Success(port);
        }

        /** @brief Admits the initial physical output before any project UI source can publish geometry. */
        bool InitializeRuntimeUiOutput(SDL_Window &window, const Application::Internal::RuntimeUiPaintPort &port) {
            int width{};
            int height{};
            if (!SDL_GetWindowSizeInPixels(&window, &width, &height))
                return false;
            if (width <= 0 || height <= 0)
                return true;
            const auto output = CaptureRuntimeUiOutput(window, {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)});
            return output.HasValue() && port.UpdateOutput(output.Value()).HasValue();
        }

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        /** @brief Composes selected XR Play from the same runtime scheduler and installed host before source registration. */
        bool ComposeSelectedEditorXrPlay(RunEditorMainLoopParams &p, const Runtime::RuntimeHost &runtime, const Duration fixedStep) {
            if (auto &xrComposition = p.presentation.composition; xrComposition.xrSession) {
                if (!p.background.xrHost || !p.background.xrHost->bindings || !xrComposition.xrViewport) {
                    LOG_ERROR("editor.xr", "Selected XR Play composition is missing its installed bindings or same Vulkan viewport");
                    return false;
                }
                const auto trackingRoot = SelectedXrTrackingRoot(p.options, *p.background.xrHost);
                if (trackingRoot.HasError()) {
                    LOG_ERROR("editor.xr", "%s", trackingRoot.ErrorValue().message.c_str());
                    return false;
                }
                auto composed = Application::Internal::OpenXRPlayHost::Create(
                    {*xrComposition.xrSession, p.inputRouter, *xrComposition.xrViewport, p.presentation.renderFrontend,
                     p.background.xrHost->bindings, runtime.DispatchSource(), fixedStep, trackingRoot.Value(), nullptr, p.telemetry.xr});
                if (composed.HasError()) {
                    LOG_ERROR("editor.xr", "Selected XR Play composition failed: %s", composed.ErrorValue().message.c_str());
                    return false;
                }
                xrComposition.xrPlay = std::move(composed).Value();
            }
            return true;
        }
#endif

        bool ComposeEditorSimulator(RunEditorMainLoopParams &p, const Runtime::RuntimeHost &runtime, const Duration fixedStep) {
            auto &composition = p.presentation.composition;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (composition.xrSession) {
                if (!p.options.xrSimulator)
                    return true;
                LOG_ERROR("editor.xr", "Simulator and native XR selection are mutually exclusive.");
                return false;
            }
#endif
            if (p.options.xrSimulator && (!p.options.xrTrackingRootValid || !p.options.xrTrackingRoot)) {
                LOG_ERROR("editor.xr", "Simulator requires an explicit --xr-tracking-root object in the selected project Scene.");
                return false;
            }
            auto created = Application::Internal::SimulatorPlayHost::Create(
                {p.inputRouter, runtime.DispatchSource(), fixedStep,
                 p.options.xrSimulator ? *p.options.xrTrackingRoot : Runtime::SceneObjectId{}, !p.options.xrSimulator});
            if (created.HasError()) {
                LOG_ERROR("editor.xr", "%s", created.ErrorValue().message.c_str());
                return false;
            }
            composition.simulator = std::move(created).Value();
            composition.simulatorModel = std::make_unique<XRSimulatorModel>(composition.simulator);
            if (!p.options.xrSimulator)
                composition.simulatorSelection.bind = [host = composition.simulator.get()](Runtime::SceneObjectId root) {
                    return host->BindTrackingRoot(root);
                };
            return true;
        }

        Result<std::unique_ptr<Runtime::RuntimeHost>> PrepareEditorRuntime(RunEditorMainLoopParams &p, Clock &clock,
                                                                           const Runtime::FrameSchedulerConfig &config) {
            auto created = Runtime::RuntimeHost::Create(clock, config);
            if (created.HasError())
                return created;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (!ComposeSelectedEditorXrPlay(p, *created.Value(), config.fixedStep))
                return Result<std::unique_ptr<Runtime::RuntimeHost>>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
#endif
            if (!ComposeEditorSimulator(p, *created.Value(), config.fixedStep))
                return Result<std::unique_ptr<Runtime::RuntimeHost>>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
            return created;
        }

        IEditorPlayXrHost *SelectedEditorPlayHost(const EditorRenderComposition &composition) noexcept {
            if (composition.simulator && !composition.simulatorSelection.bind)
                return composition.simulator.get();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            return composition.xrPlay.get();
#else
            return nullptr;
#endif
        }

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        Result<void> StageEditorPlayXrLocomotion(Application::Internal::OpenXRPlayHost &xr,
                                                 Application::Internal::ScenePhysicsHost &physics, const Runtime::RuntimeSceneView &scene,
                                                 const Runtime::FixedStepContext &step) {
            const auto *route = xr.AuthoredLocomotion();
            const auto actor = route ? scene.Find(Runtime::SceneObjectId{route->actor}) : std::nullopt;
            if (!actor) {
                xr.CancelAuthoredLocomotion();
                return Result<void>::Success();
            }

            auto borrowed = physics.Borrow();
            if (borrowed.HasError())
                return Result<void>::Failure(borrowed.ErrorValue());
            auto &scope = borrowed.Value();
            if (scope.physics.State() == Physics::PhysicsWorldState::ActiveNull) {
                xr.CancelAuthoredLocomotion();
                return Result<void>::Success();
            }
            const auto previous = scope.physics.PublishedTick().completedTick;
            if (previous == (std::numeric_limits<std::uint64_t>::max)())
                return Result<void>::Failure(MakeError(Physics::PhysicsErrors::GenerationExhausted));
            if (scope.character.PublishedTick().completedTick != previous)
                return Result<void>::Failure(MakeError(Physics::PhysicsErrors::InvalidState));

            const auto controller = physics.ResolveCharacterController(scene, *actor);
            if (controller.HasError())
                return Result<void>::Failure(controller.ErrorValue());

            struct SceneTeleportContext final {
                Application::Internal::ScenePhysicsHost &physics;
                Runtime::SceneRuntimeId scene;
                Character::CharacterControllerHandle controller;
                const Runtime::FixedStepContext &step;
            } context{physics, scene.RuntimeId(), controller.Value(), step};

            const Application::Internal::OpenXRPlayTeleportStep teleport{&context, [](void *opaque, const Math::Ray &ray) {
                const auto &state = *static_cast<const SceneTeleportContext *>(opaque);
                return state.physics.QueryTeleportTarget(state.scene, state.controller, ray);
            }, [](void *opaque, const Character::CharacterTeleportRequest &request, const CancellationToken &lifetime) {
                const auto &state = *static_cast<const SceneTeleportContext *>(opaque);
                return state.physics.QueueTeleport(state.scene, state.step, request, lifetime);
            }};
            const auto pose = scope.character.ControllerTransform(controller.Value());
            if (pose.HasError())
                return Result<void>::Failure(pose.ErrorValue());
            const Application::Internal::OpenXRPlayCharacterStep character{pose.Value(), previous + 1, &scope.character, [](void *owner) {
                return static_cast<Character::CharacterWorld *>(owner)->IssueCapability();
            }};
            return xr.TickAuthoredCharacter(scene.RuntimeId(), character, step, &teleport);
        }
#endif

        struct SimulatorInputOwnerScope final {
            Application::Internal::SimulatorPlayHost *host{};

            explicit SimulatorInputOwnerScope(Application::Internal::SimulatorPlayHost *value = nullptr) noexcept : host(value) {}

            SimulatorInputOwnerScope(const SimulatorInputOwnerScope &) = delete;
            SimulatorInputOwnerScope &operator=(const SimulatorInputOwnerScope &) = delete;

            ~SimulatorInputOwnerScope() {
                if (host)
                    host->ReleaseInputOwner();
            }
        };

        void RegisterEditorSimulator(GuiScreenHost &screen, EditorRenderComposition &composition) {
            if (!composition.simulator)
                return;
            if (composition.simulatorSelection.bind)
                screen.Services().Register<EditorSimulatorSelection>(composition.simulatorSelection);
            else
                screen.Services().Register<IEditorPlayXrHost>(*composition.simulator);
            screen.Services().Register<XRSimulatorModel>(*composition.simulatorModel);
        }

        /** @brief Keeps an optional fallback host and the selected package service in one startup lifetime. */
        struct EditorPackageComposition final {
            std::optional<Application::Internal::ApprovedGameplayPackageHost> approval;
            std::unique_ptr<Application::Internal::PackageProjectHost> owned;
            Application::Internal::PackageProjectHost *selected{};
        };

        /** @brief Selects the existing XR package owner or composes the fallback against the same borrowed startup services. */
        Result<EditorPackageComposition> PrepareEditorPackages(RunEditorMainLoopParams &p, NativeDurableFileSystem &durableFiles,
                                                               const SteadyClock &clock, const SystemWallClock &wallClock,
                                                               const Application::Internal::UnconfiguredPackageTrust &trust) {
            using Output = Result<EditorPackageComposition>;
            auto platform = Application::Internal::NativePackagePlatform();
            if (platform.HasError())
                return Output::Failure(platform.ErrorValue());
            EditorPackageComposition packages;
#if defined(HORO_HAS_OPENXR_HOST)
            if (p.background.xrHost && p.background.xrHost->packages)
                packages.selected = p.background.xrHost->packages.get();
#endif
            if (p.options.gameplayPackages && packages.selected)
                return Output::Failure(MakeError(Packages::PackageLifecycleErrors::InvalidLifecycle,
                                                 "Approved package modules are unavailable with the selected XR package owner."));
            if (!packages.selected) {
                const auto cache = ResolveEditorSettingsHomeDirectory() / ".cache" / "horo" / "packages";
                Application::Internal::PackageProjectPolicy
                    policy{.cacheRoot = cache,
                           .platform = std::move(platform).Value(),
                           .lifecycle = {.temporaryRoot = cache / "native",
                                         .profile = Extensions::ExtensionHostProfile::Interactive,
                                         .artifactGate = std::make_shared<Application::Internal::UnconfiguredPackageGate>()}};
                const Packages::IPackageExtensionTrust *execution = &trust;
                Packages::PackagePublisherVerificationService *publishers{};
                if (const auto &requested = p.options.gameplayPackages) {
                    auto project = CaptureEditorPreviewRoot(p.options);
                    if (project.HasError())
                        return Output::Failure(std::move(project).ErrorValue());
                    policy.projectRoot = std::move(project).Value();
                    auto approved =
                        Application::Internal::PrepareApprovedGameplayPackageHost(durableFiles, wallClock, std::move(policy), *requested);
                    if (approved.HasError())
                        return Output::Failure(std::move(approved).ErrorValue());
                    packages.approval.emplace(std::move(approved).Value());
                    execution = packages.approval->execution.get();
                    publishers = packages.approval->publishers.get();
                    policy = std::move(packages.approval->policy);
                }
                auto created = Application::Internal::PackageProjectHost::Create({p.background.jobs,
                                                                                  durableFiles,
                                                                                  clock,
                                                                                  wallClock,
                                                                                  *execution,
                                                                                  {Platform::CreateNativeProjectReadFiles,
                                                                                   Application::CreateProjectAssetRegistrySource}},
                                                                                 std::move(policy), Duration::FromMilliseconds(1'000),
                                                                                 nullptr, publishers);
                if (created.HasError())
                    return Output::Failure(created.ErrorValue());
                packages.owned = std::move(created).Value();
                packages.selected = packages.owned.get();
            }
            return Output::Success(std::move(packages));
        }

        /** @brief Pins the refreshed inventory before the marketplace that borrows it; failed refresh disables both GUI capabilities. */
        class EditorExtensionSources final {
        public:
            explicit EditorExtensionSources(JobSystem &jobs)
                : available_(Refresh(inventory_)),
                  marketplace_(jobs, inventory_, Extensions::ExtensionMarketplaceService::DefaultRegistryUrl()) {}

            EditorExtensionSources(const EditorExtensionSources &) = delete;
            EditorExtensionSources &operator=(const EditorExtensionSources &) = delete;
            EditorExtensionSources(EditorExtensionSources &&) = delete;
            EditorExtensionSources &operator=(EditorExtensionSources &&) = delete;

            Extensions::ExtensionInventory *Inventory() noexcept {
                return available_ ? &inventory_ : nullptr;
            }

            Extensions::ExtensionMarketplaceService *Marketplace() noexcept {
                return available_ ? &marketplace_ : nullptr;
            }

        private:
            /** @brief Preserves the original nonfatal inventory error while preventing partially available GUI services. */
            static bool Refresh(Extensions::ExtensionInventory &inventory) {
                if (const auto refreshed = inventory.Refresh(); refreshed.HasError()) {
                    LOG_ERROR("editor.extensions", "Unable to refresh extension inventory: %s", refreshed.ErrorValue().message.c_str());
                    return false;
                }
                return true;
            }

            Extensions::ExtensionInventory inventory_;
            const bool available_;
            Extensions::ExtensionMarketplaceService marketplace_;
        };

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        /** @brief Releases the selected XR input owner only after the screen and RuntimeHost lifetimes end. */
        struct XrInputOwnerScope final {
            explicit XrInputOwnerScope(Application::Internal::OpenXRPlayHost *owner) noexcept : host(owner) {}

            XrInputOwnerScope(const XrInputOwnerScope &) = delete;
            XrInputOwnerScope &operator=(const XrInputOwnerScope &) = delete;

            Application::Internal::OpenXRPlayHost *host;

            ~XrInputOwnerScope() {
                if (host)
                    host->ReleaseInputOwner();
            }
        };

        /** @brief Publishes only the explicitly composed XR Play capability to the entered screen's services. */
        void RegisterEditorXrPlayServices(GuiScreenHost &screens, Application::Internal::OpenXRPlayHost *host) {
            if (host) {
                screens.Services().Register<IEditorPlayXrHost>(*host);
                screens.Services().Register<IEditorXrSetup>(*host);
            }
        }
#endif

        /** @brief Keeps the canonical paint participant and its shared project source factory in one preparation result. */
        struct PreparedEditorUi final {
            Application::Internal::RuntimeUiPaintComposition paint;
            std::shared_ptr<Application::Internal::RuntimeUiPaintProjectSources> sources;
        };

        /** @brief Prepares the explicit UI producer, allocator and initial physical output before Scene factories borrow them. */
        std::optional<PreparedEditorUi> PrepareEditorUi(RunEditorMainLoopParams &p, const Runtime::RuntimeDispatchSource &dispatch) {
            auto uiComposition =
                Application::Internal::RuntimeUiPaintHost::Compose(p.presentation.renderFrontend, dispatch,
                                                                   {.ownership = Runtime::Ui::UiOwnershipGeneration::Create(1).Value(),
                                                                    .maximumInstances = 8,
                                                                    .maximumRetiredInstances = 8,
                                                                    .maximumPreparedTransitions = 2});
            if (uiComposition.HasError())
                return std::nullopt;
            std::optional<EditorVisualPreferences> initialAccessibility;
            if (auto updated =
                    RefreshRuntimeVisualAccessibility(p.configuration.Snapshot(), uiComposition.Value().port, initialAccessibility);
                updated.HasError())
                return std::nullopt;
            auto allocator = Runtime::Ui::UiElementSlotAllocator::Create(Runtime::Ui::UiOwnershipGeneration::Create(1).Value());
            if (allocator.HasError())
                return std::nullopt;
            Application::Internal::RuntimeUiPaintProjectPolicy uiPolicy;
#if defined(HORO_HAS_RENDER_VULKAN)
            const auto *viewport = p.presentation.composition.desktopCanvasViewport;
            const bool supportsDesktopCanvas = viewport && viewport->SupportsViewportCanvas();
            bool supportsSceneCanvas = supportsDesktopCanvas;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            supportsSceneCanvas = supportsSceneCanvas || (p.presentation.composition.xrPlay &&
                                                          p.presentation.renderFrontend.Capabilities().supportsMaterialRasterGraph);
#endif
            if (supportsSceneCanvas) {
                auto consumer = LoadPackagedVulkanWorldCanvasShader(EditorAssetRoot());
                if (consumer.HasValue()) {
                    p.presentation.composition.sceneCanvasConsumer.emplace(std::move(consumer).Value());
                    uiPolicy.vulkanSceneCanvasAssets = EditorAssetRoot();
                    uiPolicy.enableVulkanCameraCanvas = supportsDesktopCanvas;
                }
            }
#endif
            if (p.presentation.renderFrontend.Capabilities().backend == Render::RenderBackendId{"metal"})
                uiPolicy.source =
                    Application::Internal::RuntimeUiPaintPackagedAssets{EditorAssetRoot(), Render::ShaderTargetBackend::Metal};
            if (p.operationServices.uiPaintTarget)
                uiPolicy.source = Application::Internal::RuntimeUiPaintProjectCompiler{p.background.jobs, p.operationServices.shaderBuild,
                                                                                       AssetPath("shaders/runtime/ui_paint.hlsl"),
                                                                                       *p.operationServices.uiPaintTarget};
            if (!InitializeRuntimeUiOutput(*p.presentation.window, uiComposition.Value().port))
                return std::nullopt;
            auto projectUi =
                Application::Internal::RuntimeUiPaintProjectSources::Create(uiComposition.Value().port,
                                                                            std::make_shared<Runtime::Ui::UiElementSlotAllocator>(
                                                                                std::move(allocator).Value()),
                                                                            std::move(uiPolicy));
            if (projectUi.HasError())
                return std::nullopt;
            return PreparedEditorUi{std::move(uiComposition).Value(), std::move(projectUi).Value()};
        }

        /** @brief Owns captured Scene policy and preview authorities until screens and the RuntimeHost have been destroyed. */
        struct PreparedEditorScenes final {
            Application::Internal::EditorProjectScenePolicy policy;
            std::optional<Application::WorldBakeDependencySource> worldBakeDependencies;
            std::filesystem::path projectRoot;
            Application::Internal::EditorProjectPreviewScene preview;

            /** @brief Registers the explicitly captured cook authority without transferring its lifetime to the screen. */
            void RegisterWorldBakeDependencies(GuiScreenHost &screens) const {
                if (worldBakeDependencies)
                    screens.Services().RegisterConst<Application::WorldBakeDependencySource>(*worldBakeDependencies);
            }

            /** @brief Projects the actual preview backend into the canonical collision activation evidence. */
            CollisionActivationEvidence CollisionEvidence() const {
                CollisionActivationEvidence evidence{.revision = 1};
                if (preview.physicsMode == Physics::PhysicsRuntimeMode::Null)
                    evidence.state = CollisionActivationState::NoPhysics;
                return evidence;
            }
        };

        /** @brief Captures one shared Animation issuer and UI namespace for the preview, Play and prefab factories. */
        std::optional<PreparedEditorScenes> PrepareEditorScenes(
            RunEditorMainLoopParams &p, const Runtime::RuntimeDispatchSource &dispatch,
            std::shared_ptr<Application::Internal::RuntimeUiPaintProjectSources> uiSources) {
            auto capturedPolicy = CaptureEditorScenePolicy(p.options, dispatch);
            if (capturedPolicy.HasError())
                return std::nullopt;
            auto scenePolicy = std::move(capturedPolicy).Value();
            scenePolicy.prefabMetrics = p.telemetry.prefab;
            scenePolicy.uiSources = std::move(uiSources);
            scenePolicy.aiSettings.missingController = AI::AiMissingControllerPolicy::PreserveInactive;
            std::optional<Application::WorldBakeDependencySource> worldBakeDependencies;
            if (scenePolicy.cooked)
                worldBakeDependencies.emplace(scenePolicy.cooked->targetRoot, scenePolicy.cooked->target,
                                              std::make_shared<NativeDurableFileSystem>());
            auto capturedRoot = CaptureEditorPreviewRoot(p.options);
            if (capturedRoot.HasError())
                return std::nullopt;
            auto previewProjectRoot = std::move(capturedRoot).Value();
            auto preparedPreview = Application::Internal::PrepareEditorProjectPreview(previewProjectRoot, p.background.jobs, scenePolicy);
            if (preparedPreview.HasError()) {
                LOG_ERROR("editor.runtime", "Scene project capture rejected: %s", preparedPreview.ErrorValue().message.c_str());
                return std::nullopt;
            }
            // RuntimeHost receives the sole preview service; captured assets/native authorities
            // remain alive here through RuntimeHost and screen teardown. Play owns distinct services.
            auto preview = std::move(preparedPreview).Value();
            return PreparedEditorScenes{std::move(scenePolicy), std::move(worldBakeDependencies), std::move(previewProjectRoot),
                                        std::move(preview)};
        }

        /** @brief Borrows the screen's longer-lived services while owning the shorter-lived runtime execution and shutdown scope. */
        struct EditorRuntimeSession final {
            RunEditorMainLoopParams &p;
            GuiScreenHost &screenHost;
            EditorViewportSceneState &viewportSceneState;
            EditorSettingsSnapshot &settingsSnapshot;
            EditorGuiLiveReload &liveGui;
            Clock &clock;
            Application::Internal::PackageProjectHost *packages;
            EditorNavigationBakeHost &navigationBakes;
            std::optional<UpdateExperienceSession> &updateSession;
            std::shared_ptr<const Application::INetworkDebuggerQuery> network;
            std::shared_ptr<Application::Internal::EditorMountedWorldViewport> mountedViewport;
            const std::function<void()> &pollWorkspaceClients;
            EditorXrAgentPointing *agentPointing{};

            /** @brief Transfers the sole Scene/UI participants into the RuntimeHost and retains every borrowed authority through shutdown.
             */
            std::optional<EditorRendererRestartRequest> Run(std::unique_ptr<Runtime::RuntimeHost> preparedRuntime,
                                                            std::unique_ptr<Runtime::RuntimeSceneService> runtimeScene,
                                                            Application::Internal::RuntimeUiPaintComposition ui) {
                std::optional<EditorRendererRestartRequest> rendererRestart;
                // Runtime participants borrow rendererRestart; destroy them before this callback storage.
                auto runtime = std::move(preparedRuntime);
                // The host owns the registered Scene participant throughout every owner cutoff; commands retain only weak views.
                auto *sceneInspection = runtimeScene.get();
                auto runtimeSources = RegisterEditorRuntimeSources(*runtime, std::move(runtimeScene), p.presentation, std::move(ui));
                if (runtimeSources.HasError()) {
                    screenHost.RequestFatalShutdown();
                    screenHost.Shutdown();
                    return std::nullopt;
                }
                if (const auto started = screenHost.Start(std::move(p.initialRoute)); started.HasError()) {
                    LOG_ERROR("editor.screens", "Initial screen startup failed: %s", started.ErrorValue().message.c_str());
                    screenHost.RequestFatalShutdown();
                    screenHost.Shutdown();
                    return std::nullopt;
                }
                auto participant =
                    std::make_unique<EditorRuntimeParticipant>(p, screenHost, viewportSceneState, settingsSnapshot, liveGui,
                                                               rendererRestart, clock,
                                                               EditorRuntimeAuthorities{nullptr, packages, &navigationBakes,
                                                                                        runtimeSources.Value(), sceneInspection, network,
                                                                                        mountedViewport, pollWorkspaceClients,
                                                                                        agentPointing});
                participant->BindHost(*runtime);
                EditorRuntimeParticipant *pacingParticipant = participant.get();
                Result<void> startup = runtime->AddParticipant(std::move(participant));
                if (startup.HasValue()) {
                    startup = runtime->Startup();
                }
                if (startup.HasError()) {
                    LOG_ERROR("editor.runtime", "Runtime host startup failed [%s]: %s", startup.ErrorValue().code.Value().c_str(),
                              startup.ErrorValue().message.c_str());
                    screenHost.RequestFatalShutdown();
                    runtime->Shutdown();
                    return std::nullopt;
                }

                const bool healthy = RunEditorFrames(p.options, *pacingParticipant, *runtime, screenHost);
                p.healthy = CompleteEditorRuntimeShutdown(*runtime, *pacingParticipant, healthy, runtimeSources.Value());
                RequestUpdateActivationOnExit(updateSession, screenHost.IsApplicationCloseRequested(), rendererRestart.has_value());
                return rendererRestart;
            }
        };

#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION) && defined(HORO_HAS_OPENXR_VULKAN_HOST)
        /** @brief Gives XR a read-only clock while the borrowed listening owner is alive. */
        class XrSpeechClockScope final {
        public:
            XrSpeechClockScope(Application::Internal::OpenXRPlayHost *xr, const EditorMicrophoneSpeechSession &speech) noexcept : xr_(xr) {
                if (xr_)
                    xr_->SetCaptureClock({&speech, &Read});
            }

            ~XrSpeechClockScope() {
                if (xr_)
                    xr_->SetCaptureClock({});
            }

            XrSpeechClockScope(const XrSpeechClockScope &) = delete;
            XrSpeechClockScope &operator=(const XrSpeechClockScope &) = delete;

        private:
            /** @brief Converts the Audio owner's clock reading to the XR application's borrowed port type. */
            static std::optional<Application::Internal::OpenXRInputCaptureStamp> Read(const void *owner) noexcept {
                const auto &speech = *static_cast<const EditorMicrophoneSpeechSession *>(owner);
                if (const auto sample = speech.ReadCaptureClock())
                    return Application::Internal::OpenXRInputCaptureStamp{sample->timestamp.clockDomain, sample->timestamp.nanoseconds,
                                                                          sample->generation};
                return std::nullopt;
            }

            Application::Internal::OpenXRPlayHost *xr_;
        };
#endif

        /** @brief Runs the actual editor startup and reports failures to the process boundary. */
        std::optional<EditorRendererRestartRequest> RunEditorMainLoop(RunEditorMainLoopParams &p) {
            EditorGuiLiveReload liveGui;
            ThemeContext themeContext{p.fonts, liveGui.Registry()};
            EditorSettingsSnapshot settingsSnapshot = p.settings.Snapshot();
            EditorGuiContext guiContext{p.engineEvents, p.editorEvents, p.localization, themeContext, settingsSnapshot};
            guiContext.inputRouter = &p.inputRouter;
#if defined(_WIN32)
            guiContext.caption = &p.caption;
#endif
            std::optional<UpdateExperienceSession> updateSession;
            ConfigureUpdateExperience(p, guiContext, updateSession);

            // Borrowed screen services must outlive the host that invokes screen OnLeave().
            EditorViewportSceneState viewportSceneState;
            NativeDurableFileSystem durableFiles;
            NativeExternalProcessRunner externalProcesses;
            Application::GameplayBuildService gameplayBuildService{externalProcesses, p.background.jobs, durableFiles,
                                                                   &p.operationServices.buildOutputStore,
                                                                   &p.operationServices.operationStore};
            Application::GameplayBuildEnvironment gameplayBuildEnvironment{
                .gameplaySdkPackage = HORO_GAMEPLAY_SDK_PACKAGE_DIR,
                .cmakeExecutable = HORO_GAMEPLAY_CMAKE_EXECUTABLE,
                .cxxCompiler = std::filesystem::path{HORO_GAMEPLAY_CXX_COMPILER},
            };
            Application::GameplayTestService gameplayTestService{externalProcesses, p.background.jobs, durableFiles,
                                                                 p.operationServices.operationStore, p.operationServices.buildOutputStore};
            Application::GameplayTestEnvironment gameplayTestEnvironment{HORO_GAMEPLAY_CTEST_EXECUTABLE,
                                                                         gameplayBuildEnvironment.configuration};
            SystemWallClock wallClock;
            SteadyClock packageClock;
            Application::Internal::UnconfiguredPackageTrust packageTrust;
            auto preparedPackages = PrepareEditorPackages(p, durableFiles, packageClock, wallClock, packageTrust);
            if (preparedPackages.HasError()) {
                LOG_ERROR("editor.packages", "%s: %s", preparedPackages.ErrorValue().code.Value().c_str(),
                          preparedPackages.ErrorValue().message.c_str());
                p.healthy = false;
                return std::nullopt;
            }
            auto packageComposition = std::move(preparedPackages).Value();
            auto *packages = packageComposition.selected;
            ProjectMutationCoordinator mutationCoordinator{durableFiles};
            ProjectMigrationTransactionService migrationTransactions{durableFiles,
                                                                     wallClock,
                                                                     mutationCoordinator,
                                                                     p.background.jobs,
                                                                     {},
                                                                     {.random = Platform::CreateNativeSecureRandomSource()}};
            ProjectOpenPreflightService projectOpenPreflight{migrationTransactions};
            RecentProjectInspectionService recentProjectInspection{p.background.jobs, projectOpenPreflight};
            const WorkspaceReadSourceFactory workspaceReadSources{CaptureNativeWorkspaceSources};
            SteadyClock clock;
            const Runtime::FrameSchedulerConfig schedulerConfig{};
            auto createdRuntime = PrepareEditorRuntime(p, clock, schedulerConfig);
            if (createdRuntime.HasError()) {
                LOG_ERROR("editor.runtime", "Runtime host creation failed: %s", createdRuntime.ErrorValue().message.c_str());
                return std::nullopt;
            }
            const auto &xrComposition = p.presentation.composition;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            XrInputOwnerScope xrInputOwner{xrComposition.xrPlay.get()};
#endif
            SimulatorInputOwnerScope simulatorInputOwner{xrComposition.simulator.get()};
            auto preparedUi = PrepareEditorUi(p, createdRuntime.Value()->DispatchSource());
            if (!preparedUi)
                return std::nullopt;
            auto preparedScenes = PrepareEditorScenes(p, createdRuntime.Value()->DispatchSource(), std::move(preparedUi->sources));
            if (!preparedScenes)
                return std::nullopt;
            const auto &scenePolicy = preparedScenes->policy;
            const auto &previewProjectRoot = preparedScenes->projectRoot;
            auto &preview = preparedScenes->preview;
            auto runtimeScene = std::move(preview.scenes);
            Runtime::RuntimeSceneService *runtimeSceneService = runtimeScene.get();
            auto playPolicy = scenePolicy;
            playPolicy.playNavigationScene = p.options.playNavigationScene;
            std::shared_ptr<Application::Internal::EditorMountedWorldViewport> mountedViewport;
            if (p.options.playWorld) {
                playPolicy.world.emplace(Application::Internal::EditorPlayWorldSelection{previewProjectRoot, *p.options.playWorld});
                playPolicy.world->dispatch = createdRuntime.Value()->DispatchSource();
                playPolicy.world->committed.liveCell = p.options.playWorldLiveCell;
                if (p.options.playWorldCell) {
                    mountedViewport = std::make_shared<Application::Internal::EditorMountedWorldViewport>();
                    playPolicy.world->committed.initialCell = p.options.playWorldCell;
                    playPolicy.world->viewport.emplace(
                        Application::Internal::EditorMountedWorldViewportSelection{p.options.playWorldCamera, p.options.playWorldMeshes,
                                                                                   mountedViewport,
                                                                                   [&frontend = p.presentation.renderFrontend] {
                        return frontend.CreateRenderViewIdentity();
                    }});
                }
            }
            playPolicy.aiSettings.missingController = AI::AiMissingControllerPolicy::Reject;
            if (p.options.playDecisionScene)
                playPolicy.decisions.emplace(
                    Application::Internal::EditorPlayDecisionSelection{previewProjectRoot, *p.options.playDecisionScene,
                                                                       p.options.playDecisionBindings, p.options.playInspectionKeys,
                                                                       p.options.playPerceptionPolicy, schedulerConfig.fixedStep,
                                                                       p.options.playDecisionDebug});
            std::optional<Application::Internal::EditorPlaySaveSupplement> playSaveSupplement;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (auto *xr = p.presentation.composition.xrSession) {
                playSaveSupplement.emplace(xr->SpatialAnchorSaveDescriptor(), [xr](auto world, auto &entropy, const auto &operation) {
                    return xr->PrepareSpatialAnchorCapture(world, entropy, operation);
                }, [xr](auto world, auto record) -> Result<Application::Internal::EditorPlaySupplementRestore> {
                    auto staged = xr->StageSpatialAnchorRestore(world, record);
                    if (staged.HasError())
                        return Result<Application::Internal::EditorPlaySupplementRestore>::Failure(staged.ErrorValue());
                    auto receipt = std::move(staged).Value();
                    return Result<Application::Internal::EditorPlaySupplementRestore>::Success(
                        {std::move(receipt.participant), receipt.check});
                }, [xr] {
                    xr->RelocalizeRestoredAnchor();
                }, [xr](const auto &operation) {
                    return xr->SettleSpatialAnchorCapture(operation);
                });
            }
#endif
            Application::Internal::ConfigureEditorPlaySavePolicy(playPolicy, p.background.jobs, p.operationServices.operationStore, clock,
                                                                 wallClock, std::move(playSaveSupplement));
            playPolicy.xrHost = SelectedEditorPlayHost(p.presentation.composition);
            if (xrComposition.simulatorSelection.bind)
                playPolicy.simulatorSelection = &xrComposition.simulatorSelection;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (auto *xr = p.presentation.composition.xrPlay.get(); xr && playPolicy.xrHost == xr && xr->AuthoredLocomotion()) {
                playPolicy.xrLocomotion = [xr](Application::Internal::ScenePhysicsHost &physics, const Runtime::RuntimeSceneView &scene,
                                               const Runtime::FixedStepContext &step) {
                    return StageEditorPlayXrLocomotion(*xr, physics, scene, step);
                };
                playPolicy.commitXrLocomotion = [xr](Application::Internal::ScenePhysicsHost &physics,
                                                     const Runtime::FixedStepContext &step) noexcept {
                    auto borrowed = physics.Borrow();
                    if (borrowed.HasError())
                        return;
                    const auto &scope = borrowed.Value();
                    if (const auto controller = xr->AwaitedCharacterPublication(scope.scene, step)) {
                        if (const auto pose = scope.character.ControllerTransform(*controller); pose.HasValue())
                            xr->CommitAuthoredCharacter(scope.scene, pose.Value(), step);
                    }
                };
                playPolicy.cancelXrLocomotion = [xr]() noexcept {
                    xr->CancelAuthoredLocomotion();
                };
            }
#endif
            const auto playCaptionTimeline = std::make_shared<Runtime::Ui::CaptionTimeline>();
            const EditorPlayCaptionPreview playCaptionPreview{*playCaptionTimeline, p.configuration, p.localization};
            guiContext.playCaptions = &playCaptionPreview;
            playPolicy.authoredNpcDialogue =
                Application::Internal::EditorPlayAuthoredNpcDialogue{Gameplay::GameplayActionId{kGameplayInteractAction},
                                                                     playCaptionTimeline};
            auto playSceneFactory = Application::Internal::MakeEditorProjectSceneFactory(p.background.jobs, std::move(playPolicy));
            auto prefabStageFactory = Application::Internal::MakeEditorProjectPrefabStageFactory(p.background.jobs, scenePolicy);
            // Null is explicit; canonical activation needs an exact owner receipt.
            auto collisionActivation = preparedScenes->CollisionEvidence();
            const EditorPreviewCollisionReceiptSource previewCollisionReceipt{[&preview]() noexcept {
                return preview.owners->CollisionReceipt();
            }};
            EditorAudioPreviewHost audioPreview{MakeSdl3AudioPreviewOutput};
            Assets::AssetRegistry assetRegistry;
            EditorImmersiveListening *listening{};
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION)
            EditorMicrophonePermission microphonePermission{mutationCoordinator, durableFiles, assetRegistry};
            guiContext.microphonePermission = &microphonePermission;
            guiContext.microphoneRecorder = &microphonePermission;
            guiContext.microphoneMonitor = &microphonePermission.MonitorControls();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            EditorMicrophoneSpeechSession immersiveSpeech{microphonePermission};
            const XrSpeechClockScope immersiveSpeechClock{xrComposition.xrPlay.get(), immersiveSpeech};
            std::optional<EditorImmersiveListening> localListening;
            if (xrComposition.xrPlay && p.options.xrInputPlayer)
                listening =
                    &localListening.emplace(microphonePermission, immersiveSpeech, *xrComposition.xrPlay, p.options.xrInputPlayer->player);
#endif
#endif
            CollisionInventoryEvidence collisionInventory;
            AssetRegistryProjectOpenContributor assetRegistryContributor{assetRegistry, collisionInventory};
            SceneScopeProjectOpenContributor sceneScopeContributor{previewProjectRoot, preview.physicsMode};
            std::array<IProjectOpenDerivedStateContributor *, 2> projectOpenContributors{&sceneScopeContributor, &assetRegistryContributor};
            ProjectOpenService projectOpenService{p.background.jobs,
                                                  durableFiles,
                                                  projectOpenPreflight,
                                                  mutationCoordinator,
                                                  migrationTransactions,
                                                  p.rendererAvailability,
                                                  projectOpenContributors,
                                                  {.profile = PlatformServices::PlatformServicesHostProfile::InteractiveDevelopment}};
            ScreenRegistry screenRegistry;
            RegisterWelcomeScreen(screenRegistry);
            RegisterProjectCreationScreen(screenRegistry);
            RegisterProjectLoadingScreen(screenRegistry);
            const PackageWorkspaceAccess packageWorkspace{.acquire = [&packages](const std::filesystem::path &root) {
                using Access = Result<std::shared_ptr<Application::IPackageOperationAccess>>;
                auto service = packages->Acquire(root);
                if (service.HasError())
                    return Access::Failure(std::move(service).ErrorValue());
                return Access::Success(std::move(service).Value());
            }, .pump = [&packages](const std::filesystem::path &root, Packages::PackageActivationBoundary boundary) {
                return packages->PumpProject(root, boundary);
            }, .retire = [&packages](const std::filesystem::path &root) {
                return packages->Retire(root);
            }, .activationTrustRequired = [&packages](const std::filesystem::path &root) {
                return packages->ActivationTrustRequired(root);
            }, .decisionCatalog = [&packages](const std::filesystem::path &root) -> std::optional<PackageWorkspaceDecisionCatalog> {
                if (const auto stamp = packages->DecisionCatalog(root))
                    return PackageWorkspaceDecisionCatalog{stamp->project, stamp->activation};
                return std::nullopt;
            }, .acquireDecisionNodes = [&packages](const std::filesystem::path &root, const PackageWorkspaceDecisionCatalog &stamp) {
                return packages->AcquireDecisionNodes(root, {stamp.project, stamp.activation});
            }, .gameplayModuleOwner = packages->HasGameplayModuleOwner(), .importerModuleOwner = packages->HasImporterModuleOwner()};
            const GuiScreenHostImporterComposer composeImporters =
                [&packages](const std::filesystem::path &root, std::shared_ptr<const Assets::AssetImporterCatalogSnapshot> host) {
                return packages->ComposeImporters(root, std::move(host));
            };
            RegisterEditorWorkspaceScreen(screenRegistry, packageWorkspace);
            EditorNavigationBakeHost navigationBakes{p.operationServices.operationStore};
            const auto navigationBakeAccess = navigationBakes.Access();
            const NavigationViewportAccess navigationOverlayAccess{.prepare = navigationBakeAccess.prepare,
                                                                   .query = navigationBakeAccess.overlays};
            EditorMcpWorkspaceHost workspaceCommands{Platform::CreateNativeSecureRandomSource()};
            EditorXrAgentPointing *agentPointing{};
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            std::optional<EditorXrAgentPointing> localPointing;
            if (p.options.localAgent && xrComposition.xrPlay && p.options.xrInputPlayer)
                agentPointing = &localPointing.emplace(*xrComposition.xrPlay, p.options.xrInputPlayer->player);
#endif
            WorkspacePanelRegistry workspacePanelRegistry;
            const auto commandPanel = MakeEditorMcpCommandPanel(workspaceCommands);
            workspacePanelRegistry.RegisterPanel(commandPanel);
            RegisterInspectionWorkspacePanels(workspacePanelRegistry, p.presentation.renderFrontend, workspaceCommands);
            RegisterNavigationWorkspacePanel(workspacePanelRegistry, navigationBakeAccess, p.modalHost);
            auto localAgent = EditorLocalAgentPanelHost{};
            if (p.options.localAgent) {
                auto backend = p.options.aiProviders.policy == EditorModelProviderPolicy::AllowCloud
                                   ? Platform::CreateNativeCredentialBackend()
                                   : nullptr;
                std::shared_ptr<EditorCloudModelProfileStore> profiles;
                if (backend) {
                    auto credentials = std::make_shared<Security::PersistentCredentialStore>(std::move(backend),
                                                                                             Platform::CreateNativeSecureRandomSource());
                    profiles =
                        std::make_shared<EditorCloudModelProfileStore>(ResolveEditorSettingsPath().parent_path() / "cloud_model.profile",
                                                                       std::move(credentials));
                }
                EditorLocalAgentXrPointingPort pointing;
                EditorImmersiveEditPlanningPort editPlanning;
                if (xrComposition.simulator) {
                    using Pointing = EditorLocalAgentXrPointingPort;
                    using AimSample = Application::Internal::SimulatorAimSample;

                    /** @brief Keeps only the current read-only review and its simulator capture identity. */
                    struct AimReview final {
                        std::uint64_t id{};
                        std::optional<AimSample> sample;
                        CancellationToken lifetime;
                        Pointing::Capture capture;
                    };

                    const std::weak_ptr simulator{xrComposition.simulator};
                    const auto active = std::make_shared<AimReview>();
                    pointing.simulatorAim.available = [simulator](const XR::XRTrackedDeviceRole role) {
                        const auto host = simulator.lock();
                        return host && host->ReadSimulatorAim(role).has_value();
                    };
                    pointing.simulatorAim.start = [simulator, active](const XR::XRTrackedDeviceRole role,
                                                                      const CancellationToken lifetime) -> std::optional<std::uint64_t> {
                        active->sample.reset();
                        const auto host = simulator.lock();
                        if (!host || lifetime.IsCancellationRequested() || active->id == (std::numeric_limits<std::uint64_t>::max)())
                            return std::nullopt;
                        const auto sample = host->ReadSimulatorAim(role);
                        if (!sample)
                            return std::nullopt;
                        std::array<Runtime::SceneObjectId, AgentSceneSelectionSnapshot::MaximumObjects> objects{};
                        const auto count = host->QuerySimulatorAim(*sample, objects);
                        if (count.HasError() || lifetime.IsCancellationRequested())
                            return std::nullopt;
                        if (count.Value() > objects.size()) {
                            active->capture = Pointing::RequiresNarrowerTarget{sample->scene.value, sample->structuralRevision, false};
                        } else {
                            EditorLocalAgentXrPointingEvidence evidence{.worldGeneration = sample->scene.value,
                                                                        .structuralRevision = sample->structuralRevision,
                                                                        .count = count.Value()};
                            std::ranges::transform(std::span{objects}.first(evidence.count), evidence.objects.begin(),
                                                   &Runtime::SceneObjectId::value);
                            active->capture = evidence;
                        }
                        active->sample = sample;
                        active->lifetime = lifetime;
                        return ++active->id;
                    };
                    pointing.read = [simulator, active](const std::uint64_t id) -> std::optional<Pointing::Capture> {
                        if (id != active->id || !active->sample)
                            return std::nullopt;
                        const auto host = simulator.lock();
                        const auto current = host ? host->ReadSimulatorAim(active->sample->role) : std::nullopt;
                        if (active->lifetime.IsCancellationRequested() || !current || !current->SharesSource(*active->sample)) {
                            active->sample.reset();
                            return std::nullopt;
                        }
                        return active->capture;
                    };
                    pointing.cancel = [active](const std::uint64_t id) {
                        if (id == active->id)
                            active->sample.reset();
                    };
                }
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
                if (agentPointing)
                    pointing = agentPointing->Access();
                if (p.options.xrEdit && xrComposition.xrPlay) {
                    editPlanning.readSource = [xr = xrComposition.xrPlay.get()]() -> std::optional<EditorImmersiveEditSource> {
                        const auto source = xr->ReadEditorPreview();
                        if (!source)
                            return std::nullopt;
                        return EditorImmersiveEditSource{source->session, source->world.id, source->capabilities, source->cancellation};
                    };
                    editPlanning.planningSession = [&workspaceCommands] {
                        return workspaceCommands.ActivePlanningSession();
                    };
                }
#endif
                const auto archiveIdleDays = static_cast<std::uint32_t>(
                    std::get<std::int64_t>(p.configuration.Snapshot().Get(SettingKey{"editor.agent.history.archive_days"})));
                localAgent =
                    MakeEditorLocalAgentPanel(p.background.jobs, durableFiles, std::move(profiles), &externalProcesses, listening,
                                              p.options.aiProviders, std::move(pointing), std::move(editPlanning), archiveIdleDays);
            }
            localAgent.RegisterWith(workspacePanelRegistry);
            EditorExtensionSources extensionSources{p.background.jobs};
            PfdNativeDialogs nativeDialogs;
            auto networkDebugger = std::make_shared<Application::NetworkDebuggerService>();

            auto playSaveRetirement = std::make_shared<EditorPlaySaveRetirement>();
            // Covers constructor failure as well as startup failure: dependencies precede both join guards.
            const EditorWorkerShutdown constructionRollback{p.background.jobs, p.operationServices.shaderBuild,  nullptr,
                                                            packages,          p.operationServices.shaderReload, playSaveRetirement};
            auto gameplayRetirements = std::make_shared<Gameplay::GameModuleRetirementQueue>();
            GuiScreenHostGameplayRetirement screenRetirement{gameplayRetirements, playSaveRetirement.get()};
            auto uiInspectorResourcesFactory =
                MakeEditorUiInspectorResourcesFactory(p.background.jobs, assetRegistry, mutationCoordinator, durableFiles);
            auto terrainCookFactory =
                MakeEditorTerrainCookFactory(p.background.jobs, assetRegistry, mutationCoordinator, durableFiles,
                                             p.operationServices.operationStore, p.operationServices.buildOutputStore);
            auto terrainAssetsFactory = MakeEditorTerrainAssetFactory(assetRegistry, mutationCoordinator, durableFiles);
            const auto querySchema = AI::CaptureBuiltinQuerySchema();
            constexpr AI::LatticeQueryAuthoringFactory latticeQueryFactory = AI::CreateBuiltinLatticeQuery;
            if (querySchema.HasError())
                LOG_ERROR("editor.ai", "Cannot compose the built-in query schema: %s", querySchema.ErrorValue().message.c_str());
            WorldStreamingPreviewHost streamingPreview;
            auto streamingPolicy = MakeWorldStreamingPreviewRuntimePolicy();
            if (streamingPolicy.HasError()) {
                LOG_ERROR("editor.streaming", "Cannot compose streaming inspection policy: %s",
                          streamingPolicy.ErrorValue().message.c_str());
                return std::nullopt;
            }
            const EditorXrPreviewSelected xrPreviewSelected;
            GuiScreenHost
                screenHost{guiContext,
                           GuiScreenHostComposition{.modalHost = p.modalHost,
                                                    .settingsService = p.settings,
                                                    .localization = p.localization,
                                                    .engineEvents = p.engineEvents,
                                                    .creationService = p.projectCreationService,
                                                    .jobs = p.background.jobs,
                                                    .inputRouter = p.inputRouter,
                                                    .rendererAvailability = p.rendererAvailability,
                                                    .screenRegistry = std::move(screenRegistry),
                                                    .workspacePanelRegistry = std::move(workspacePanelRegistry),
                                                    .logoTexture = p.textures.logo,
                                                    .extensionInventory = extensionSources.Inventory(),
                                                    .extensionMarketplace = extensionSources.Marketplace(),
                                                    .nativeDialogs = &nativeDialogs,
                                                    .extensionSettingsFiles = &durableFiles,
                                                    .extensionUserSettingsRoot = ResolveEditorSettingsPath().parent_path(),
                                                    .extensionUiPolicy =
                                                        {.revision = 1,
                                                         .availableCapabilities = {Extensions::EditorCustomCompositionCapability}},
                                                    .extensionPagePolicy = {.revision = 1,
                                                                            .knownPermissions = {{"editor.settings"},
                                                                                                 {"editor.modal"},
                                                                                                 {"configuration.user.write"},
                                                                                                 {"configuration.project.write"},
                                                                                                 {"configuration.workspace.write"}},
                                                                            .approvedPermissions = {{"editor.settings"},
                                                                                                    {"editor.modal"},
                                                                                                    {"configuration.user.write"},
                                                                                                    {"configuration.project.write"},
                                                                                                    {"configuration.workspace.write"}},
                                                                            .availableCapabilities = {{"horo.editor.settings"},
                                                                                                      {"horo.editor.modal"}}},
                                                    .extensionInspectorPolicy =
                                                        {.revision = 1,
                                                         .knownPermissions = {{"editor.inspector"}, {"editor.property-drawer"}},
                                                         .approvedPermissions = {{"editor.inspector"}, {"editor.property-drawer"}},
                                                         .availableCapabilities = {{"horo.editor.inspector"},
                                                                                   {"horo.editor.property-drawer"},
                                                                                   Extensions::EditorCustomCompositionCapability}},
                                                    .extensionServicePolicy = {.revision = 1,
                                                                               .knownPermissions = {{"extension.services.invoke"}},
                                                                               .approvedPermissions = {{"extension.services.invoke"}},
                                                                               .availableCapabilities = {{"horo.extension.services"}}},
                                                    .extensionViewportPolicy = {.revision = 1,
                                                                                .knownPermissions = {{"editor.viewport-overlay"},
                                                                                                     {"editor.gizmo"}},
                                                                                .approvedPermissions = {{"editor.viewport-overlay"},
                                                                                                        {"editor.gizmo"}},
                                                                                .availableCapabilities = {{"horo.editor.viewport-overlay"},
                                                                                                          {"horo.editor.gizmo"}}},
                                                    .retirement = &screenRetirement,
                                                    .createXrSetupModal = CreateGuiScreenHostXrSetupModal,
                                                    .composeImporters = &composeImporters}};
            // Closes route/extension scopes and joins before destroying the successfully constructed screen host.
            const EditorWorkerShutdown jobShutdown{p.background.jobs, p.operationServices.shaderBuild,  &screenHost,
                                                   packages,          p.operationServices.shaderReload, playSaveRetirement};
            screenHost.Services().Register<EditorPlaySaveRetirement>(*playSaveRetirement);
            screenHost.Services().RegisterConst<PackageWorkspaceAccess>(packageWorkspace);
            if (terrainCookFactory)
                screenHost.Services().RegisterConst(*terrainCookFactory);
            if (terrainAssetsFactory)
                screenHost.Services().RegisterConst(*terrainAssetsFactory);
            screenHost.Services().RegisterConst<ConfigurationService>(p.configuration);
            if (querySchema.HasValue()) {
                screenHost.Services().RegisterConst(querySchema.Value());
                screenHost.Services().RegisterConst(latticeQueryFactory);
            }
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            RegisterEditorXrPlayServices(screenHost, xrComposition.xrPlay.get());
#if defined(HORO_EDITOR_MAC_MICROPHONE_PERMISSION)
            if (xrComposition.xrPlay)
                screenHost.Services().Register<EditorMicrophoneSpeechSession>(immersiveSpeech);
#endif
#endif
            RegisterEditorSimulator(screenHost, p.presentation.composition);
            if (p.options.xrEdit)
                screenHost.Services().RegisterConst(xrPreviewSelected);
            screenHost.Services().Register<IEditorViewportRenderer>(p.presentation.viewportRenderer);
            screenHost.Services().Register<IEditorGuiRenderer>(p.presentation.guiRenderer);
            screenHost.Services().Register<EditorViewportSceneState>(viewportSceneState);
            screenHost.Services().Register<WorldStreamingPreviewHost>(streamingPreview);
            screenHost.Services().RegisterConst<WorldStreamingPreviewRuntimePolicy>(streamingPolicy.Value());
            screenHost.Services().Register<Runtime::RuntimeSceneService>(*runtimeSceneService);
            screenHost.Services().Register<EditorProjectPlaySceneFactory>(playSceneFactory);
            const EditorMountedWorldPlaySelected mountedPlaySelected;
            if (mountedViewport)
                screenHost.Services().RegisterConst<EditorMountedWorldPlaySelected>(mountedPlaySelected);
            screenHost.Services().Register<EditorProjectPrefabStageFactory>(prefabStageFactory);
            screenHost.Services().RegisterConst<Prefab::PrefabMetricHandles>(p.telemetry.prefab);
            screenHost.Services().Register<Assets::AssetRegistry>(assetRegistry);
            screenHost.Services().Register<UiInspectorResourcesFactory>(uiInspectorResourcesFactory);
            screenHost.Services().Register<IAudioComponentPreview>(audioPreview);
            screenHost.Services().RegisterConst<NavigationViewportAccess>(navigationOverlayAccess);
            screenHost.Services().Register<CollisionInventoryEvidence>(collisionInventory);
            screenHost.Services().Register<CollisionActivationEvidence>(collisionActivation);
            screenHost.Services().RegisterConst<EditorPreviewCollisionReceiptSource>(previewCollisionReceipt);
            screenHost.Services().RegisterConst(preview.queryPreviewPhysics);
            screenHost.Services().RegisterConst(preview.queryPreviewNavigation);
            screenHost.Services().RegisterConst(preview.inspectionPhysics);
            screenHost.Services().RegisterConst<WorkspaceReadSourceFactory>(workspaceReadSources);
            if (p.options.xrInputPlayer)
                screenHost.Services().RegisterConst<EditorXrInputPlayerSelection>(*p.options.xrInputPlayer);
            screenHost.Services().Register<ProjectMutationCoordinator>(mutationCoordinator);
            screenHost.Services().Register<DurableFileSystem>(durableFiles);
            screenHost.Services().Register<Application::GameplayBuildService>(gameplayBuildService);
            screenHost.Services().Register<IEditorWorkspaceCommandHost>(workspaceCommands);
            screenHost.Services().Register<Application::GameplayTestService>(gameplayTestService);
            screenHost.Services().RegisterConst<Application::GameplayTestEnvironment>(gameplayTestEnvironment);
            screenHost.Services().Register<IExternalProcessRunner>(externalProcesses);
            screenHost.Services().Register<Application::GameplayBuildEnvironment>(gameplayBuildEnvironment);
            screenHost.Services().Register<ProjectOpenService>(projectOpenService);
            screenHost.Services().Register<RecentProjectInspectionService>(recentProjectInspection);
            screenHost.Services().RegisterConst<Log::IStructuredLogQuery>(p.logQuery);
            screenHost.Services().RegisterConst<IBuildOutputQuery>(p.operationServices.buildOutputStore);
            screenHost.Services().Register<BuildOutputStore>(p.operationServices.buildOutputStore);
            preparedScenes->RegisterWorldBakeDependencies(screenHost);
            screenHost.Services().Register<Application::ShaderBuildService>(p.operationServices.shaderBuild);
            screenHost.Services().Register<OperationStore>(p.operationServices.operationStore);
            screenHost.Services().RegisterConst<IOperationQuery>(p.operationServices.operationStore);
            screenHost.Services().Register<IOperationControl>(p.operationServices.operationStore);
            screenHost.Services().Register<Application::NetworkDebuggerService>(*networkDebugger);
            screenHost.Services().RegisterConst<Application::INetworkDebuggerQuery>(*networkDebugger);
            screenHost.Services().Register<Application::INetworkDebuggerControl>(*networkDebugger);
            const std::function<void()> pollWorkspaceClients = [&] {
                commandPanel->Pump();
                localAgent.Poll();
            };
            EditorRuntimeSession session{p,
                                         screenHost,
                                         viewportSceneState,
                                         settingsSnapshot,
                                         liveGui,
                                         clock,
                                         packages,
                                         navigationBakes,
                                         updateSession,
                                         networkDebugger,
                                         mountedViewport,
                                         pollWorkspaceClients,
                                         agentPointing};
            return session.Run(std::move(createdRuntime).Value(), std::move(runtimeScene), std::move(preparedUi->paint));
        }
    }  // namespace

    [[nodiscard]] static bool ConfigureStartupProject(EditorGuiOptions &options, std::string &projectName) {
        if (options.projectRoot.empty())
            return true;

        const Application::ProjectCompatibilitySnapshot compatibility = Application::InspectProjectCompatibility(options.projectRoot);
        if (const bool mayOpen = compatibility.status == Application::ProjectCompatibilityStatus::Current ||
                                 compatibility.status == Application::ProjectCompatibilityStatus::CompatibleReleaseLine;
            !mayOpen || !compatibility.metadata.has_value()) {
            LOG_CRITICAL("editor.project", "Project startup preflight failed for '%s': %s", options.projectRoot.c_str(),
                         compatibility.diagnostic.has_value() ? compatibility.diagnostic->message.c_str()
                                                              : "Project version is not compatible with this editor.");
            return false;
        }
        if (options.rendererBackend.empty())
            options.rendererBackend = compatibility.metadata->renderBackend;
        projectName = compatibility.metadata->name;
        return true;
    }

    /** @brief Composes editor modules with the settings loaded for this startup. */
    [[nodiscard]] static Result<std::unique_ptr<ModuleHost>> ComposeEditorModules(const Application::Internal::HostRenderer renderer,
                                                                                  const EditorSettings &initialSettings) {
        const std::vector settingsContributions{MakeEditorSettingsContribution(initialSettings)};
        return Application::Internal::ComposeHostModules({.host = Application::Internal::HostKind::Editor, .renderer = renderer},
                                                         settingsContributions);
    }

    void ConfigureEditorInput(Input::InputRouter &inputRouter, const EditorSettings &settings) {
        if (const auto installed = inputRouter.SetActionMap(EditorKeymapActions(settings.keymap.profile), settings.keymap.profile);
            installed.HasError())
            LOG_CRITICAL("editor.input", "Built-in input action map is invalid: %s", installed.ErrorValue().message.c_str());
    }

    struct PreparedEditorStartup final {
        EditorGuiOptions options;
        std::string projectName;
        const Render::RenderBackendModuleInfo *moduleInfo;
        RendererAvailabilitySnapshot rendererAvailability;
        EditorSettings settings;
        std::filesystem::path themesDirectory;
        std::unique_ptr<ModuleHost> modules;
        // Both canonical authorities are created before native presentation and survive the complete session/drain.
        std::unique_ptr<EngineDataBus> engineEvents;
        std::shared_ptr<ConfigurationService> configuration;
        Debug::ConsoleLaunchConfiguration consoleLaunch;
        std::optional<Application::Internal::EditorConsolePreparation> consolePreparation;
#if defined(HORO_HAS_OPENXR_HOST)
        std::unique_ptr<EditorOpenXRBootstrap> xrBootstrap;
#endif
        const EditorOpenXRHostServices *xrHost{};
#if defined(HORO_HAS_OPENXR_HOST)
        std::optional<Application::Internal::OpenXRInstalledProductCandidate> xrProduct;
#endif
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        std::unique_ptr<Application::Internal::OpenXRApplicationSession> xrNative;
#endif
    };

    /** @brief Validates explicit application Physics selection before project/native frontend creation. */
    [[nodiscard]] static bool ValidateEditorPhysicsOptions(const EditorGuiOptions &options) {
        if (options.playWorldError || (options.playWorld && options.projectRoot.empty()) ||
            ((options.playWorldCell || options.playWorldLiveCell) && !options.playWorld)) {
            LOG_CRITICAL("editor.runtime", "%s",
                         options.playWorldError ? options.playWorldError->message.c_str()
                                                : "Mounted World Play requires --project and --play-world-mount.");
            return false;
        }
        if (options.playWorldLiveCell && options.playWorldCell) {
            LOG_CRITICAL("editor.runtime", "Choose either --play-world-live-cell or --play-world-cell.");
            return false;
        }
        if (!options.playNavigationSceneValid ||
            (options.playNavigationScene && (options.projectRoot.empty() || options.cookedRoot.empty()))) {
            LOG_CRITICAL("editor.runtime",
                         "--play-navigation-scene requires an exact Scene AssetId, --project, --cooked-root and --cook-target.");
            return false;
        }
        if (!options.playDecisionSelectionValid ||
            ((!options.playInspectionKeys.empty() || !options.playPerceptionPolicy.empty() || options.playDecisionDebug) &&
             !options.playDecisionScene) ||
            options.playDecisionScene.has_value() != !options.playDecisionBindings.empty() ||
            (options.playDecisionScene &&
             (options.projectRoot.empty() || options.cookedRoot.empty() || options.playWorld || options.prefabGranted.value_or(false)))) {
            LOG_CRITICAL("editor.runtime",
                         "Use --play-ai-scene <Scene AssetId> and --play-ai-decision <controller id> <Decision AssetId> "
                         "with --project, --cooked-root and --cook-target. Optional --play-ai-inspect-key <schema id> <key id> "
                         "discloses one Blackboard key. --play-ai-perception-policy <project-relative settings file> enables native "
                         "sensing. --play-ai-debug enables controls for the visible Play agent inspector.");
            return false;
        }
        if (!options.physicsMode || !options.prefabGranted.has_value() || !options.cookOptionsValid ||
            (*options.physicsMode == Physics::PhysicsRuntimeMode::Canonical && options.projectRoot.empty())) {
            const auto error =
                MakeError(Physics::PhysicsErrors::DescriptorInvalid,
                          "Select --physics null or --physics canonical. Canonical Scene activation requires an explicit --project root.");
            LOG_CRITICAL("editor.physics", "%s", error.message.c_str());
            return false;
        }
        return true;
    }

    /** @brief Rejects malformed quality arguments before creating native resources. */
    [[nodiscard]] static bool ValidateEditorShadowOptions(const EditorGuiOptions &options) {
        if (options.directionalShadows)
            return true;
        const auto error =
            MakeError(Render::DirectionalShadowErrors::InvalidProfile, "Use one --shadow-quality off|low|medium|high|ultra selection.");
        LOG_CRITICAL("editor.shadows", "%s", error.message.c_str());
        return false;
    }

    /** @brief Keeps malformed recipe, fallback and coverage arguments from changing product policy implicitly. */
    [[nodiscard]] static bool ValidateEditorLightingOptions(const EditorGuiOptions &options) {
        if (options.lighting)
            return true;
        const auto error =
            MakeError(Render::LightCullingErrors::InvalidInput, "Use --lighting forward|clustered, --lighting-fallback forbid|forward, and "
                                                                "--lighting-coverage complete|allow-omissions with unique values.");
        LOG_CRITICAL("editor.lighting", "%s", error.message.c_str());
        return false;
    }

    /** @brief Rejects ambiguous color roots and nonfinite/unbounded declared exposure controls before native startup. */
    static bool ValidateEditorColorOptions(const EditorGuiOptions &options) {
        if (options.color.valid && options.lightingRootValid)
            return true;
        const auto error = MakeError(Render::ExposureErrors::InvalidSettings,
                                     "Use unique absolute --color-pipeline-root/--lighting-root paths, --exposure-mode manual|automatic, "
                                     "and finite bounded --exposure-ev/--exposure-compensation values.");
        LOG_CRITICAL("editor.color", "%s", error.message.c_str());
        return false;
    }

    /** @brief Composes independent startup option validation without merging subsystem policy. */
    [[nodiscard]] static bool ValidateEditorStartupOptions(const EditorGuiOptions &options) {
        if (!options.aiOperationLimitsValid) {
            LOG_CRITICAL("editor.agent", "AI operation limits require one non-negative integer per limit.");
            return false;
        }
        const auto &providers = options.aiProviders;
        if (!options.localAgent &&
            (providers.policy == EditorModelProviderPolicy::LocalOnly || providers.limits.session || providers.limits.project)) {
            LOG_CRITICAL("editor.agent", "AI provider options require --local-agent.");
            return false;
        }
        return ValidateEditorColorOptions(options) && ValidateEditorPhysicsOptions(options) && ValidateEditorShadowOptions(options) &&
               ValidateEditorLightingOptions(options);
    }

    /** @brief Canonical configuration/event lifetime pair transferred intact into one prepared startup. */
    struct EditorStartupConfiguration final {
        std::unique_ptr<EngineDataBus> events;
        std::shared_ptr<ConfigurationService> service;
    };

    /** @brief Captures only declared environment bindings once at the graphical composition boundary. */
    class EditorStartupEnvironment final : public ProcessService {
    public:
        explicit EditorStartupEnvironment(const std::span<const EnvironmentVariableBinding> bindings) {
            for (const auto &binding : bindings) {
                if (const char *raw = std::getenv(binding.variable.c_str())) {
                    std::size_t length = 0;
                    while (length <= ConfigurationLimits{}.maximumStringValueBytes && raw[length] != '\0')
                        ++length;
                    values_.emplace(binding.variable, std::string{raw, length});
                }
            }
        }

        [[nodiscard]] ProcessMetadata CurrentProcess() const override {
            return {.executableName = "HoroEditor"};
        }

        [[nodiscard]] std::optional<std::string> EnvironmentValue(const std::string_view name) const override {
            const auto found = values_.find(std::string{name});
            return found == values_.end() ? std::nullopt : std::optional<std::string>{found->second};
        }

    private:
        std::unordered_map<std::string, std::string> values_;
    };

    /** @brief Registers inert descriptors and resolves explicit captured inputs before any native presentation. */
    [[nodiscard]] static std::optional<EditorStartupConfiguration> PrepareEditorConfiguration(
        const EditorSettingsDocument &document, const ModuleHost &modules, const EditorOpenXRHostServices *xrHost,
        const Debug::ConsoleLaunchArguments &console) {
        auto moduleSchema = modules.BuildConfigurationSchema();
        if (moduleSchema.HasError()) {
            LOG_CRITICAL("editor.startup", "Module configuration failed: %s", moduleSchema.ErrorValue().message.c_str());
            return std::nullopt;
        }
        auto configurationSchema = std::move(moduleSchema).Value();
        for (const auto &descriptor : PlatformServices::MakePlatformProjectSettingsContribution().settings) {
            if (const auto registered = configurationSchema.Register(descriptor); registered.HasError()) {
                LOG_CRITICAL("editor.startup", "Platform project schema rejected: code=%s.", registered.ErrorValue().code.Value().c_str());
                return std::nullopt;
            }
        }
        const std::array accessibilitySettings{Runtime::Ui::MakeUiVisualAccessibilityContribution(),
                                               Runtime::Ui::MakeCaptionSettingsContribution(),
                                               Accessibility::MakeColorAccessibilityContribution(),
                                               Accessibility::MakeVisualSafetyContribution(),
                                               Gameplay::MakeGameplayAccessibilityContribution()};
        for (const auto &contribution : accessibilitySettings)
            for (const auto &descriptor : contribution.settings)
                if (const auto registered = configurationSchema.Register(descriptor); registered.HasError())
                    return std::nullopt;
        auto consoleSettings = Debug::ConsoleConfigurationDescriptors(Debug::ProductProfile::Editor);
        if (consoleSettings.HasError()) {
            LOG_CRITICAL("editor.startup", "Console configuration failed: %s", consoleSettings.ErrorValue().message.c_str());
            return std::nullopt;
        }
        for (const auto &descriptor : consoleSettings.Value()) {
            if (const auto registered = configurationSchema.Register(descriptor); registered.HasError()) {
                LOG_CRITICAL("editor.startup", "Console configuration composition failed: %s", registered.ErrorValue().message.c_str());
                return std::nullopt;
            }
        }
#if defined(HORO_HAS_OPENXR_HOST)
        // Explicit application composition; descriptor registration performs no native discovery or activation.
        for (const auto &descriptor : XR::XRProjectSettingDescriptors()) {
            if (const auto registered = configurationSchema.Register(descriptor); registered.HasError()) {
                LOG_CRITICAL("editor.xr", "XR configuration composition failed: %s", registered.ErrorValue().message.c_str());
                return std::nullopt;
            }
        }
#endif
        auto engineEvents = std::make_unique<EngineDataBus>();
        auto configuration =
            std::make_shared<ConfigurationService>(CreateEditorConfigurationSchema(DefaultEditorSettings(), std::move(configurationSchema)),
                                                   engineEvents.get());
        ConfigurationResolutionRequest captured;
#if defined(HORO_HAS_OPENXR_HOST)
        if (xrHost)
            captured = xrHost->configuration;
#else
        if (xrHost) {
            LOG_CRITICAL("editor.xr", "This executable does not contain the selected XR host component.");
            return std::nullopt;
        }
#endif
        if (!document.configurationJson.empty()) {
            auto parsed = ConfigurationResolver::ParseDocument(configuration->Schema(), document.configurationJson, "editor-user");
            if (parsed.HasError()) {
                LOG_CRITICAL("editor.startup", "User configuration could not be parsed: code=%s.",
                             parsed.ErrorValue().code.Value().c_str());
                return std::nullopt;
            }
            for (auto &[key, value] : std::move(parsed).Value())
                captured.user.insert_or_assign(key, std::move(value));
        } else {
            const auto migrated = MakeEditorAppearanceConfigurationDraft(configuration->Snapshot(), document.settings);
            for (const auto &[key, value] : migrated.proposedValues)
                captured.user.insert_or_assign(key, ConfigurationInputValue{.value = value,
                                                                            .location = SourceLocation{.source = "legacy-editor-user"}});
        }
        const auto bindings = modules.ConfigurationEnvironmentBindings();
        const EditorStartupEnvironment environment{bindings};
        auto capturedEnvironment = ConfigurationResolver::CaptureEnvironment(configuration->Schema(), bindings, environment);
        if (capturedEnvironment.HasError()) {
            LOG_CRITICAL("editor.startup", "Environment configuration rejected: code=%s.",
                         capturedEnvironment.ErrorValue().code.Value().c_str());
            return std::nullopt;
        }
        for (auto &[key, value] : std::move(capturedEnvironment).Value())
            captured.environment.insert_or_assign(key, std::move(value));
        if (const auto merged = Application::Internal::MergeEditorConsoleInputs(console, captured); merged.HasError()) {
            LOG_CRITICAL("editor.startup", "Console Invocation ownership conflict: %s", merged.ErrorValue().message.c_str());
            return std::nullopt;
        }
        if (const auto resolved = configuration->ResolveAndCommit(captured); resolved.HasError()) {
            LOG_CRITICAL("editor.startup", "Captured configuration rejected: code=%s.", resolved.ErrorValue().code.Value().c_str());
            return std::nullopt;
        }
        return EditorStartupConfiguration{std::move(engineEvents), std::move(configuration)};
    }

    /** @brief Retains only the exact canonical installed-product selection requested by resolved XR policy. */
    [[nodiscard]] static bool PrepareEditorXrProduct(PreparedEditorStartup &startup) {
#if defined(HORO_HAS_OPENXR_HOST)
        const auto xrSettings = XR::ResolveXRProjectSettings(startup.configuration->Snapshot());
        if (xrSettings.HasError()) {
            LOG_CRITICAL("editor.xr", "%s", xrSettings.ErrorValue().message.c_str());
            return false;
        }
        if (xrSettings.Value().Enabled()) {
            if (!startup.xrHost || !startup.xrHost->packages || !startup.xrHost->bindings || !startup.xrHost->validateAdmission ||
                !startup.xrHost->jobs) {
                const auto error = MakeError(XR::XRErrors::OperationUnavailable,
                                             "No installed XR product owner and physical binding catalog are configured");
                LOG_CRITICAL("editor.xr", "%s", error.message.c_str());
                return false;
            }
            if (auto current = startup.xrHost->validateAdmission(); current.HasError()) {
                LOG_CRITICAL("editor.xr", "%s", current.ErrorValue().message.c_str());
                return false;
            }
            if (const auto trackingRoot = SelectedXrTrackingRoot(startup.options, *startup.xrHost); trackingRoot.HasError()) {
                LOG_CRITICAL("editor.xr", "%s", trackingRoot.ErrorValue().message.c_str());
                return false;
            }
            auto product = Application::Internal::SelectInstalledOpenXRProduct(*startup.xrHost->packages, startup.options.projectRoot,
                                                                               startup.xrHost->packages->Generation(),
                                                                               &startup.xrHost->policy, CancellationToken{});
            if (product.HasError()) {
                LOG_CRITICAL("editor.xr", "%s", product.ErrorValue().message.c_str());
                return false;
            }
            startup.xrProduct.emplace(std::move(product).Value());
        }
#endif
        return true;
    }

    struct PreparedEditorBootstrap final {
#if defined(HORO_HAS_OPENXR_HOST)
        std::unique_ptr<EditorOpenXRBootstrap> owned;
#endif
        const EditorOpenXRHostServices *selected{};
    };

    static bool ValidateXrStartupSelection(const EditorGuiOptions &options, const EditorOpenXRHostServices *host,
                                           std::span<char *> arguments) {
        if (!options.xrTrackingRootValid) {
            LOG_CRITICAL("editor.xr", "Explicit XR tracking-root selection is malformed or duplicated.");
            return false;
        }
        const bool nativeArguments = std::ranges::any_of(arguments, [](const char *value) {
            return std::string_view{value}.starts_with("--xr-host-");
        });
        const bool nativeSelected = host != nullptr || nativeArguments;
        if (!options.xrInputPlayerValid || (options.xrInputPlayer && !options.xrSimulator && !nativeSelected)) {
            LOG_CRITICAL("editor.xr", "XR input player requires one valid local player ID and an explicit XR host.");
            return false;
        }
        if (options.xrSimulator && nativeSelected) {
            LOG_CRITICAL("editor.xr", "Select Simulator without native XR host services or --xr-host-* arguments.");
            return false;
        }
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        const bool supportsXrEdit = nativeSelected;
#else
        constexpr bool supportsXrEdit = false;
#endif
        if (options.xrEdit && !supportsXrEdit) {
            LOG_CRITICAL("editor.xr", "XR Edit requires an explicitly selected native OpenXR Vulkan host.");
            return false;
        }
        return true;
    }

    static std::optional<PreparedEditorBootstrap> PrepareEditorBootstrap(const EditorGuiOptions &options,
                                                                         const EditorOpenXRHostServices *host,
                                                                         std::span<char *> arguments) {
        if (!ValidateXrStartupSelection(options, host, arguments))
            return {};
        PreparedEditorBootstrap result;
        result.selected = host;
#if defined(HORO_HAS_OPENXR_HOST)
        if (const bool nativeArguments = std::ranges::any_of(arguments.subspan(std::min<std::size_t>(1, arguments.size())),
                                                             [](const char *value) {
            return std::string_view{value}.starts_with("--xr-host-");
        });
            host && nativeArguments) {
            LOG_CRITICAL("editor.xr", "Injected installer services and explicit host bootstrap inputs cannot select two authorities.");
            return {};
        }
        if (!host) {
            auto installed = EditorOpenXRBootstrap::Create(arguments, options.projectRoot,
                                                           ResolveEditorSettingsHomeDirectory() / ".cache" / "horo" / "packages",
                                                           options.xrTrackingRoot.value_or(Runtime::SceneObjectId{}));
            if (installed.HasError()) {
                LOG_CRITICAL("editor.xr", "Installed XR bootstrap failed: %s", installed.ErrorValue().message.c_str());
                return {};
            }
            result.owned = std::move(installed).Value();
            if (result.owned)
                result.selected = &result.owned->Services();
        }
#else
        if (std::ranges::any_of(arguments.subspan(std::min<std::size_t>(1, arguments.size())), [](const char *value) {
            return std::string_view{value}.starts_with("--xr-host-");
        })) {
            LOG_CRITICAL("editor.xr", "This executable contains no installed OpenXR host component.");
            return {};
        }
#endif
        return result;
    }

    static const Render::RenderBackendModuleInfo *SelectInteractiveBackend(EditorGuiOptions &options) {
        const auto *backendModule = ResolveCompiledBackendModuleInfo(options.rendererBackend);
        if (!backendModule || !backendModule->supportsInteractivePresentation) {
            LOG_CRITICAL("editor.renderer", "Requested renderer component '%s' is unavailable.", options.rendererBackend.c_str());
            return nullptr;
        }
        options.rendererBackend = backendModule->id.Value();
        return backendModule;
    }

    /** @brief Validates startup inputs and composes the editor's installed modules. */
    [[nodiscard]] static std::optional<PreparedEditorStartup> PrepareEditorStartup(EditorGuiOptions options,
                                                                                   const EditorOpenXRHostServices *xrHost,
                                                                                   const std::span<char *> arguments,
                                                                                   const Debug::ConsoleLaunchArguments &console) {
        if (!ValidateEditorStartupOptions(options))
            return std::nullopt;
        auto imageProviderInspection = ParseEditorImageProviderInspection(arguments);
        if (imageProviderInspection.HasError()) {
            LOG_CRITICAL("editor.renderer.image_provider", "%s", imageProviderInspection.ErrorValue().message.c_str());
            return std::nullopt;
        }
        options.imageProviderInspection = std::move(imageProviderInspection).Value();
        std::string projectName;
        if (!ConfigureStartupProject(options, projectName))
            return std::nullopt;
        auto bootstrap = PrepareEditorBootstrap(options, xrHost, arguments);
        if (!bootstrap)
            return std::nullopt;
        const auto *moduleInfo = SelectInteractiveBackend(options);
        if (!moduleInfo)
            return std::nullopt;
        const RendererAvailabilitySnapshot rendererAvailability = BuildRendererAvailabilitySnapshot(options.rendererBackend);
        auto selectedRenderer = Application::Internal::HostRendererFromBackendId(options.rendererBackend);
        if (selectedRenderer.HasError()) {
            LOG_CRITICAL("editor.renderer", "%s", selectedRenderer.ErrorValue().message.c_str());
            return std::nullopt;
        }
        const auto settingsDocument = LoadEditorSettingsDocument();
        EditorSettings settings = settingsDocument.settings;
        auto composedModules = ComposeEditorModules(selectedRenderer.Value(), DefaultEditorSettings());
        if (composedModules.HasError()) {
            LOG_CRITICAL("editor.startup", "Module composition failed: %s", composedModules.ErrorValue().message.c_str());
            return std::nullopt;
        }
        std::unique_ptr<ModuleHost> modules = std::move(composedModules).Value();
        auto configuration = PrepareEditorConfiguration(settingsDocument, *modules, bootstrap->selected, console);
        if (!configuration)
            return std::nullopt;
        ApplyEditorConfigurationSnapshot(configuration->service->Snapshot(), settings);
        auto consoleLaunch = Debug::ResolveConsoleLaunch(console, configuration->service->Snapshot(), Debug::ProductProfile::Editor);
        if (consoleLaunch.HasError()) {
            LOG_CRITICAL("editor.startup", "Console launch rejected: %s", consoleLaunch.ErrorValue().message.c_str());
            return std::nullopt;
        }
        std::optional<Application::Internal::EditorConsolePreparation> consolePreparation;
        {
            auto preparedConsole = Application::Internal::PrepareEditorConsole(consoleLaunch.Value(), configuration->service->Snapshot(),
                                                                               {.networkInspection = true});
            if (preparedConsole.HasError()) {
                LOG_CRITICAL("editor.startup", "Console preparation rejected: %s", preparedConsole.ErrorValue().message.c_str());
                return std::nullopt;
            }
            consolePreparation.emplace(std::move(preparedConsole).Value());
        }
        PreparedEditorStartup startup{std::move(options),
                                      std::move(projectName),
                                      moduleInfo,
                                      rendererAvailability,
                                      std::move(settings),
                                      settingsDocument.path.parent_path() / "themes",
                                      std::move(modules),
                                      std::move(configuration->events),
                                      std::move(configuration->service),
                                      std::move(consoleLaunch).Value(),
                                      std::move(consolePreparation),
#if defined(HORO_HAS_OPENXR_HOST)
                                      std::move(bootstrap->owned),
#endif
                                      bootstrap->selected};
        if (!PrepareEditorXrProduct(startup))
            return std::nullopt;
        return startup;
    }

    /** @brief Runs actual selected-runtime discovery after inert startup succeeds and before creating a window. */
    [[nodiscard]] static Result<void> PrepareSelectedEditorXrStartup(PreparedEditorStartup &startup) {
#if defined(HORO_HAS_OPENXR_HOST)
        if (!startup.xrProduct)
            return Result<void>::Success();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        if (startup.options.rendererBackend != "vulkan")
            return Result<void>::Failure(
                MakeError(XR::XRErrors::OperationUnsupported, "Selected XR product requires the same Vulkan editor pair"));
        auto settings = XR::ResolveXRProjectSettings(startup.configuration->Snapshot());
        if (settings.HasError())
            return Result<void>::Failure(settings.ErrorValue());
        startup.xrNative = std::make_unique<
            Application::Internal::OpenXRApplicationSession>(Application::Internal::
                                                                 OpenXRApplicationAuthorities{*startup.configuration,
                                                                                              *startup.xrHost->packages,
                                                                                              startup.options.projectRoot,
                                                                                              startup.xrHost->packages->Generation(),
                                                                                              startup.xrHost->validateAdmission},
                                                             std::move(settings).Value(), std::move(*startup.xrProduct),
                                                             startup.xrHost->policy);
        startup.xrProduct.reset();
        return startup.xrNative->PrepareDiscovery();
#else
        return Result<void>::Failure(MakeError(XR::XRErrors::OperationUnsupported, "No selected XR/Vulkan host composition is installed"));
#endif
#else
        static_cast<void>(startup);
        return Result<void>::Success();
#endif
    }

    /** @brief Retains failed pre-window native destruction in explicit shutdown recovery, never a frame callback. */
    static void RetireEditorXrStartup(PreparedEditorStartup &startup) {
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        if (!startup.xrNative)
            return;
        bool reported{};
        for (;;) {
            const auto closed = startup.xrNative->Close();
            if (closed.HasValue())
                return;
            if (!reported) {
                LOG_ERROR("editor.xr.retirement", "Native retirement failed: %s; retaining installation and native parents for recovery",
                          closed.ErrorValue().message.c_str());
                reported = true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{8});
        }
#else
        static_cast<void>(startup);
#endif
    }

    /** @brief Keeps theme, locale, and native menu state synchronized with committed settings. */
    [[nodiscard]] static Subscription ObserveEditorSettings(EditorDataBus &events, const EditorSettingsService &settings,
                                                            LocalizationService &localization) {
        return events.Subscribe<EditorSettingsChangedEvent>([&settings, &localization](const EditorSettingsChangedEvent &event) {
            if (event.phase == SettingsChangePhase::Committed || event.phase == SettingsChangePhase::Reverted) {
                const EditorSettings committed = settings.Snapshot().settings;
                if (committed.themeId.empty())
                    Theme::SelectThemeByIndex(static_cast<int>(committed.themePreset));
                else if (!Theme::SelectThemeById(committed.themeId))
                    LOG_WARN("editor.theme", "Selected package theme is unavailable: %s", committed.themeId.c_str());
                if (const auto loc = LocaleTag::Parse(committed.languageTag);
                    loc.has_value() && localization.ActiveLocale() != *loc && localization.Prepare(*loc)) {
                    (void)localization.ActivatePrepared();
                    InstallNativeEditorMenuBar(GetEditorMenuModel(), localization);
                }
            }
        });
    }

    /** @brief Installs editor input actions and a saved profile on the active SDL window. */
    static void ConfigureEditorInput(SDL_Window &window, Input::SdlInputBackend &backend, Input::InputRouter &router,
                                     const EditorSettings &settings) {
        backend.BindWindow(SDL_GetWindowID(&window));
        ConfigureEditorInput(router, settings);
    }

    /** @brief Chooses the initial persistent route from validated startup options. */
    [[nodiscard]] static GuiRoute InitialEditorRoute(const PreparedEditorStartup &startup) {
        if (startup.options.projectRoot.empty())
            return {GuiRouteKind::Welcome, WelcomeRouteParameters{}};
        return {GuiRouteKind::ProjectLoading, ProjectLoadingRouteParameters{startup.options.projectRoot, startup.projectName}};
    }

    struct EditorSessionLaunch final {
        PreparedEditorStartup &startup;
        SDL_Window &window;
        ImGuiIO &io;
        Fonts &fonts;
        const EditorTextures &textures;
        EditorRenderComposition &composition;
        EditorTelemetry &telemetry;
        const Log::IStructuredLogQuery &logs;
        BuildOutputStore &buildOutput;
        OperationStore &operations;
        const EditorUpdateHostServices *updateHost;
        std::shared_ptr<const Render::IShaderCompilerAdapter> shaderCompiler;
        std::shared_ptr<const Render::ShaderCompilerTargetDescriptor> uiPaintTarget;
        const Application::Internal::ShaderHotReloadHostConfiguration *shaderReload;
        std::shared_ptr<OperationStore> operationOwner;
    };

    struct EditorSessionResult final {
        std::optional<EditorRendererRestartRequest> rendererRestart;
        bool healthy;
    };

    /** @brief Creates the explicit developer reload owner using the actual admitted viewport ABI. */
    [[nodiscard]] static Result<std::unique_ptr<Application::Internal::ShaderHotReloadHost>> CreateEditorShaderReload(
        const EditorSessionLaunch &launch, Application::ShaderBuildService &shaderBuild, const JobSystem &jobs,
        const bool hasQualifiedCompiler) {
        using Host = Application::Internal::ShaderHotReloadHost;
        using Outcome = Result<std::unique_ptr<Host>>;
        if (!launch.shaderReload)
            return Outcome::Success({});
        auto *target = dynamic_cast<Render::IShaderHotReloadTarget *>(launch.composition.viewportRenderer.get());
        if (!hasQualifiedCompiler || !target)
            return Outcome::Failure(MakeError(Application::ShaderHotReloadErrors::InvalidRequest,
                                              "Development reload requires an explicit compiler and selected reload target."));
        const auto activeMode = launch.composition.viewportRenderer->LightingDiagnostics().selection.mode;
        const auto configuration =
            Application::Internal::MatchEditorViewportHotReloadFamily(*launch.shaderReload,
                                                                      activeMode == Render::LightPreparationMode::ClusteredForwardNative);
        if (configuration.HasError())
            return Outcome::Failure(configuration.ErrorValue());
        return Host::Create(shaderBuild, jobs, launch.operations, launch.buildOutput, *target, configuration.Value());
    }

    /** @brief Owns runtime services and routes for one graphical editor session. */
    [[nodiscard]] static EditorSessionResult RunEditorSession(EditorSessionLaunch launch) {
        EngineDataBus &engineEvents = *launch.startup.engineEvents;
        std::unique_ptr<JobSystem> ownedJobs;
        JobSystem *selectedJobs{};
#if defined(HORO_HAS_OPENXR_HOST)
        if (launch.startup.xrHost)
            selectedJobs = launch.startup.xrHost->jobs;
#endif
        if (!selectedJobs) {
            ownedJobs = std::make_unique<JobSystem>(
                JobSystemConfig{.workerCount = 2, .maxQueuedJobs = 256, .ioWorkerCount = 1, .reservedInteractiveJobs = 8});
            selectedJobs = ownedJobs.get();
        }
        JobSystem &jobSystem = *selectedJobs;
        const auto hasQualifiedCompiler = static_cast<bool>(launch.shaderCompiler);
        Application::ShaderBuildService shaderBuild{std::move(launch.shaderCompiler), launch.buildOutput};
        auto createdReload = CreateEditorShaderReload(launch, shaderBuild, jobSystem, hasQualifiedCompiler);
        if (createdReload.HasError()) {
            LOG_ERROR("editor.shader_reload", "%s", createdReload.ErrorValue().message.c_str());
            return {std::nullopt, false};
        }
        auto shaderReload = std::move(createdReload).Value();
        if (shaderReload)
            LOG_INFO("editor.shader_reload", "Development commands: Ctrl+Alt+R reload; Ctrl+Alt+C cancel.");
        ProjectCreationService projectCreationService{jobSystem, engineEvents, Platform::CreateNativeSecureRandomSource(),
                                                      std::make_shared<NativeDurableFileSystem>()};
        EditorDataBus editorEvents;
        LOG_INFO("editor.startup", "Loaded language tag from disk: '%s'", launch.startup.settings.languageTag.c_str());
        LocalizationService localization{LocaleTag{"en-US"}};
        const bool loadedCatalogs = LoadEditorCatalogResources(localization);
        LOG_INFO("editor.startup", "Catalog resources loaded: %s", loadedCatalogs ? "true" : "false");
        ActivateInitialLocale(launch.startup.settings, localization);
        ConfigurationService &configuration = *launch.startup.configuration;
        EditorSettingsService settings{launch.startup.settings, configuration, editorEvents, localization};
        const Subscription settingsSub = ObserveEditorSettings(editorEvents, settings, localization);

        Input::SdlInputBackend inputBackend;
        Input::InputRouter inputRouter;
        ConfigureEditorInput(launch.window, inputBackend, inputRouter, launch.startup.settings);
        EditorModalHost modalHost{editorEvents, inputRouter};
        GuiRoute initialRoute = InitialEditorRoute(launch.startup);
        RunEditorMainLoopParams loopParams{launch.startup.options,
                                           launch.telemetry,
                                           {&launch.window, launch.io, *launch.composition.frontend, *launch.composition.guiRenderer,
                                            *launch.composition.viewportRenderer, launch.composition.viewportTarget, launch.composition,
                                            launch.composition.uiRetirement},
                                           launch.fonts,
                                           launch.textures,
                                           projectCreationService,
                                           {jobSystem, launch.updateHost, launch.startup.xrHost},
                                           settings,
                                           engineEvents,
                                           editorEvents,
                                           localization,
                                           launch.startup.rendererAvailability,
                                           std::move(initialRoute),
                                           modalHost,
                                           inputBackend,
                                           inputRouter,
                                           launch.logs,
                                           {launch.buildOutput, launch.operations, shaderBuild, launch.uiPaintTarget, shaderReload.get(),
                                            launch.operationOwner},
                                           launch.startup.consolePreparation,
                                           launch.startup.consoleLaunch,
                                           configuration,
                                           launch.startup.configuration};
        auto rendererRestart = RunEditorMainLoop(loopParams);
        return {std::move(rendererRestart), loopParams.healthy};
    }

    /** @brief Repairs legacy user-state placement before any editor settings are loaded. */
    [[nodiscard]] static bool MigrateStartupUserState() {
        NativeDurableFileSystem files;
        const auto settingsRoot = ResolveEditorSettingsPath().parent_path();
        const auto cacheRoot = ResolveEditorSettingsHomeDirectory() / ".cache" / "horo";
        const auto migration = MigrateLegacyEditorUserState(settingsRoot, cacheRoot, files);
        if (migration.HasValue())
            return true;
        LOG_ERROR("editor.user_state", "User-state migration needs repair before editor startup: %s",
                  migration.ErrorValue().message.c_str());
        std::fprintf(stderr, "User-state migration needs repair before editor startup: %s\n", migration.ErrorValue().message.c_str());
        return false;
    }

    struct EditorPresentation final {
        SDL_Window *window;
        Fonts fonts;
        EditorRenderComposition composition;
        EditorTextures textures;
    };

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
    /** @brief Retires only selected XR children while the same device, loader and application parents remain retained. */
    [[nodiscard]] static Result<Render::RenderBackendDrainProgress> RetireSelectedEditorXrHost(EditorRenderComposition &composition) {
        using Progress = Render::RenderBackendDrainProgress;
        // XR closes only after its canonical frame/image receipts retire, while the selected device and loader still exist.
        if (composition.xrPlay) {
            const auto closed = composition.xrPlay->Close();
            if (closed.HasError())
                return Result<Progress>::Failure(closed.ErrorValue());
            if (!closed.Value())
                return Result<Progress>::Success(Progress::Pending);
            composition.xrPlay.reset();
        }
        if (composition.xrSession) {
            if (auto closed = composition.xrSession->Close(); closed.HasError())
                return Result<Progress>::Failure(closed.ErrorValue());
        }
        return Result<Progress>::Success(Progress::Drained);
    }
#endif

    /** @brief Releases graphical resources before a renderer restart or module teardown. */
    [[nodiscard]] static Result<Render::RenderBackendDrainProgress> ShutdownEditorPresentation(SDL_Window *window,
                                                                                               EditorRenderComposition &composition,
                                                                                               EditorTextures &textures) {
        using Progress = Render::RenderBackendDrainProgress;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        if (auto xr = RetireSelectedEditorXrHost(composition); xr.HasError() || xr.Value() != Progress::Drained)
            return xr;
#endif
        if (composition.frontend) {
            if (!composition.retirementBegun) {
                composition.retirementBegun = true;
                if (const auto begun = composition.frontend->BeginShutdown(); begun.HasError())
                    return Result<Progress>::Failure(begun.ErrorValue());
            }
            const auto drained = composition.frontend->PollDrain();
            if (drained.HasError() || drained.Value() != Progress::Drained)
                return drained;
        }
        if (composition.uiRetirement) {
            const auto collected = composition.uiRetirement->CollectRetired();
            if (collected.HasError())
                return Result<Progress>::Failure(collected.ErrorValue());
            if (!collected.Value())
                return Result<Progress>::Success(Progress::Pending);
            composition.uiRetirement.reset();
        }
        if (composition.guiRenderer)
            DestroyEditorTextures(textures, *composition.guiRenderer);
        if (composition.frontend && composition.viewportRenderer)
            composition.frontend->DetachStaticMeshPassExecutor(*composition.viewportRenderer);
        if (composition.frontend && !composition.frontend->Capabilities().supportsRenderTargetResources)
            (void)composition.frontend->ReleaseOffscreenTarget(composition.viewportTarget);
#if defined(HORO_HAS_RENDER_VULKAN)
        composition.desktopCanvasViewport = nullptr;
        composition.sceneCanvasConsumer.reset();
#endif
        composition.viewportRenderer.reset();
        composition.guiRenderer.reset();
        ImGui::DestroyContext();
        composition.frontend.reset();
#if defined(HORO_HAS_RENDER_OPENGL)
        composition.openGlPresentationPort.reset();
#endif
#if defined(HORO_HAS_RENDER_METAL)
        composition.metalPresentationPort.reset();
        composition.metalGraphicsBridge.reset();
#endif
#if defined(HORO_HAS_RENDER_VULKAN)
        // Terminal frontend drain already invoked native device children, destroyed
        // the same-instance surface and released its loader; retire borrowed SDL parents last.
        composition.vulkanGraphicsBridge.reset();
        composition.vulkanPresentationPort.reset();
#endif
        SDL_DestroyWindow(window);
        SDL_Quit();
        return Result<Progress>::Success(Progress::Drained);
    }

    /** @brief Owns recovery between finite retirement polls; all presentation and prepared-module parents stay retained.
     * @details Five seconds is a reporting budget, never proof of drain or an implicit device-loss transition. Closing
     * the window cancels a requested restart but keeps this recovery owner alive until the original generation drains.
     * Each poll and event wait is finite. A wedged native acquisition may leave the process in this explicit recovery
     * state indefinitely; it cannot allocate another generation, detach its worker or report successful shutdown.
     */
    [[nodiscard]] static bool RetireEditorPresentation(SDL_Window *window, EditorRenderComposition &composition, EditorTextures &textures,
                                                       bool &allowRestart) {
        std::uint64_t lastReport = SDL_GetTicks();
        for (;;) {
            const auto retired = ShutdownEditorPresentation(window, composition, textures);
            if (retired.HasValue() && retired.Value() == Render::RenderBackendDrainProgress::Drained)
                return !composition.retirementFailure.has_value();
            if (retired.HasError() && !composition.retirementFailure) {
                composition.retirementFailure = retired.ErrorValue();
                LOG_ERROR("editor.renderer.retirement", "Renderer retirement failed [%s/%s]: %s; retaining owners for recovery.",
                          retired.ErrorValue().domain.Value().c_str(), retired.ErrorValue().code.Value().c_str(),
                          retired.ErrorValue().message.c_str());
                allowRestart = false;
            }
            if (const auto now = SDL_GetTicks(); now - lastReport >= 5'000) {
                LOG_WARN("editor.renderer.retirement",
                         "Renderer remains Pending after its finite retirement budget; retaining window, composition and modules.");
                lastReport = now;
            }
            SDL_Event event;
            if (SDL_WaitEventTimeout(&event, 8) && (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                                                                                     event.window.windowID == SDL_GetWindowID(window))))
                allowRestart = false;
        }
    }

    /** @brief Contains construction failures while the caller retains partial native owners for explicit retirement.
     * @details The caller admits an owned failure before acquiring native resources. Translating exception diagnostics may
     * allocate; if that fails, moving the admitted failure still returns to the caller's explicit retirement path.
     */
    [[nodiscard]] static Result<void> PrepareEditorPresentationResources(SDL_Window &window, const EditorGuiOptions &options,
                                                                         EditorRenderComposition &composition, EditorTextures &textures,
                                                                         Result<void> constructionFailure) noexcept {
        static_assert(std::is_nothrow_move_constructible_v<Error>);
        static_assert(std::is_nothrow_move_constructible_v<Result<void>>);
        try {
            if (auto composed = CreateEditorRenderComposition(window, options, composition); composed.HasError())
                return composed;
            textures = LoadEditorTextures(*composition.guiRenderer);
            return Result<void>::Success();
        } catch (const std::exception &exception) {
            try {
                return Result<void>::Failure(MakeEditorRendererError("editor.renderer.construction_failed", exception.what()));
            } catch (...) {
                // Diagnostic allocation must not bypass retirement of the caller's partial native owners.
                return constructionFailure;
            }
        } catch (...) {  // NOSONAR(cpp:S2738) Host ownership survives native construction failure.
            return constructionFailure;
        }
    }

    /** @brief Creates the SDL, ImGui, renderer, and texture presentation in dependency order. */
    [[nodiscard]] static std::optional<EditorPresentation> StartEditorPresentation(const PreparedEditorStartup &startup) {
        std::optional<Result<void>> constructionFailure;
        try {
            // Reserve a complete typed failure before any window, context or native renderer can require retirement.
            constructionFailure.emplace(Result<void>::Failure(
                MakeEditorRendererError("editor.renderer.construction_failed", "Renderer construction raised an unknown exception.")));
        } catch (const std::bad_alloc &) {
            std::fputs("Renderer startup cannot reserve its construction failure before acquiring native resources.\n", stderr);
            return std::nullopt;
        }
        SDL_Window *window = nullptr;
        if (!InitializeSdlAndCreateWindow(window, startup.moduleInfo->windowRequirements))
            return std::nullopt;
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        auto &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        auto fonts = LoadEditorFonts(*io.Fonts, QueryRasterizerDensity(window));
        io.FontDefault = fonts.sans;
        const auto themeConfiguration = startup.configuration->Snapshot();
        const auto &themeOverride = std::get<std::string>(themeConfiguration.Get(SettingKey{"editor.theme.override_path"}));
        const auto encodedThemesDirectory = startup.themesDirectory.generic_u8string();
        const std::string themesDirectory{encodedThemesDirectory.begin(), encodedThemesDirectory.end()};
        Theme::Apply(ImGui::GetStyle(), themeOverride.empty() ? nullptr : themeOverride.c_str(), themesDirectory.c_str());
        ApplySavedThemePreference(themeConfiguration, startup.settings);
        EditorRenderComposition composition;
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        composition.xrSession = startup.xrNative.get();
#endif
        EditorTextures textures;
        if (auto composed =
                PrepareEditorPresentationResources(*window, startup.options, composition, textures, std::move(*constructionFailure));
            composed.HasError()) {
            try {
                LOG_CRITICAL("editor.renderer", "Renderer startup failed for '%s': %s", startup.options.rendererBackend.c_str(),
                             composed.ErrorValue().message.c_str());
            } catch (const std::bad_alloc &) {
                Log::Logger::WriteEmergency("editor.renderer", Log::Level::Critical, composed.ErrorValue().message);
            }
            bool allowRestart = false;
            static_cast<void>(RetireEditorPresentation(window, composition, textures, allowRestart));
            return std::nullopt;
        }
        return EditorPresentation{window, std::move(fonts), std::move(composition), std::move(textures)};
    }

    /** @brief Preserves the session's shutdown and renderer restart outcomes at the process boundary. */
    [[nodiscard]] static int CompleteEditorSession(PreparedEditorStartup &startup, const EditorSessionResult &session,
                                                   const char *executablePath) {
        if (!session.healthy) {
            startup.modules->DeactivateAll();
            Log::Logger::Shutdown();
            return 1;
        }
        if (session.rendererRestart.has_value()) {
            LOG_INFO("editor.renderer", "Restarting editor with project renderer '%s' for '%s'.",
                     session.rendererRestart->backendId.c_str(), session.rendererRestart->projectRoot.c_str());
            Log::Logger::Shutdown();
            return RelaunchEditorForProject(executablePath, *session.rendererRestart, startup.options);
        }
        startup.modules->DeactivateAll();
        Log::Logger::Shutdown();
        return 0;
    }

    /** @brief Retires presentation before publishing the session outcome or permitting a renderer restart. */
    static void RetireEditorSessionPresentation(EditorPresentation &presentation, EditorSessionResult &session) {
        bool allowRestart = session.rendererRestart.has_value();
        session.healthy =
            RetireEditorPresentation(presentation.window, presentation.composition, presentation.textures, allowRestart) && session.healthy;
        if (!allowRestart)
            session.rendererRestart.reset();
    }

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
    /** @brief Parses the dedicated installed-child probe arguments before any application startup. */
    [[nodiscard]] static Result<std::optional<Application::Internal::OpenXRDesktopProbeTarget>> ParseDesktopXrProbe(
        std::vector<char *> &arguments) {
        namespace Wire = Application::Internal::OpenXRProbeWire;
        using Target = Application::Internal::OpenXRDesktopProbeTarget;
        using Outcome = Result<std::optional<Target>>;
        std::optional<Target> target;
        for (std::size_t index = 1; index < arguments.size(); ++index) {
            if (std::string_view{arguments[index]} != Wire::Command)
                continue;
            if (target || arguments.size() - index < 6)
                return Outcome::Failure(MakeError(XR::XRErrors::OperationInvalid, "Malformed XR process probe invocation."));
            const auto host = Wire::DesktopHost();
            if (host.empty() || std::string_view{arguments[index + 1]} != host || std::string_view{arguments[index + 2]} != Wire::Route)
                return Outcome::Failure(
                    MakeError(XR::XRErrors::OperationUnsupported, "XR process probe requires the current Desktop system-default route."));
            if (!Wire::ValidTargetLabel(arguments[index + 3]) || !Wire::ValidTargetLabel(arguments[index + 4]))
                return Outcome::Failure(MakeError(XR::XRErrors::OperationInvalid, "Invalid XR process probe runtime or HMD label."));
            const auto digest = ParseSha256(arguments[index + 5]);
            if (digest.HasError())
                return Outcome::Failure(
                    MakeError(XR::XRErrors::OperationInvalid, "XR process probe requires a canonical installation digest."));
            target = Target{host, arguments[index + 3], arguments[index + 4], digest.Value()};
            arguments.erase(arguments.begin() + static_cast<std::ptrdiff_t>(index),
                            arguments.begin() + static_cast<std::ptrdiff_t>(index + 6));
            --index;
        }
        return Outcome::Success(std::move(target));
    }

    /** @brief Maps stable owner errors onto the bounded Desktop probe wire vocabulary. */
    [[nodiscard]] static Application::Internal::OpenXRProbeWire::FailureReason DesktopProbeFailure(const Error &error) noexcept {
        using Application::Internal::IsOpenXRPackagedEvidenceStale;
        using Application::Internal::OpenXRProbeWire::FailureReason;
        using namespace XR::XRErrors;

        if (IsOpenXRPackagedEvidenceStale(error))
            return FailureReason::Stale;

        struct Mapping {
            const ErrorCodeDescriptor *error;
            FailureReason reason;
        };

        constexpr std::array routes{Mapping{&RuntimeRejected, FailureReason::RuntimeRejected},
                                    Mapping{&PermissionDenied, FailureReason::Permission},
                                    Mapping{&OperationUnsupported, FailureReason::Unsupported},
                                    Mapping{&SystemUnsupported, FailureReason::Unsupported},
                                    Mapping{&OperationInvalid, FailureReason::Invalid},
                                    Mapping{&LoaderPreflightInvalid, FailureReason::Invalid},
                                    Mapping{&CapacityExceeded, FailureReason::Capacity},
                                    Mapping{&OperationIncompatible, FailureReason::Renderer},
                                    Mapping{&XR::XRSessionErrors::SetupCleanupPending, FailureReason::Retirement}};
        const auto found = std::ranges::find_if(routes, [&](const Mapping &route) {
            return error.domain.Value() == route.error->domain.Value() && error.code.Value() == route.error->code.Value();
        });
        return found == routes.end() ? FailureReason::RuntimeUnavailable : found->reason;
    }

    /** @brief Writes a typed failure for the requested tuple without forwarding native or user text. */
    static void EmitDesktopProbeFailure(const Application::Internal::OpenXRDesktopProbeTarget &target,
                                        Application::Internal::OpenXRProbeWire::FailureReason reason) {
        namespace Wire = Application::Internal::OpenXRProbeWire;
        const auto install = FormatSha256(target.installDigest);
        const auto identity = FormatSha256(Wire::TargetDigest(target.runtimeName, target.systemName));
        std::fprintf(stdout, "%s %s %s %s %s %s %s %s\n", Wire::FailureRecord.data(), install.c_str(), Wire::DesktopHost().data(),
                     Wire::Route.data(), Wire::Renderer.data(), identity.c_str(), Wire::LocalConnection.data(),
                     Wire::FailureName(reason).data());
        std::fflush(stdout);
    }

    /** @brief Encodes only the sealed numeric display observation for the supervised Desktop probe. */
    static std::string DesktopProbeDisplayFacts(const Editor::EditorXrDisplayObservation &display) {
        namespace Wire = Application::Internal::OpenXRProbeWire;
        std::string facts = std::format("{}{}", Wire::DisplayField, display.refreshRateCount);
        for (const auto rate : std::span{display.refreshMilliHertz}.first(display.refreshRateCount))
            facts += std::format(",{}", rate);
        facts += std::format(",{}", display.viewCount);
        for (const auto &view : std::span{display.viewExtents}.first(display.viewCount))
            facts += std::format(",{},{}", view.width, view.height);
        return facts;
    }

    /** @brief Emits a finite process-scoped receipt after the real selected graphics/runtime owners drain. */
    [[nodiscard]] static int CompleteDesktopXrProbe(PreparedEditorStartup &startup, EditorPresentation &presentation,
                                                    const Application::Internal::OpenXRDesktopProbeTarget &target) {
        using namespace Application::Internal;
        std::optional<OpenXRPackagedPreflight> evidence;
        auto failure = OpenXRProbeWire::FailureReason::RuntimeUnavailable;
        if (startup.xrNative && startup.xrHost && startup.xrHost->bindings && presentation.composition.frontend) {
            const auto &renderer = presentation.composition.frontend->Capabilities().support;
            auto observed = startup.xrNative->ProbeDesktopTarget(*startup.xrHost->bindings, target, renderer);
            if (observed.HasValue())
                evidence.emplace(std::move(observed).Value());
            else
                failure = DesktopProbeFailure(observed.ErrorValue());
        }
        EditorSessionResult terminal{std::nullopt, true};
        RetireEditorSessionPresentation(presentation, terminal);
        RetireEditorXrStartup(startup);
        if (!terminal.healthy)
            failure = OpenXRProbeWire::FailureReason::Retirement;
        terminal.healthy = terminal.healthy && evidence.has_value();
        if (terminal.healthy) {
            const auto &observed = evidence->Compatibility();
            const auto digest = FormatSha256(observed.installDigest);
            const auto targetIdentity = FormatSha256(OpenXRProbeWire::TargetDigest(target.runtimeName, target.systemName));
            const auto &runtime = observed.runtimeVersion;
            const auto &graphics = observed.graphicsApi;
            static_assert(static_cast<unsigned>(OpenXRPackagedRoute::Count) == OpenXRProbeWire::PackagedRouteCount);
            static_assert((1U << static_cast<unsigned>(OpenXRPackagedRoute::Graphics)) == OpenXRProbeWire::GraphicsRouteBit);
            static_assert((1U << static_cast<unsigned>(OpenXRPackagedRoute::PlatformTime)) == OpenXRProbeWire::PlatformTimeRouteBit);
            unsigned admittedRoutes{};
            for (std::size_t index = 0; index < observed.extensionRoutes.size(); ++index) {
                using enum XR::OpenXRInternal::NativeExtensionState;
                const auto state = observed.extensionRoutes[index].state;
                if (state == Enabled || state == PromotedToCore)
                    admittedRoutes |= 1U << index;
            }
            // Closed vocabulary on the pipe. Native labels, paths and tracking data stay in the child.
            const auto displayFacts = DesktopProbeDisplayFacts(observed.display);
            terminal.healthy =
                std::fprintf(stdout, "%s %s %s %s %s %s %u %u %u %u %u %u %u %u %u %s\n", OpenXRProbeWire::DisplayRecord.data(),
                             digest.c_str(), observed.platform.operatingSystem.c_str(), OpenXRProbeWire::Route.data(),
                             OpenXRProbeWire::Renderer.data(), targetIdentity.c_str(), static_cast<unsigned>(runtime.major),
                             static_cast<unsigned>(runtime.minor), static_cast<unsigned>(runtime.patch),
                             static_cast<unsigned>(graphics.major), static_cast<unsigned>(graphics.minor),
                             static_cast<unsigned>(graphics.patch), static_cast<unsigned>(observed.referenceSpaceCount),
                             static_cast<unsigned>(observed.runtimeSwapchainFormatCount), admittedRoutes, displayFacts.c_str()) > 0 &&
                std::fflush(stdout) == 0;
        } else {
            EmitDesktopProbeFailure(target, failure);
        }
        return CompleteEditorSession(startup, terminal, nullptr);
    }
#endif

    // ── public entry ─────────────────────────────────────────────────────────

    /** @copydoc RunEditorGuiApp */
    int RunEditorGuiApp(const int argc, char **argv, const EditorUpdateHostServices *updateHost,
                        std::shared_ptr<const Render::IShaderCompilerAdapter> shaderCompiler,
                        std::shared_ptr<const Render::ShaderCompilerTargetDescriptor> uiPaintTarget, const EditorOpenXRHostServices *xrHost,
                        const Application::Internal::ShaderHotReloadHostConfiguration *shaderReload) {
        // ── Bootstrap logging before any subsystem ───────────────────────
        auto observabilitySession = InitializeEditorObservability();
        auto saveTelemetryResult = Runtime::SaveTelemetryRegistration::Create();
        if (saveTelemetryResult.HasError())
            return 1;
        auto saveTelemetry = std::move(saveTelemetryResult).Value();
        EditorTelemetry editorTelemetry = RegisterEditorTelemetry();
        auto structuredLogStore = std::make_shared<Log::StructuredLogStore>(4096U);
        Log::Logger::SetStructuredLogStore(structuredLogStore);
        BuildOutputStore buildOutputStore{2048U};
        const auto operationOwner = std::make_shared<OperationStore>(64U, 200U, std::make_shared<LoggingOperationHistorySink>());
        OperationStore &operationStore = *operationOwner;

        // Setup base MDC for the whole application run
        Log::LogContext appCtx("app", "horo-editor", "run_id", "1");

        Log::Logger::DumpStartupInfo();

        if (!MigrateStartupUserState()) {
            saveTelemetry.reset();
            Log::Logger::Shutdown();
            return 1;
        }

        auto captured = Application::Internal::CaptureEditorConsoleLaunch(std::span{argv, static_cast<std::size_t>(argc)});
        if (captured.HasError()) {
            LOG_CRITICAL("editor.startup", "Console arguments rejected: %s", captured.ErrorValue().message.c_str());
            return 1;
        }
        auto launch = std::move(captured).Value();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        const auto packageProbe = ParseDesktopXrProbe(launch.hostArguments);
        if (packageProbe.HasError())
            return 1;
#else
        if (std::ranges::any_of(launch.hostArguments, [](const char *argument) {
            return std::string_view{argument} == "--xr-package-probe";
        }))
            return 1;
#endif
        auto opts = ParseOptions(launch.hostArguments);
        auto gameplayPackages = Application::Internal::ParseApprovedGameplayPackageArguments(launch.hostArguments);
        if (gameplayPackages.HasError() || (gameplayPackages.Value() && (opts.projectRoot.empty() || opts.textPreview))) {
            const auto error = gameplayPackages.HasError()
                                   ? gameplayPackages.ErrorValue()
                                   : MakeError(Packages::PackageLifecycleErrors::InvalidCandidate,
                                               "Approved package modules require one explicit interactive --project.");
            LOG_ERROR("editor.packages", "%s: %s", error.code.Value().c_str(), error.message.c_str());
            return 1;
        }
        opts.gameplayPackages = std::move(gameplayPackages).Value();
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        if (packageProbe.Value() && (opts.textPreview || opts.xrSimulator))
            return 1;
#endif
        std::vector<RecentProjectEntry> recentProjects = LoadRecentProjectsFromDisk();
        WelcomeScreenController ctrl{recentProjects};
        auto vm = ctrl.BuildViewModel();

        if (opts.textPreview) {
            std::fputs(RenderWelcomeScreenText(vm).c_str(), stdout);
            return 0;
        }

        auto prepared = PrepareEditorStartup(std::move(opts), xrHost, launch.hostArguments, launch.console);
        if (!prepared) {
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (packageProbe.Value())
                EmitDesktopProbeFailure(*packageProbe.Value(), Application::Internal::OpenXRProbeWire::FailureReason::Startup);
#endif
            saveTelemetry.reset();
            Log::Logger::Shutdown();
            return 1;
        }

        if (auto xrPrepared = PrepareSelectedEditorXrStartup(*prepared); xrPrepared.HasError()) {
            LOG_CRITICAL("editor.xr", "%s", xrPrepared.ErrorValue().message.c_str());
            RetireEditorXrStartup(*prepared);
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (packageProbe.Value())
                EmitDesktopProbeFailure(*packageProbe.Value(), DesktopProbeFailure(xrPrepared.ErrorValue()));
#endif
            saveTelemetry.reset();
            Log::Logger::Shutdown();
            return 1;
        }
        auto presentation = StartEditorPresentation(*prepared);
        if (!presentation) {
            RetireEditorXrStartup(*prepared);
#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
            if (packageProbe.Value())
                EmitDesktopProbeFailure(*packageProbe.Value(), Application::Internal::OpenXRProbeWire::FailureReason::Renderer);
#endif
            saveTelemetry.reset();
            Log::Logger::Shutdown();
            return 1;
        }

#if defined(HORO_HAS_OPENXR_VULKAN_HOST)
        if (packageProbe.Value()) {
            saveTelemetry.reset();
            return CompleteDesktopXrProbe(*prepared, *presentation, *packageProbe.Value());
        }
#endif
        LOG_INFO("editor.startup", "Editor initialised with renderer '%s' — entering main loop", prepared->options.rendererBackend.c_str());

        EditorSessionResult session =
            RunEditorSession({*prepared, *presentation->window, ImGui::GetIO(), presentation->fonts, presentation->textures,
                              presentation->composition, editorTelemetry, *structuredLogStore, buildOutputStore, operationStore, updateHost,
                              std::move(shaderCompiler), std::move(uiPaintTarget), shaderReload, operationOwner});

        RetireEditorSessionPresentation(*presentation, session);
        RetireEditorXrStartup(*prepared);
        saveTelemetry.reset();
        return CompleteEditorSession(*prepared, session, argv[0]);
    }
}  // namespace Horo::Editor
