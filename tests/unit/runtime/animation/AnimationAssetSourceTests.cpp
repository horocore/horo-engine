#include "AnimationGraphInstanceTestFixtures.h"
#include "Horo/Animation/AnimationAssetSource.h"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace Horo::Animation {
    namespace {
        template <typename T> T TakeSource(Result<T> result) {
            INFO((result.HasError() ? result.ErrorValue().code.Value() + ": " + result.ErrorValue().message : "success"));
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }
    }  // namespace

    TEST_CASE("Offline Skeleton and Clip source preserve complete semantics without sidecar or runtime generations",
              "[animation][source][assets]") {
        Test::Instance::Prepared fixture;
        const auto source = TakeSource(SerializeSkeletonAnimationSource(*fixture.skeleton));
        CHECK(source.starts_with("{\"schemaVersion\":1,\"assetType\":\"core.animation.skeleton\",\"contractVersion\":"));
        CHECK(source.ends_with("\n"));
        const auto decoded = TakeSource(DeserializeSkeletonAnimationSource(source, fixture.skeleton->Data().skeleton));
        CHECK(decoded.Data() == fixture.skeleton->Data());
        CHECK(TakeSource(SerializeSkeletonAnimationSource(decoded)) == source);
        const auto json = nlohmann::json::parse(source);
        CHECK_FALSE(json.at("payload").contains("skeleton"));
        CHECK(json.at("dependencies").empty());
        const auto &clip = fixture.compileClips.front();
        const auto clipSource = TakeSource(SerializeClipAnimationSource(clip));
        CHECK(clipSource.starts_with("{\"schemaVersion\":1,\"assetType\":\"core.animation.clip\",\"contractVersion\":"));
        const auto reorderedInput = nlohmann::json::parse(clipSource).dump();
        REQUIRE(DeserializeClipAnimationSource(reorderedInput, clip.Data().descriptor.id).HasValue());
        const auto portable = TakeSource(DeserializeClipAnimationSource(clipSource, clip.Data().descriptor.id));
        CHECK(portable.id == clip.Data().descriptor.id);
        CHECK(portable.skeleton == clip.Data().descriptor.skeleton);
        CHECK(portable.duration == clip.Data().descriptor.duration);
        CHECK(portable.tracks == clip.Data().tracks);
        CHECK(portable.events == clip.Data().events);
        CHECK(portable.eventSchemas == clip.Data().eventSchemas);
        const auto clipJson = nlohmann::json::parse(clipSource);
        CHECK_FALSE(clipJson.at("payload").contains("id"));
        CHECK_FALSE(clipJson.at("payload").contains("generation"));
        CHECK_FALSE(clipJson.at("payload").contains("skeletonGeneration"));
    }

    TEST_CASE("Offline asset source rejects unknown fields duplicate keys and dependency drift", "[animation][source][assets][malformed]") {
        Test::Instance::Prepared fixture;
        auto source = TakeSource(SerializeClipAnimationSource(fixture.compileClips.front()));
        const auto identity = fixture.compileClips.front().Data().descriptor.id;
        SECTION("unknown root") {
            auto value = nlohmann::json::parse(source);
            value["extra"] = true;
            source = value.dump();
        }
        SECTION("unknown payload") {
            auto value = nlohmann::json::parse(source);
            value["payload"]["generation"] = 4;
            source = value.dump();
        }
        SECTION("wrong dependency") {
            auto value = nlohmann::json::parse(source);
            value["dependencies"][0]["id"] = Test::Asset<SkeletonId>(99).Asset().ToString();
            source = value.dump();
        }
        SECTION("wrong asset type") {
            auto value = nlohmann::json::parse(source);
            value["assetType"] = "core.animation.skeleton";
            source = value.dump();
        }
        SECTION("nonstring asset type") {
            auto value = nlohmann::json::parse(source);
            value["assetType"] = 7;
            source = value.dump();
        }
        SECTION("duplicate root key") {
            source.insert(1, "\"schemaVersion\":1,");
        }
        SECTION("unknown schema") {
            auto value = nlohmann::json::parse(source);
            value["schemaVersion"] = 2;
            source = value.dump();
        }
        SECTION("closed enum") {
            auto value = nlohmann::json::parse(source);
            value["payload"]["wrapMode"] = "future";
            source = value.dump();
        }
        SECTION("trailing content") {
            source += "{}";
        }
        CHECK(DeserializeClipAnimationSource(source, identity).HasError());
    }

    TEST_CASE("Offline Clip sources reject a skeleton dependency on the clip itself", "[animation][source][assets][malformed]") {
        Test::Instance::Prepared fixture;
        const auto &clip = fixture.compileClips.front();
        const auto &descriptor = clip.Data().descriptor;
        const auto source = TakeSource(SerializeClipAnimationSource(clip));
        const auto alias = TakeSource(AnimationClipId::Create(descriptor.skeleton.Asset()));
        const auto checkAlias = [&](const auto &result, std::string_view operation) {
            REQUIRE(result.HasError());
            const auto &error = result.ErrorValue();
            CHECK(error.code.Value() == AnimationAssetErrors::Malformed.code.Value());
            CHECK(error.message.find(alias.Asset().ToString()) != std::string::npos);
            CHECK(error.message.find(operation) != std::string::npos);
        };

        checkAlias(DeserializeClipAnimationSource(source, alias), "Reading");
        auto candidate = clip.Data();
        candidate.descriptor.id = alias;
        const auto aliased = TakeSource(AnimationClipAsset::Create(std::move(candidate), *fixture.skeleton));
        checkAlias(SerializeClipAnimationSource(aliased), "Writing");

        CHECK(TakeSource(DeserializeClipAnimationSource(source, descriptor.id)).skeleton == descriptor.skeleton);
        CHECK(TakeSource(SerializeClipAnimationSource(clip)) == source);
    }

    TEST_CASE("Offline Clip export honors the complete source envelope parser budget", "[animation][source][assets][limits]") {
        Test::Instance::Prepared fixture;
        const auto &clip = fixture.compileClips.front();
        const auto source = TakeSource(SerializeClipAnimationSource(clip));
        AnimationAssetSourceLimits limits{source.size(), 0, 0};
        const auto envelope = nlohmann::json::parse(source, [&limits](int depth, auto, const auto &) {
            ++limits.values;
            limits.depth = std::max(limits.depth, static_cast<std::size_t>(depth));
            return true;
        });
        REQUIRE(envelope.is_object());
        CHECK(TakeSource(SerializeClipAnimationSource(clip, {}, limits)) == source);
        REQUIRE(DeserializeClipAnimationSource(source, clip.Data().descriptor.id, {}, limits).HasValue());

        SECTION("one level short") {
            --limits.depth;
        }
        SECTION("one parser event short") {
            --limits.values;
        }
        REQUIRE(DeserializeClipAnimationSource(source, clip.Data().descriptor.id, {}, limits).HasError());
        const auto rejected = SerializeClipAnimationSource(clip, {}, limits);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == AnimationAssetErrors::Capacity.code.Value());
    }

    TEST_CASE("Offline asset source applies cold cancellation and bounded parser policy before native publication",
              "[animation][source][assets][limits]") {
        Test::Instance::Prepared fixture;
        const auto source = TakeSource(SerializeSkeletonAnimationSource(*fixture.skeleton));
        AnimationCookedContext context;
        AnimationAssetSourceLimits limits;
        CancellationSource cancellation;
        SECTION("closed") {
            context.accepting = false;
        }
        SECTION("cancelled") {
            cancellation.RequestCancellation();
            context.cancellation = cancellation.Token();
        }
        SECTION("byte bound") {
            limits.bytes = 1;
        }
        SECTION("depth bound") {
            limits.depth = 1;
        }
        SECTION("value bound") {
            limits.values = 1;
        }
        SECTION("above hard byte ceiling") {
            limits.bytes = 16U * 1024U * 1024U + 1;
        }
        CHECK(DeserializeSkeletonAnimationSource(source, fixture.skeleton->Data().skeleton, context, limits).HasError());
        CHECK(SerializeSkeletonAnimationSource(*fixture.skeleton, context, limits).HasError());
    }
}  // namespace Horo::Animation
