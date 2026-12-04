#pragma once

/** @file MaterialBinding.h
 * @brief Generic reflected material layouts, bounded resident tables and explicit fallback admission.
 */

#include "Horo/Runtime/Render/MaterialBindingBackend.h"
#include "Horo/Runtime/Render/MaterialBindingIdentity.h"
#include "Horo/Runtime/Render/RenderBackend.h"
#include "Horo/Runtime/Render/RenderMaterialRasterTypes.h"
#include "Horo/Runtime/Render/StandardPbrMaterial.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <variant>

namespace Horo::Render {
    /** @brief Borrowed flat material-pass sequence whose element may be incomplete while its enclosing pass is declared.
     * @details Stores only a pointer and count. It retains no objects, allocates nothing, and does not change the
     * canonical flat batch bounds or frame-completion ownership. Construct from a valid span/array whose storage
     * outlives synchronous admission. Iteration and standard-span conversion require a complete Pass type.
     * @tparam Pass Exact material-pass element type; this view is scoped to the two material batch contracts below.
     */
    template <class Pass> class RenderMaterialBorrowedBatch final {
    public:
        /** @brief Creates an empty non-owning sequence. */
        constexpr RenderMaterialBorrowedBatch() noexcept = default;

        /** @brief Borrows an exact const-compatible span after its element type is complete.
         * @tparam U Source element. @tparam Extent Source span extent. @param passes Valid borrowed source sequence.
         */
        template <class U, std::size_t Extent>
            requires std::is_convertible_v<U (*)[], const Pass (*)[]>
        constexpr RenderMaterialBorrowedBatch(std::span<U, Extent> passes) noexcept : data_(passes.data()), size_(passes.size()) {}

        /** @brief Borrows an exact const-compatible fixed array.
         * @tparam U Source element. @tparam Extent Array size. @param passes Borrowed source array.
         */
        template <class U, std::size_t Extent>
            requires std::is_convertible_v<const U (*)[], const Pass (*)[]>
        constexpr RenderMaterialBorrowedBatch(const std::array<U, Extent> &passes) noexcept : data_(passes.data()), size_(Extent) {}

        /** @brief Borrows an exact const-compatible native array.
         * @tparam U Source element. @tparam Extent Array size. @param passes Borrowed source array.
         */
        template <class U, std::size_t Extent>
            requires std::is_convertible_v<U (*)[], const Pass (*)[]>
        constexpr RenderMaterialBorrowedBatch(U (&passes)[Extent]) noexcept : data_(passes), size_(Extent) {}

        /** @brief Returns the borrowed first-element pointer. @return Pointer, including null for the default empty sequence. */
        [[nodiscard]] constexpr const Pass *data() const noexcept {
            return data_;
        }

        /** @brief Returns the borrowed element count. @return Number of elements, without claiming batch admission. */
        [[nodiscard]] constexpr std::size_t size() const noexcept {
            return size_;
        }

        /** @brief Tests whether the borrowed sequence is empty. @return True exactly when the count is zero. */
        [[nodiscard]] constexpr bool empty() const noexcept {
            return size_ == 0;
        }

        /** @brief Begins readonly iteration after Pass is complete. @return First-element iterator. */
        [[nodiscard]] constexpr const Pass *begin() const noexcept {
            return data_;
        }

        /** @brief Ends readonly iteration after Pass is complete. @return Past-the-end iterator. */
        [[nodiscard]] constexpr const Pass *end() const noexcept {
            return size_ == 0 ? data_ : data_ + size_;
        }

        /** @brief Borrows one admitted element after Pass is complete. @param index Index strictly below size(). @return Element reference.
         */
        [[nodiscard]] constexpr const Pass &operator[](std::size_t index) const noexcept {
            return data_[index];
        }

    private:
        const Pass *data_{};
        std::size_t size_{};
    };

    /** @brief Exact buffer generation and admitted byte range. */
    struct MaterialBufferBinding {
        RenderBufferHandle buffer;
        std::size_t offset{0};
        std::size_t byteCount{0};
    };

    /** @brief Owned reflected parameter block; native packing is fixed by final-artifact reflection. */
    struct MaterialParameterBinding {
        std::vector<std::byte> bytes;
    };

