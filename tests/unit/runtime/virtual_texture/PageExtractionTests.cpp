#include "Horo/VirtualTexture/PageExtraction.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace Horo::VirtualTexture {
    namespace {
        struct Image {
            std::vector<std::byte> pixels;
            TargetProfile profile{AssetCookTargetId::Parse("linux-x64").Value(), 2, 1024, 4096, 32, false};
            ImportRequest request;

            Image(std::uint32_t width, std::uint32_t height, Semantic semantic = Semantic::Mask)
                : pixels(width * height * (semantic == Semantic::Mask ? 1 : 4)),
                  request{Assets::AssetId::FromBytes({3}),
                          1,
                          profile.target,
                          2,
                          {ImportSchemaVersion, 64, 0, MipPolicy::FullChain, Compression::Raw, semantic},
                          width,
                          height,
                          semantic == Semantic::Mask ? PixelFormat::R8 : PixelFormat::Rgba8,
                          pixels} {}

            std::vector<std::byte> Cook() const {
                const auto measured = MeasurePages(request, 1, profile);
                REQUIRE(measured.HasValue());
                std::vector<std::byte> output(measured.Value().outputBytes);
                std::vector<std::byte> scratch(measured.Value().scratchBytes);
                REQUIRE(ExtractPages(request, 1, profile, output, scratch).HasValue());
                return output;
            }
        };
    }  // namespace

    TEST_CASE("Virtual texture pages include neighboring texels at internal seams and explicit outer borders", "[vtx][cook]") {
        Image image(65, 2);
        image.request.settings.mips = MipPolicy::BaseOnly;
        image.request.settings.border = 1;
        for (std::size_t i = 0; i < image.pixels.size(); ++i)
            image.pixels[i] = static_cast<std::byte>(i);
        const auto original = image.pixels;
        const auto layout = MeasurePages(image.request, 1, image.profile).Value();
        CHECK(layout.scratchBytes == 0);
        REQUIRE(layout.outputBytes == 2 * 66 * 66);
        const auto clamp = image.Cook();
        CHECK(clamp[0] == std::byte{0});
        CHECK(clamp[66 + 65] == std::byte{64});
        CHECK(clamp[layout.pageBytes + 66] == std::byte{63});
        CHECK(clamp.back() == std::byte{129});
        image.request.settings.address = AddressMode::Repeat;
        const auto repeat = image.Cook();
        CHECK(repeat[0] == std::byte{129});
        CHECK(repeat[layout.pageBytes + 66 + 2] == std::byte{0});
        CHECK(repeat == image.Cook());
        CHECK(image.pixels == original);
    }

    TEST_CASE("Virtual texture pages are emitted in row order without touching unused staging", "[vtx][cook]") {
        Image image(65, 65);
        image.profile.maxSourceBytes = image.pixels.size();
        image.request.settings.mips = MipPolicy::BaseOnly;
        image.pixels[64] = std::byte{1};
        image.pixels[64 * 65] = std::byte{2};
        image.pixels.back() = std::byte{3};
        const auto layout = MeasurePages(image.request, 1, image.profile).Value();
        REQUIRE(layout.pageCount == 4);
        std::vector<std::byte> pages(layout.outputBytes + 1, std::byte{255});
        REQUIRE(ExtractPages(image.request, 1, image.profile, pages, {}).HasValue());
        for (std::size_t page = 0; page < 4; ++page)
            CHECK(pages[page * layout.pageBytes] == static_cast<std::byte>(page));
        CHECK(pages.back() == std::byte{255});
    }

    TEST_CASE("Virtual texture reduction retains odd edges and reuses a single scratch level", "[vtx][cook]") {
        Image image(5, 3);
        image.pixels.back() = std::byte{180};
        const auto layout = MeasurePages(image.request, 1, image.profile).Value();
        REQUIRE(layout.mipCount == 3);
        CHECK(layout.scratchBytes == 2);
        const auto pages = image.Cook();
        CHECK(pages[layout.pageBytes] == std::byte{0});
        CHECK(pages[layout.pageBytes + 1] == std::byte{20});
        CHECK(pages[2 * layout.pageBytes] == std::byte{10});
        CHECK(pages.back() == std::byte{10});
    }

    TEST_CASE("Virtual texture color mips filter in linear light and preserve straight alpha", "[vtx][cook]") {
        Image image(2, 1, Semantic::LinearColor);
        std::fill_n(image.pixels.begin() + 4, 4, std::byte{255});
        const auto linear = image.Cook();
        CHECK(linear.back() == std::byte{128});
        CHECK(linear[linear.size() - 4] == std::byte{128});
        image.request.settings.semantic = Semantic::SrgbColor;
        const auto srgb = image.Cook();
        CHECK(srgb.back() == std::byte{128});
        CHECK(srgb[srgb.size() - 4] == std::byte{188});
    }

    TEST_CASE("Virtual texture sRGB mips choose the nearest code before rounding the linear mean", "[vtx][cook]") {
        Image image(2, 1, Semantic::SrgbColor);
        image.pixels[4] = std::byte{5};
        image.pixels[5] = std::byte{1};
        image.pixels[6] = std::byte{255};
        image.pixels[7] = std::byte{5};
        const auto pages = image.Cook();
        const auto mip = MeasurePages(image.request, 1, image.profile).Value().pageBytes;
        // Red averages to 49.5, nearer 40 than 60. Green is exactly halfway between 0 and 20.
        CHECK(pages[mip] == std::byte{2});
        CHECK(pages[mip + 1] == std::byte{1});
        CHECK(pages[mip + 2] == std::byte{188});
        CHECK(pages[mip + 3] == std::byte{3});
        CHECK(pages == image.Cook());
    }

    TEST_CASE("Virtual texture normal mips renormalize and resolve opposing vectors deterministically", "[vtx][cook]") {
        Image image(2, 1, Semantic::TangentNormal);
        const std::array<std::byte, 8> values{std::byte{255}, std::byte{128}, std::byte{127}, std::byte{255},
                                              std::byte{128}, std::byte{255}, std::byte{128}, std::byte{255}};
        std::ranges::copy(values, image.pixels.begin());
        const auto normal = image.Cook();
        CHECK(normal[normal.size() - 4] == std::byte{218});
        CHECK(normal[normal.size() - 3] == std::byte{218});
        CHECK(normal[normal.size() - 2] == std::byte{128});
        for (int i = 0; i < 3; ++i)
            image.pixels[i + 4] = ~image.pixels[i];
        const auto opposing = image.Cook();
        CHECK(opposing[opposing.size() - 4] == std::byte{128});
        CHECK(opposing[opposing.size() - 3] == std::byte{128});
        CHECK(opposing[opposing.size() - 2] == std::byte{255});
    }

    TEST_CASE("Virtual texture extraction rejects invalid staging or revisions before writing", "[vtx][cook]") {
        Image image(8, 8);
        const auto layout = MeasurePages(image.request, 1, image.profile).Value();
        std::vector<std::byte> output(layout.outputBytes, std::byte{9});
        std::vector<std::byte> scratch(layout.scratchBytes, std::byte{7});
        std::span<std::byte> pages{output};
        std::span<std::byte> work{scratch};
        CancellationSource stop;
        auto expected = ImportErrors::Capacity.code.Value();
        SECTION("page capacity") {
            pages = pages.subspan(1);
        }
        SECTION("scratch capacity") {
            work = work.subspan(1);
        }
        SECTION("overlap") {
            work = pages.first(layout.scratchBytes);
            expected = ImportErrors::InvalidSource.code.Value();
        }
        SECTION("input alias") {
            image.request.pixels = pages.first(image.pixels.size());
            expected = ImportErrors::InvalidSource.code.Value();
        }
        SECTION("replaced profile") {
            ++image.profile.revision;
            expected = ImportErrors::Stale.code.Value();
        }
        SECTION("shutdown") {
            stop.RequestCancellation();
            expected = ExtractionCancelled.code.Value();
        }
        const auto result = ExtractPages(image.request, 1, image.profile, pages, work, stop.Token());
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == expected);
        CHECK(std::ranges::all_of(output, [](auto byte) {
            return byte == std::byte{9};
        }));
        CHECK(std::ranges::all_of(scratch, [](auto byte) {
            return byte == std::byte{7};
        }));
    }
}  // namespace Horo::VirtualTexture
