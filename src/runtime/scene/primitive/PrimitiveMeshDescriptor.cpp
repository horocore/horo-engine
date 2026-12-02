#include "Horo/Runtime/Scene/PrimitiveMeshDescriptor.h"

#include "PrimitiveMeshErrors.h"

#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>

namespace Horo::Runtime {
    namespace {
        constexpr std::uint32_t kMaximumSegments = 4096;
        constexpr std::size_t kMaximumVertices = 4U * 1024U * 1024U;
        constexpr std::size_t kMaximumIndices = 24U * 1024U * 1024U;

        /** @brief Checks the accepted domain for authored dimensions. */
        [[nodiscard]] bool PositiveFinite(const float value) noexcept {
            return std::isfinite(value) && value > 0.0F;
        }

        /** @brief Checks the exact output counts of a pole-capped mesh before allocation. */
        [[nodiscard]] Result<void> ValidateRingBudget(const std::size_t segments, const std::size_t rings) {
            const std::size_t vertices = 2 + rings * (segments + 1);
            const std::size_t indices = 6 * rings * segments;
            if (vertices > kMaximumVertices || indices > kMaximumIndices)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::CapacityExceeded, "Generated mesh exceeds the supported capacity."));
            return Result<void>::Success();
        }

        /** @brief Checks a box's three authored dimensions. */
        [[nodiscard]] Result<void> Validate(const BoxMeshParameters &box) {
            if (!PositiveFinite(box.size.x) || !PositiveFinite(box.size.y) || !PositiveFinite(box.size.z))
                return Result<void>::Failure(MakeError(PrimitiveErrors::InvalidSize, "Box size must be finite and positive."));
            return Result<void>::Success();
        }

        /** @brief Checks the sphere dimensions and exact UV-sphere mesh budget. */
        [[nodiscard]] Result<void> Validate(const SphereMeshParameters &sphere) {
            if (!PositiveFinite(sphere.radius))
                return Result<void>::Failure(MakeError(PrimitiveErrors::InvalidRadius, "Sphere radius must be finite and positive."));
            if (sphere.slices < 3 || sphere.stacks < 2)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::InvalidTessellation, "Sphere tessellation is below the supported minimum."));
            if (sphere.slices > kMaximumSegments || sphere.stacks > kMaximumSegments)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::CapacityExceeded, "Sphere tessellation exceeds the generation capacity."));
            return ValidateRingBudget(sphere.slices, sphere.stacks - 1);
        }

        /** @brief Checks the capsule dimensions and exact hemisphere mesh budget. */
        [[nodiscard]] Result<void> Validate(const CapsuleMeshParameters &capsule) {
            if (!PositiveFinite(capsule.radius) || !PositiveFinite(capsule.totalHeight))
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::InvalidDimensions, "Capsule dimensions must be finite and positive."));
            if (capsule.totalHeight < 2.0F * capsule.radius)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::InvalidCapsuleHeight, "Capsule total height cannot be smaller than its diameter."));
            if (capsule.radialSegments < 3 || capsule.hemisphereRings < 1)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::InvalidTessellation, "Capsule tessellation is below the supported minimum."));
            if (capsule.radialSegments > kMaximumSegments || capsule.hemisphereRings > kMaximumSegments)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::CapacityExceeded, "Capsule tessellation exceeds the generation capacity."));
            return ValidateRingBudget(capsule.radialSegments, 2U * capsule.hemisphereRings);
        }

        /** @brief Checks cylinder and cone parameters against their shared radial limits. */
        [[nodiscard]] Result<void> ValidateRadial(const float radius, const float height, const std::uint32_t segments,
                                                  const std::string_view shape) {
            if (!PositiveFinite(radius) || !PositiveFinite(height))
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::InvalidDimensions, std::string(shape) + " dimensions must be finite and positive."));
            if (segments < 3)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::InvalidTessellation, std::string(shape) + " tessellation is below the supported minimum."));
            if (segments > kMaximumSegments)
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::CapacityExceeded, std::string(shape) + " tessellation exceeds the generation capacity."));
            return Result<void>::Success();
        }

        /** @brief Checks cylinder dimensions and radial tessellation. */
        [[nodiscard]] Result<void> Validate(const CylinderMeshParameters &cylinder) {
            return ValidateRadial(cylinder.radius, cylinder.height, cylinder.radialSegments, "Cylinder");
        }

        /** @brief Checks cone dimensions and radial tessellation. */
        [[nodiscard]] Result<void> Validate(const ConeMeshParameters &cone) {
            return ValidateRadial(cone.radius, cone.height, cone.radialSegments, "Cone");
        }

        /** @brief Checks the two dimensions common to planes and quads. */
        [[nodiscard]] Result<void> ValidatePlanar(const Math::Vec2 size, const std::string_view shape) {
            if (!PositiveFinite(size.x) || !PositiveFinite(size.y))
                return Result<void>::Failure(
                    MakeError(PrimitiveErrors::InvalidSize, std::string(shape) + " size must be finite and positive."));
            return Result<void>::Success();
        }

        /** @brief Checks the authored plane size. */
        [[nodiscard]] Result<void> Validate(const PlaneMeshParameters &plane) {
            return ValidatePlanar(plane.size, "Plane");
        }

        /** @brief Checks the authored quad size. */
        [[nodiscard]] Result<void> Validate(const QuadMeshParameters &quad) {
            return ValidatePlanar(quad.size, "Quad");
        }

        /** @brief Verifies that the payload matches the requested primitive before checking its values. */
        template <typename Parameters>
        [[nodiscard]] Result<void> ValidatePayload(const PrimitiveMeshParameters &payload) {
            if (const auto *parameters = std::get_if<Parameters>(&payload))
                return Validate(*parameters);
            return Result<void>::Failure(
                MakeError(PrimitiveErrors::ParameterMismatch, "Primitive type and parameter payload do not match."));
        }
    }  // namespace

    /** @copydoc PrimitiveMeshDescriptor::Defaults */
    PrimitiveMeshDescriptor PrimitiveMeshDescriptor::Defaults(const PrimitiveMeshType type) noexcept {
        using enum PrimitiveMeshType;
        PrimitiveMeshDescriptor descriptor{.type = type};
        switch (type) {
            case Box:
                descriptor.parameters = BoxMeshParameters{};
                break;
            case Sphere:
                descriptor.parameters = SphereMeshParameters{};
                break;
            case Capsule:
                descriptor.parameters = CapsuleMeshParameters{};
                break;
            case Cylinder:
                descriptor.parameters = CylinderMeshParameters{};
                break;
            case Cone:
                descriptor.parameters = ConeMeshParameters{};
                break;
            case Plane:
                descriptor.parameters = PlaneMeshParameters{};
                break;
            case Quad:
                descriptor.parameters = QuadMeshParameters{};
                break;
        }
        return descriptor;
    }

    /** @copydoc ValidatePrimitiveMeshDescriptor */
    Result<void> ValidatePrimitiveMeshDescriptor(const PrimitiveMeshDescriptor &descriptor) {
        if (descriptor.version.value != 1)
            return Result<void>::Failure(
                MakeError(PrimitiveErrors::UnsupportedVersion, "Primitive mesh version is unsupported."));
        using enum PrimitiveMeshType;
        switch (descriptor.type) {
            case Box:
                return ValidatePayload<BoxMeshParameters>(descriptor.parameters);
            case Sphere:
                return ValidatePayload<SphereMeshParameters>(descriptor.parameters);
            case Capsule:
                return ValidatePayload<CapsuleMeshParameters>(descriptor.parameters);
            case Cylinder:
                return ValidatePayload<CylinderMeshParameters>(descriptor.parameters);
            case Cone:
                return ValidatePayload<ConeMeshParameters>(descriptor.parameters);
            case Plane:
                return ValidatePayload<PlaneMeshParameters>(descriptor.parameters);
            case Quad:
                return ValidatePayload<QuadMeshParameters>(descriptor.parameters);
        }
        return Result<void>::Failure(MakeError(PrimitiveErrors::ParameterMismatch, "Unknown primitive mesh type."));
    }
}  // namespace Horo::Runtime