    /** @brief Borrowed typed components for one reflected parameter, in array-major then row-major order.
     * @details A matrix component at (array, row, column) is read at
     * ((array * rows + row) * columns + column). Final-artifact reflection alone selects native
     * matrix order, strides and offsets. Bool values are encoded as 32-bit zero or one. */
    struct MaterialParameterValue {
        ShaderParameterId parameter;
        std::variant<std::span<const float>, std::span<const std::int32_t>, std::span<const std::uint32_t>, std::span<const bool>>
            components;
    };

    /** @brief One generic logical resource; concrete API objects never cross this boundary. */
    using MaterialBindingValue =
        std::variant<MaterialParameterBinding, MaterialBufferBinding, RenderTextureViewHandle, RenderSamplerHandle>;

    /** @brief Exactly one element of an active reflected resource array. */
    struct MaterialResourceBinding {
        ShaderBindingId binding;
        std::uint32_t arrayElement{0};
        MaterialBindingValue value;
    };

    /** @brief Owned canonical layout consumed unchanged by a selected renderer adapter. */
    struct MaterialBindingLayout {
        ShaderTargetBackend backend{ShaderTargetBackend::Null};
        ShaderInterfaceCompatibilityId shaderInterface;
        std::vector<ShaderReflectedBinding> resources;
        std::vector<ShaderTargetBindingMapEntry> targetBindings;
        std::vector<ShaderReflectedParameter> parameters;
    };

    /** @brief Finite bounds covering current and consumer-retained material generations together. */
    struct MaterialBindingLimits {
        std::size_t maximumGenerations{1024};
        std::size_t maximumResources{128};
        std::size_t maximumParameterBytes{64U * 1024U};
        std::size_t maximumRetainedParameterBytes{16U * 1024U * 1024U};
        /** @brief Validates finite bounds within fixed hard ceilings. @return True for admissible limits. */
        [[nodiscard]] bool IsValid() const noexcept;
    };

    /** @brief Complete admitted material input; no source compilation or variant selection occurs here. */
    struct MaterialBindingDescriptor {
        MaterialRuntimeId material;
        std::uint64_t revision{0};
        RenderPipelineHandle pipeline;
        MaterialBindingLayout layout;
        std::vector<MaterialResourceBinding> resources;
        bool required{true};
        std::optional<MaterialBindingGenerationId> authoredFallback;
    };

    /** @brief Immutable consumer lease retaining both descriptor storage and native resource pins. */
    class ResidentMaterialBinding final {
        struct Storage;

        class ConstructionKey {
            ConstructionKey() = default;
            friend class MaterialBindingTable;
        };

    public:
        /** @brief Constructs table-prepared storage; only the owning table can issue the key.
         * @param storage Owned prevalidated generation storage. @param key Table-only construction authority. */
        ResidentMaterialBinding(std::unique_ptr<Storage> storage, ConstructionKey key) noexcept;
        /** @brief Returns the exact generation. @return Stable identity for this lease lifetime. */
        [[nodiscard]] MaterialBindingGenerationId Id() const noexcept;
        /** @brief Returns owned logical bindings. @return Borrowed immutable descriptor valid for the lease lifetime. */
        [[nodiscard]] const MaterialBindingDescriptor &Descriptor() const noexcept;
        /** @brief Borrows the renderer-owned adapter lease. @return Native adapter interface, never a native API handle. */
        [[nodiscard]] const IResidentMaterialBinding &BackendBinding() const noexcept;
        ~ResidentMaterialBinding();

    private:
        friend class MaterialBindingTable;
        std::unique_ptr<Storage> storage_;
    };

    /** @brief One immutable material generation applied to an exact ready MeshVertex triangle mesh. */
    struct RenderMaterialDraw {
        RenderMeshHandle mesh;
        std::shared_ptr<const ResidentMaterialBinding> material;
    };

