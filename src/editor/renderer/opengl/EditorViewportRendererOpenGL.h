#pragma once

#include "EditorViewportForwardLighting.h"
#include "EditorViewportShaderParameters.h"
#include "editor/renderer/EditorViewportRenderer.h"
#include "editor/renderer/EditorViewportResources.h"
#include "editor/renderer/opengl/OpenGLViewportResourceBridge.h"

#include <memory>
#include <optional>

namespace Horo::Editor {
    class OpenGLViewportImageCapture;

    /** @brief OpenGL editor adapter that renders backend-neutral editor scene instances into an offscreen target. */
    class EditorViewportRendererOpenGL final : public IEditorViewportRenderer, public Render::IShaderHotReloadTarget {
    public:
        /** @brief Borrows the frontend that owns every generic viewport resource. */
        explicit EditorViewportRendererOpenGL(Render::RenderFrontend &frontend) noexcept;
        ~EditorViewportRendererOpenGL() override;

        EditorViewportRendererOpenGL(const EditorViewportRendererOpenGL &) = delete;
        EditorViewportRendererOpenGL &operator=(const EditorViewportRendererOpenGL &) = delete;

        /** @brief Creates shader, geometry, and offscreen target state in the current OpenGL context. */
        [[nodiscard]] Result<void> Initialize();
        [[nodiscard]] Result<std::uint64_t> RequestImageCapture(EditorViewportImageRegion region,
                                                                std::function<bool()> authorized) override;
        [[nodiscard]] std::optional<EditorViewportImageSnapshot> ReadImageCapture(std::uint64_t id) override;
        bool CancelImageCapture(std::uint64_t id) noexcept override;
        [[nodiscard]] Result<void> EnableCameraCrossFade() override;
        [[nodiscard]] EditorViewportCrossFadeCapacity CameraCrossFadeCapacity() const noexcept override;
        [[nodiscard]] Result<void> PrepareCameraCrossFadeFrame(const std::optional<EditorViewportCameraCrossFade> &crossFade) override;

        /** @brief Releases all OpenGL objects; repeated calls are safe. */
        void Shutdown() noexcept;
        [[nodiscard]] Result<Render::ShaderHotReloadTargetState> CaptureState() const override;
        [[nodiscard]] Result<std::unique_ptr<Render::IShaderHotReloadCandidate>> Prepare(
            std::span<const Render::ShaderHotReloadProgramView> programs, Render::ShaderHotReloadTargetState expected,
            const CancellationToken &cancellation = {}) override;
        [[nodiscard]] Result<Render::ShaderHotReloadTargetState> Adopt(std::unique_ptr<Render::IShaderHotReloadCandidate> candidate,
                                                                       Render::ShaderHotReloadTargetState expected) override;

        [[nodiscard]] Result<void> ExecutePreparedFrame(Render::RenderFrameScope &frame,
                                                        std::span<const Render::RenderPassDescriptor> passes) override;
        void RequestExtent(EditorViewportExtent extent) noexcept override;
        [[nodiscard]] Result<void> RequestLightingProfile(const EditorViewportLightingProfile &profile,
                                                          const Render::LightPreparationSelection &selection) override;
        [[nodiscard]] EditorViewportLightingDiagnostics LightingDiagnostics() const noexcept override;
        /** @copydoc IEditorViewportRenderer::PrepareLightingFrame */
        [[nodiscard]] Result<void> PrepareLightingFrame(const Render::StaticMeshPassDescriptor &pass, Render::RenderViewId view) override;

        [[nodiscard]] Result<void> RequestDirectionalShadowProfile(const Render::DirectionalShadowProfile &profile) override;

        void RequestGrid(const EditorViewportGridOptions &options) noexcept override;

        /** @copydoc IEditorViewportRenderer::RequestDaylightSky */
        void RequestDaylightSky(bool enabled) noexcept override {
            daylightSky_ = enabled;
        }

        /** @copydoc IEditorViewportRenderer::RequestSurfacePaint */
        void RequestSurfacePaint(std::span<const EditorViewportSurfacePaint> paint) noexcept override {
            pendingPaint_ = paint;
        }

        void RequestLightVisualizer(const EditorViewportLightVisualizerOptions &options) noexcept override;
        [[nodiscard]] EditorViewportExtent RequestedExtent() const noexcept override;
        [[nodiscard]] Math::ClipDepthRange ClipDepthRange() const noexcept override;
        [[nodiscard]] Result<void> ExecuteStaticMeshPass(const Render::StaticMeshPassDescriptor &descriptor) override;
        [[nodiscard]] Result<std::optional<Render::RenderTargetHandle>> PrepareResources(Render::RenderFrontend &frontend,
                                                                                         const Render::RenderSceneView &scene) override;
        [[nodiscard]] EditorViewportTextureView TextureView() const noexcept override;
        [[nodiscard]] bool IsReady() const noexcept override;

    private:
        struct ProgramGeneration;

        struct PreparedCrossFade final {
            EditorViewportCameraCrossFade camera;
            Render::RenderTargetHandle target;
        };

        [[nodiscard]] Result<void> CreateGridGeometry();
        [[nodiscard]] Result<void> PrepareDrawLighting(const Render::RenderSceneView &scene,
                                                       const Render::RenderStaticMeshInstance &instance);
        [[nodiscard]] Result<void> CreateReloadUniformBuffer(ProgramGeneration &candidate, std::size_t role, std::uint32_t program);

