#include "Horo/Runtime/Scene/PrimitiveMesh.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <optional>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Render;
    using namespace Horo::Runtime;

    void ValidateMesh(const MeshData &mesh) {
        REQUIRE((mesh.IsValid()));
        for (const MeshVertex &vertex : mesh.vertices) {
            REQUIRE((Math::NearlyEqual(Math::Length(vertex.normal), 1.0F, 0.0002F)));
            REQUIRE((vertex.uv.x >= 0.0F && vertex.uv.x <= 1.0F));
            REQUIRE((vertex.uv.y >= 0.0F && vertex.uv.y <= 1.0F));
        }
        for (std::size_t index = 0; index < mesh.indices.size(); index += 3) {
            const MeshVertex &a = mesh.vertices[mesh.indices[index]];
            const MeshVertex &b = mesh.vertices[mesh.indices[index + 1]];
            const MeshVertex &c = mesh.vertices[mesh.indices[index + 2]];
            const Math::Vec3 face = Math::Cross(b.position - a.position, c.position - a.position);
            REQUIRE((Math::Length(face) > Math::DefaultEpsilon));
            const Math::Vec3 expected = a.normal + b.normal + c.normal;
            REQUIRE((Math::Dot(face, expected) > -0.00001F));
        }
    }

    TEST_CASE("Every Built In Generates Deterministically With Documented Bounds", "[unit][runtime][scene]") {
        constexpr std::array types{PrimitiveMeshType::Box,      PrimitiveMeshType::Sphere, PrimitiveMeshType::Capsule,
                                   PrimitiveMeshType::Cylinder, PrimitiveMeshType::Cone,   PrimitiveMeshType::Plane,
                                   PrimitiveMeshType::Quad};
        for (const PrimitiveMeshType type : types) {
            const PrimitiveMeshDescriptor descriptor = PrimitiveMeshDescriptor::Defaults(type);
            REQUIRE(ValidatePrimitiveMeshDescriptor(descriptor).HasValue());
            const Result<MeshData> first = PrimitiveMeshGenerator::Generate(descriptor);
            const Result<MeshData> second = PrimitiveMeshGenerator::Generate(descriptor);
            REQUIRE((first.HasValue() && second.HasValue()));
            ValidateMesh(first.Value());
            REQUIRE((first.Value().vertices == second.Value().vertices));
            REQUIRE((first.Value().indices == second.Value().indices));
            REQUIRE((Math::NearlyEqual(first.Value().localBounds.minimum, second.Value().localBounds.minimum)));
            REQUIRE((Math::NearlyEqual(first.Value().localBounds.maximum, second.Value().localBounds.maximum)));
        }

        const auto box = PrimitiveMeshGenerator::Generate(PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Box));
        REQUIRE((Math::NearlyEqual(box.Value().localBounds.minimum, {-0.5F, -0.5F, -0.5F})));
        REQUIRE((Math::NearlyEqual(box.Value().localBounds.maximum, {0.5F, 0.5F, 0.5F})));
        const auto capsule = PrimitiveMeshGenerator::Generate(PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Capsule));
        REQUIRE((Math::NearlyEqual(capsule.Value().localBounds.minimum.y, -1.0F)));
        REQUIRE((Math::NearlyEqual(capsule.Value().localBounds.maximum.y, 1.0F)));
        const auto cone = PrimitiveMeshGenerator::Generate(PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Cone));
        REQUIRE((Math::NearlyEqual(cone.Value().localBounds.minimum.y, 0.0F)));
        REQUIRE((Math::NearlyEqual(cone.Value().localBounds.maximum.y, 1.0F)));
        const auto plane = PrimitiveMeshGenerator::Generate(PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Plane));
        REQUIRE((Math::NearlyEqual(plane.Value().localBounds.minimum, {-5.0F, 0.0F, -5.0F})));
        REQUIRE((Math::NearlyEqual(plane.Value().localBounds.maximum, {5.0F, 0.0F, 5.0F})));
    }

    TEST_CASE("Invalid Recipes Return Stable Typed Errors", "[unit][runtime][scene]") {
        PrimitiveMeshDescriptor invalid = PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Sphere);
        invalid.parameters = SphereMeshParameters{.radius = -1.0F};
        auto result = PrimitiveMeshGenerator::Generate(invalid);
        REQUIRE((result.HasError() && result.ErrorValue().domain.Value() == "horo.runtime.scene.primitives"));
        REQUIRE((result.ErrorValue().code.Value() == "primitive.invalid_radius"));

        invalid.parameters = BoxMeshParameters{};
        result = PrimitiveMeshGenerator::Generate(invalid);
        REQUIRE((result.HasError() && result.ErrorValue().code.Value() == "primitive.parameter_mismatch"));

        invalid = PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Capsule);
        invalid.parameters = CapsuleMeshParameters{.radius = 1.0F, .totalHeight = 1.0F};
        result = PrimitiveMeshGenerator::Generate(invalid);
        REQUIRE((result.HasError() && result.ErrorValue().code.Value() == "primitive.invalid_capsule_height"));

        invalid = PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Box);
        invalid.version.value = 2;
        result = PrimitiveMeshGenerator::Generate(invalid);
        REQUIRE((result.HasError() && result.ErrorValue().code.Value() == "primitive.unsupported_version"));
    }

    TEST_CASE("Primitive recipe admission uses the combined tessellation budget", "[unit][runtime][scene]") {
        auto sphere = PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Sphere);
        sphere.parameters = SphereMeshParameters{.slices = 4096, .stacks = 1024};
        REQUIRE(ValidatePrimitiveMeshDescriptor(sphere).HasValue());
        sphere.parameters = SphereMeshParameters{.slices = 4096, .stacks = 1025};

        auto capsule = PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Capsule);
        capsule.parameters = CapsuleMeshParameters{.radialSegments = 4096, .hemisphereRings = 511};
        REQUIRE(ValidatePrimitiveMeshDescriptor(capsule).HasValue());
        capsule.parameters = CapsuleMeshParameters{.radialSegments = 4096, .hemisphereRings = 512};

        for (const auto &descriptor : {sphere, capsule}) {
            const auto validation = ValidatePrimitiveMeshDescriptor(descriptor);
            const auto generation = PrimitiveMeshGenerator::Generate(descriptor);
            REQUIRE(validation.HasError());
            REQUIRE(generation.HasError());
            CHECK(validation.ErrorValue().code.Value() == "primitive.capacity_exceeded");
            CHECK(generation.ErrorValue().code.Value() == validation.ErrorValue().code.Value());
        }
    }

    TEST_CASE("Accepted extreme cone dimensions produce finite unit normals", "[unit][runtime][scene]") {
        auto descriptor = PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Cone);
        for (const float dimension : {std::numeric_limits<float>::min(), std::numeric_limits<float>::max()}) {
            descriptor.parameters = ConeMeshParameters{.radius = dimension, .height = dimension};
            REQUIRE(ValidatePrimitiveMeshDescriptor(descriptor).HasValue());
            const auto generated = PrimitiveMeshGenerator::Generate(descriptor);
            REQUIRE(generated.HasValue());
            CHECK(generated.Value().IsValid());
            for (const MeshVertex &vertex : generated.Value().vertices)
                CHECK(Math::NearlyEqual(Math::Length(vertex.normal), 1.0F, 0.0002F));
        }
    }

    TEST_CASE("Cache Deduplicates And Protects Active Leases", "[unit][runtime][scene]") {
        PrimitiveMeshCache cache{{.maximumItems = 2, .maximumBytes = 1024U * 1024U}};
        const PrimitiveMeshDescriptor box = PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Box);
        auto first = cache.Acquire(box);
        auto second = cache.Acquire(box);
        REQUIRE((first.HasValue() && second.HasValue()));
        REQUIRE((first.Value().Id() == second.Value().Id()));
        REQUIRE((cache.ItemCount() == 1));

        PrimitiveMeshCache constrained{{.maximumItems = 1, .maximumBytes = 1024U * 1024U}};
        {
            auto active = constrained.Acquire(box);
            REQUIRE((active.HasValue()));
            auto blocked = constrained.Acquire(PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Quad));
            REQUIRE((blocked.HasError() && blocked.ErrorValue().code.Value() == "primitive.cache_capacity_exceeded"));
        }
        auto replacement = constrained.Acquire(PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Quad));
        REQUIRE((replacement.HasValue() && constrained.ItemCount() == 1));

        PrimitiveMeshCache concurrent;
        std::array<std::optional<PrimitiveMeshLease>, 4> leases;
        std::array<std::thread, 4> workers;
        for (std::size_t index = 0; index < workers.size(); ++index) {
            workers[index] = std::thread([&, index] {
                auto acquired = concurrent.Acquire(PrimitiveMeshDescriptor::Defaults(PrimitiveMeshType::Sphere));
                if (acquired.HasValue())
                    leases[index] = std::move(acquired).Value();
            });
        }
        for (std::thread &worker : workers)
            worker.join();
        for (const auto &lease : leases) {
            REQUIRE((lease.has_value()));
            REQUIRE((lease->Id() == leases.front()->Id()));
        }
        REQUIRE((concurrent.ItemCount() == 1));
    }
}  // namespace