    /** @brief Bounded explicit native material consumer; no compilation, resource creation or variant selection occurs in-frame. */
    struct RenderMaterialPass {
        static constexpr std::size_t MaximumDraws = MaximumMaterialRasterDraws;
        static constexpr std::size_t MaximumPasses = 5;
        static constexpr std::size_t MaximumBatchDraws = MaximumDraws * MaximumPasses;
        RenderTargetHandle target;
        FramebufferExtent extent;
        PrimaryOutputAttachment color;
        std::optional<float> depthClear{1.0F}; /**< Null means preserve depth; a value requests an explicit depth clear. */
        std::span<const RenderMaterialDraw> draws;
        std::optional<RenderQueueSubmission>
            submission;   /**< Explicit frontend order/timeline; required by Vulkan, borrowed waits copied at admission. */
        bool depthOnly{}; /**< Requires a depth attachment and no color pipeline/attachment. */
        std::optional<RenderMaterialRegion> region; /**< Raster viewport/scissor; attachment clears still cover the complete atlas. */
        RenderMaterialBorrowedBatch<RenderMaterialPass>
            precedingPasses; /**< At most four flat ordered passes sharing this submission and lease. */
    };

    /** @brief Synchronously borrowed resolved mesh and native adapter, retained by the submitted-frame lease. */
    struct RenderMaterialDrawInstance {
        std::uint64_t mesh{0};
        const IResidentMaterialBinding *material{nullptr};
    };

    /** @brief Selected-backend consumer request sharing the existing exact frame-completion ownership authority. */
    struct RenderMaterialExecutionRequest {
        FrameToken frame;
        std::uint64_t target{0};
        FramebufferExtent extent;
        PrimaryOutputAttachment color;
        std::optional<float> depthClear;
        std::span<const RenderMaterialDrawInstance> draws;
        IRenderGraphResourceLease *lease{nullptr};
        RenderGraphLeaseTransfer *transfer{nullptr};
        std::optional<RenderQueueSubmission> submission;
        bool depthOnly{};
        std::optional<RenderMaterialRegion> region;
        RenderMaterialBorrowedBatch<RenderMaterialExecutionRequest> precedingPasses;
    };

    /** @brief Visible admission outcome; an authored fallback carries the exact unsupported cause. */
    struct MaterialBindingSelection {
        MaterialBindingGenerationId binding;
        bool usedFallback{false};
        std::optional<Error> fallbackReason;
    };

    /** @brief Bounded accounting includes released generations still held by consumers. */
    struct MaterialBindingSnapshot {
        std::size_t retainedGenerations{0};
        std::size_t retainedParameterBytes{0};
        bool accepting{false};
    };

    /**
     * @brief Render-owner table with immutable generation leases and atomic preparation.
     * @details All methods, acquired lease destruction and table destruction run on the creating thread.
     * Publish performs load-time allocation only. Acquire performs bounded lookup without allocation/native work.
     * Failed publication preserves every current generation. Release/Shutdown stop table discovery while existing
     * consumers retain their exact data and native pins. Backend/registry lifetime must exceed all acquired leases.
     */
    class MaterialBindingTable final {
        class Impl;

        class ConstructionKey {
            ConstructionKey() = default;
            friend class MaterialBindingTable;
        };

    public:
        /** @brief Constructs factory-prepared state; only Create can issue the key.
         * @param implementation Owned validated table state. @param key Factory-only construction authority. */
        MaterialBindingTable(std::unique_ptr<Impl> implementation, ConstructionKey key) noexcept;
        /** @brief Creates a finite table. @param owner Frontend incarnation. @param backend Borrowed selected adapter.
         * @param limits Shared live/retained storage bounds. @return Owned table or typed configuration/allocation failure. */
        [[nodiscard]] static Result<std::unique_ptr<MaterialBindingTable>> Create(RenderResourceOwnerId owner,
                                                                                  IMaterialBindingBackend &backend,
                                                                                  const MaterialBindingLimits &limits = {});
        ~MaterialBindingTable();
        MaterialBindingTable(const MaterialBindingTable &) = delete;
        MaterialBindingTable &operator=(const MaterialBindingTable &) = delete;
        /** @brief Atomically realizes one generation or selects its explicit compatible optional fallback.
         * @param descriptor Owned exact cooked material input. @return Generation or typed failure, with no partial publication. */
        [[nodiscard]] Result<MaterialBindingSelection> Publish(MaterialBindingDescriptor descriptor);
        /** @brief Acquires an exact immutable generation. @param binding Exact table identity.
         * @return Owning lease or typed stale/closed/thread failure. */
        [[nodiscard]] Result<std::shared_ptr<const ResidentMaterialBinding>> Acquire(MaterialBindingGenerationId binding) const;
        /** @brief Removes a generation from discovery without invalidating consumer leases.
         * @param binding Exact current table identity. @return Success or typed identity/thread failure. */
        [[nodiscard]] Result<void> Release(MaterialBindingGenerationId binding);
        /** @brief Reports retained budgets. @return Coherent owner-thread snapshot. */
        [[nodiscard]] MaterialBindingSnapshot Snapshot() const noexcept;
        /** @brief Stops admission and removes table references; consumer leases remain valid. @return Success or wrong-thread failure. */
        [[nodiscard]] Result<void> Shutdown();

