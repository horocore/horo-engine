/** @file
 * @brief OpenGL material and pipeline fixtures for VFX frame and draw admission tests.
 */
namespace {
    PipelineFixture PrepareVfxPipeline(RenderFrontend &frontend, const RenderGraphicsPipelineState &state = {}) {
        const ShaderTargetRequirement target{.backend = ShaderTargetBackend::OpenGL,
                                             .payloadFormat = ShaderPayloadFormat::Glsl410,
                                             .descriptorVersion = 1,
                                             .interfaceSchemaVersion = 1,
                                             .maximumBindings = 16,
                                             .maximumInlineConstantBytes = 128};
        ShaderManifest manifest{.schemaVersion = 1,
                                .sourceIdentity = "tests/vfx-frame.hlsl",
                                .sourceRevision = 1,
                                .entryPoints = {{ShaderStage::Vertex, "VertexMain"}, {ShaderStage::Fragment, "FragmentMain"}},
                                .bindings = {{{1},
                                              ShaderResourceKind::UniformBuffer,
                                              ShaderResourceAccess::ReadOnly,
                                              1,
                                              ShaderStageVisibility::Vertex}},
                                .parameters = {{{1}, {1}, ShaderValueType::Float32, 4, 4, 128},
                                               {{2}, {1}, ShaderValueType::Float32, 1, 4, 128}},
                                .targets = {target}};
        auto reflection = MaterialReflection();
        reflection.bindings = {
            {{1}, ShaderResourceKind::UniformBuffer, ShaderResourceAccess::ReadOnly, 1, ShaderStageVisibility::Vertex, true}};
        reflection.parameters = {{{1}, {1}, ShaderValueType::Float32, 4, 4, 128, 0, 64, 16, true, true},
                                 {{2}, {1}, ShaderValueType::Float32, 1, 4, 128, 8192, 16, 0, false, true}};
        reflection.targetBindings = {{{1}, 0, 0, 0, "VfxInstances", {}, true}};
        constexpr std::string_view vertex =
            "#version 410 core\nlayout(location=0) in vec3 Position;out vec2 UV;layout(std140) uniform VfxInstances{"
            "mat4 ClipFromLocal[128];vec4 InstanceColor[128];};void main(){UV=InstanceColor[gl_InstanceID].xy;"
            "gl_Position=ClipFromLocal[gl_InstanceID]*vec4(Position,1);}";
        constexpr std::string_view fragment =
            "#version 410 core\nin vec2 UV;layout(location=0) out vec4 Color;void main(){Color=vec4(UV,0,1);}";
        return PreparePipelineSources(frontend, target, manifest, reflection, vertex, fragment, state);
    }

    struct VfxMaterialFixture final {
        PipelineFixture pipeline;
        RenderBufferHandle buffer;
        std::unique_ptr<MaterialBindingTable> table;
        std::shared_ptr<const ResidentMaterialBinding> material;
    };

    VfxMaterialFixture PrepareVfxMaterial(RenderFrontend &frontend, const RenderGraphicsPipelineState &state = {}) {
        native.uniformBytes = sizeof(VfxDrawUniformBlock);
        auto pipeline = PrepareVfxPipeline(frontend, state);
        const auto buffer = frontend.CreateBuffer({.byteSize = native.uniformBytes,
                                                   .usage = RenderBufferUsage::Uniform,
                                                   .access = RenderBufferAccess::HostVisible},
                                                  {});
        REQUIRE(buffer.HasValue());
        REQUIRE(frontend.ProcessResourceRequests().HasValue());
        auto table = MaterialBindingTable::Create(pipeline.pipeline.owner, frontend);
        REQUIRE(table.HasValue());
        MaterialBindingDescriptor material{.material = MaterialRuntimeId{27},
                                           .revision = 1,
                                           .pipeline = pipeline.pipeline,
                                           .layout = pipeline.layout,
                                           .resources = {{{1}, 0, MaterialBufferBinding{buffer.Value().handle, 0, native.uniformBytes}}}};
        const auto generation = table.Value()->Publish(std::move(material));
        REQUIRE(generation.HasValue());
        auto acquired = table.Value()->Acquire(generation.Value().binding);
        REQUIRE(acquired.HasValue());
        return {std::move(pipeline), buffer.Value().handle, std::move(table).Value(), std::move(acquired).Value()};
    }
}  // namespace