        [[nodiscard]] Result<void> CreateReloadProgram(ProgramGeneration &candidate, std::size_t role,
                                                       const Render::ShaderHotReloadProgramView &view);
        [[nodiscard]] Result<void> UploadReload(std::size_t role, std::span<const std::byte> bytes) const;
        [[nodiscard]] Result<void> UploadReloadGrid(const Math::Mat4 &mvp, Math::Vec3 color) const;

        [[nodiscard]] Result<void> CreateProgram(ProgramGeneration &candidate);
        [[nodiscard]] Result<void> CreateShadowProgram(ProgramGeneration &candidate) const;
        void AdoptProgram(ProgramGeneration &candidate) noexcept;
        [[nodiscard]] Result<void> ValidatePassRequest(const Render::StaticMeshPassDescriptor &descriptor,
                                                       EditorViewportExtent requestedExtent) const;
        using SurfacePaint = std::span<const EditorViewportSurfacePaint>;
        [[nodiscard]] Result<void> RenderViewportPass(const Render::StaticMeshPassDescriptor &descriptor,
                                                      const std::optional<EditorViewportDirectionalShadowView> &shadow, float aspect,
                                                      Render::RenderTargetHandle target, SurfacePaint paint, bool overlays = true);
        [[nodiscard]] Result<void> RenderCameraCrossFadeSource(const Render::StaticMeshPassDescriptor &descriptor,
                                                               const EditorViewportCameraCrossFade &crossFade, float aspect,
                                                               SurfacePaint paint);
        /** @brief Resolves the paired scene into the output, optionally blending over a resolved source camera. */
        [[nodiscard]] Result<void> ResolveSceneEdges(float weight) const;
        [[nodiscard]] Result<void> DrawShadowCascade(const Render::RenderSceneView &scene, const Render::DirectionalShadowFrame &frame,
                                                     std::size_t cascade) const;
        [[nodiscard]] Result<void> DrawDirectionalShadowMap(const Render::RenderSceneView &scene,
                                                            const EditorViewportDirectionalShadowView &shadow);
        [[nodiscard]] Result<void> DrawSceneMeshes(const Render::RenderSceneView &scene, float aspect, SurfacePaint paint);
        [[nodiscard]] Result<void> DrawGrid(const Render::RenderCameraView &camera, float aspect, float viewportHeightPixels) const;
        [[nodiscard]] Result<void> DrawLightVisualizer(const Render::RenderCameraView &camera, float aspect);
        void UploadLighting(const Render::RenderSceneView &scene, const std::optional<EditorViewportDirectionalShadowView> &shadow) const;

        struct UniformLocations {
            std::int32_t mvp{-1};
            std::int32_t model{-1};
            std::int32_t cameraPosition{-1};
            std::int32_t lightCount{-1};
            std::int32_t lightPositionKind{-1};
            std::int32_t lightDirectionRange{-1};
            std::int32_t lightColorIntensity{-1};
            std::int32_t lightCone{-1};
            std::int32_t shadowViewProjection{-1};
            std::int32_t shadowMap{-1};
            std::int32_t shadowEnabled{-1};
            std::int32_t shadowLightIndex{-1};
            std::int32_t shadowMvp{-1};
            std::int32_t shadowCascadeCount{-1};
            std::int32_t cascadeSplits{-1};
            std::int32_t atlasRects{-1};
            std::int32_t cameraForward{-1};
            std::int32_t shadowTexel{-1};
            std::int32_t shadowBiasFilter{-1};
            std::int32_t selectionColor{-1};
            std::int32_t selectionStrength{-1};
            std::int32_t baseColor{-1};
            std::int32_t daylight{-1};
            std::int32_t tiledFloor{-1};
        };

        [[nodiscard]] Result<void> LoadUniformLocations(ProgramGeneration &candidate) const;

        EditorViewportForwardLighting forwardLighting_;
        std::optional<Render::DirectionalShadowFrame> frameShadow_;
        Render::DirectionalShadowCacheState shadowCache_;
        std::uint64_t shadowProgramGeneration_{};
        std::uint64_t liveGeneration_{};
        std::uint32_t gridProgram_{};
        /** @brief Draws the distant cloud layer at clear depth without modifying scene depth. */
        void DrawDaylightSky(const Render::StaticMeshPassDescriptor &pass, float aspect) const;
        std::uint32_t skyProgram_{};
        std::array<int, 5> skyLocations_{};
        bool daylightSky_{};
        SurfacePaint pendingPaint_;
        std::array<std::uint32_t, 3> reloadBuffers_{};
        std::array<std::uint32_t, 3> reloadBufferSlots_{};
        std::uint32_t reloadTextureUnit_{7};
        std::array<std::size_t, 3> reloadBufferBytes_{};
        std::array<Render::MaterialBindingLayout, 3> reloadLayouts_;
        bool reflectedProgram_{};
        EditorViewportShaderParameters reloadParameters_;
        std::uint32_t program_{0};
        std::uint32_t shadowProgram_{0};
        bool crossFadeEnabled_{};
        std::uint32_t edgeProgram_{};
        std::uint64_t crossFadeGeneration_{};
        std::optional<PreparedCrossFade> preparedCrossFade_;
        std::uint32_t gridVertexArray_{0};
        std::uint32_t gridVertexBuffer_{0};
        Render::RenderBufferHandle gridVertexBufferHandle_;
        Render::RenderFrontend *frontend_{nullptr};
        EditorViewportResources resources_;
        std::unique_ptr<OpenGLViewportImageCapture> imageCapture_;
        UniformLocations uniforms_{};
        EditorViewportExtent requestedExtent_{};
        EditorViewportGridOptions gridOptions_{};
        EditorViewportLightVisualizerOptions lightVisualizerOptions_{};
        bool initialized_{false};
    };

}  // namespace Horo::Editor