    private:
        /** @brief Publishes prevalidated prepared storage after adapter realization succeeds. */
        [[nodiscard]] Result<MaterialBindingSelection> Commit(MaterialBindingDescriptor descriptor,
                                                              std::unique_ptr<IResidentMaterialBinding> native, std::size_t parameterBytes);
        std::unique_ptr<Impl> implementation_;
    };

    /** @brief Normalizes validated final-artifact reflection into one owned generic binding layout.
     * @param reflection Exact cooked target reflection. @param limits Finite layout bounds.
     * @return Canonical layout or typed invalid/unsupported/allocation failure. */
    [[nodiscard]] Result<MaterialBindingLayout> PrepareMaterialBindingLayout(const NormalizedShaderReflection &reflection,
                                                                             const MaterialBindingLimits &limits = {});
    /** @brief Computes the required byte extent of one reflected uniform block without backend-specific rounding.
     * @param layout Canonical final-artifact layout. @param binding Active uniform resource.
     * @param limits Finite layout/packing bounds. @return Required extent or typed invalid descriptor failure. */
    [[nodiscard]] Result<std::size_t> ComputeMaterialParameterBufferByteSize(const MaterialBindingLayout &layout, ShaderBindingId binding,
                                                                             const MaterialBindingLimits &limits = {});
    /** @brief Packs a complete typed uniform block using the canonical reflected matrix/array ABI.
     * @details Load-time operation. Every active parameter of the selected binding must occur exactly once.
     * Rejects unknown/duplicate values, mismatched scalar types or counts, overlapping occupied bytes and
     * invalid packing. Padding bytes are zero. Inputs are borrowed only until this call returns.
     * @param layout Canonical final-artifact layout. @param binding Active uniform resource.
     * @param values Complete typed parameter values. @param limits Finite layout/packing bounds.
     * @return Owned packed bytes or typed invalid descriptor/allocation failure. */
    [[nodiscard]] Result<MaterialParameterBinding> PackMaterialParameterBinding(const MaterialBindingLayout &layout,
                                                                                ShaderBindingId binding,
                                                                                std::span<const MaterialParameterValue> values,
                                                                                const MaterialBindingLimits &limits = {});
    /** @brief Packs a complete uniform block into caller-owned bounded storage using the SAME canonical ABI.
     * @param layout Canonical final-artifact layout. @param binding Active uniform resource.
     * @param values Complete typed borrowed values, disjoint from destination storage.
     * @param destination Owner-retained byte storage; no pointer alignment beyond byte alignment is required.
     * @param limits Finite layout/packing bounds, including the hard 64 KiB block ceiling.
     * @return Required/written prefix size or the original typed invalid descriptor error.
     * @post Size, scalar types/counts, reflected bounds, occupied-byte overlap and input aliasing are validated BEFORE
     * any destination write. Failure preserves every byte. Success zeroes padding in the required prefix and leaves
     * any suffix unchanged. Success allocates no memory, performs no native work and borrows nothing after return.
     * @pre Owner retains the populated bytes through the actual upload/record operation; no concurrent mutation.
     */
    [[nodiscard]] Result<std::size_t> PackMaterialParameterBinding(const MaterialBindingLayout &layout, ShaderBindingId binding,
                                                                   std::span<const MaterialParameterValue> values,
                                                                   std::span<std::byte> destination,
                                                                   const MaterialBindingLimits &limits = {});
    /** @brief Validates logical resource membership, packing, arrays and frontend ownership before realization.
     * @param descriptor Exact material input. @param owner Owning frontend. @param limits Finite input bounds.
     * @return Parameter byte charge or typed validation failure. */
    [[nodiscard]] Result<std::size_t> ValidateMaterialBindingDescriptor(const MaterialBindingDescriptor &descriptor,
                                                                        RenderResourceOwnerId owner,
                                                                        const MaterialBindingLimits &limits = {});
}  // namespace Horo::Render
