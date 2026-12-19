#include "AllocationProbe.h"
#include "Horo/Audio/HrtfVoice.h"
#include "Horo/Audio/SpatialObjectOutput.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = SpatialObjectStatus;
        const auto owner = AudioRuntimeId::Create(12).Value();
        const auto provider = SpatialProviderId::Create(90).Value();

        SpatialObjectCapabilities Caps(const std::uint32_t capacity = 1) {
            return {provider, {{owner, 1, 4}, 2, 8}, 3, AudioSpeakerPreset::Stereo, 48000, 16, capacity};
        }

        SpatialObjectVoice Voice(const std::uint32_t slot, const AudioPriority priority = 5) {
            return {{owner, slot, 1},
                    priority,
                    {.requested = provider,
                     .policy = SpatialVoicePolicy::AllowCoreStereoFallback,
                     .conversion = {AudioResamplerStage::ClipToMix, AudioResamplerQuality::Linear, 48000, 48000, 1, 16}}};
        }

        SpatialObjectPlan Prepare(const SpatialObjectCapabilities &caps, const std::span<const SpatialObjectVoice> voices) {
            auto result = SpatialObjectPlan::Preflight(caps, voices);
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        struct Bed {
            AudioChannelLayout layout = MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo);
            alignas(64) std::array<float, 32> left{};
            alignas(64) std::array<float, 32> right{};
            std::array<float *, 2> planes{left.data(), right.data()};

            AudioPlanarBlockView View() const {
                return {ViewAudioChannelLayout(layout), 48000, planes, 16, 32};
            }
        };

        /** @brief Headless stand-in. Only the private adapter resolves endpoint resources from logical slot order. */
        class Endpoint final {
        public:
            bool Submit(const SpatialObjectPacket &packet, const SpatialObjectCapabilities &current) noexcept {
                if (packet.capabilities != current || packet.objects.size() != 1 || packet.bedChannels != 2)
                    return false;
                active_ = &storage_;
                const auto &moving = packet.objects.front();
                active_->x = moving.listenerRelativeMetres.x;
                active_->sample = moving.mono.front();
                active_->left = packet.bed[0].front();
                active_->right = packet.bed[1].front();
                return true;
            }

            bool Matches(const float position, const float mono, const float left, const float right) const noexcept {
                return active_ && active_->x == position && active_->sample == mono && active_->left == left && active_->right == right;
            }

        private:
            struct Resource {
                float x{}, sample{}, left{}, right{};
            } storage_;

            Resource *active_{};
        };

        TEST_CASE("Spatial object scarcity ranks hard requirements then priority then stable slot for every input order",
                  "[audio][spatial][objects]") {
            std::array voices{Voice(1, 50), Voice(2, 50), Voice(3, 10), Voice(4, 1)};
            voices[3].request.required = SpatialVoiceCapability::ObjectOutput;
            const auto less = [](const auto &a, const auto &b) {
                return a.voice.slot < b.voice.slot;
            };
            do {
                const auto plan = Prepare(Caps(2), voices);
                REQUIRE(plan.ObjectCount() == 2);
                REQUIRE(plan.Routes().size() == 4);
                const std::array expected{4U, 1U, 2U, 3U};
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    const auto &route = plan.Routes()[i];
                    REQUIRE(route.voice.slot == expected[i]);
                    REQUIRE(route.fallback.has_value() == (i >= 2));
                }
            } while (std::next_permutation(voices.begin(), voices.end(), less));
        }

        TEST_CASE("Spatial fallback feeds ordinary stereo while the private endpoint receives one moving mono source",
                  "[audio][spatial][objects]") {
            const std::array voices{Voice(3, 3), Voice(2, 9)};
            const auto plan = Prepare(Caps(), voices);
            REQUIRE(plan.Routes()[1].fallback.has_value());
            const auto &core = *plan.Routes()[1].fallback;
            CHECK(core.Descriptor().fallback);
            CHECK(core.Descriptor().requested == provider);
            CHECK(core.Descriptor().selected == CoreStereoProviderId());
            auto prepared = core.Prepare(core.Descriptor().stateBytes);
            REQUIRE(prepared.HasValue());
            auto renderer = std::move(prepared).Value();
            REQUIRE(renderer.ApplyPreparedTarget({.matrix = {1, 0, 0, 0}}, 0, true));

            Bed bed;
            alignas(64) std::array<float, 32> clip{};
            clip.fill(0.25F);
            const std::array<std::span<const float>, 1> source{clip};
            const std::array<std::span<float>, 2> destination{bed.left, bed.right};
            alignas(64) std::array<float, 16> mono{};
            mono.fill(0.5F);
            std::array moving{SpatialObjectBuffer{voices[1].voice, {1, 0, -2}, mono}};
            SpatialObjectPacket packet;
            Endpoint endpoint;
            const auto allocations = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            const auto rendered = renderer.ProcessSpatial({source, 17, false}, {destination, 16});
            const auto status = plan.Project(Caps(), bed.View(), moving, packet);
            const auto submitted = endpoint.Submit(packet, Caps());
            const auto after = Tests::AllocationProbe::Count();
            const auto freed = Tests::AllocationProbe::FreeCount();
            CHECK(after == allocations);
            CHECK(freed == frees);
            REQUIRE(rendered.fault == SpatialVoiceFault::None);
            REQUIRE(rendered.progress.produced == 16);
            REQUIRE(status == Status::Ready);
            REQUIRE(submitted);
            CHECK(endpoint.Matches(1, 0.5F, 0.25F, 0));
            CHECK(packet.bed[0].size() == 16);
            moving[0].listenerRelativeMetres.x = -3;
            REQUIRE(plan.Project(Caps(), bed.View(), moving, packet) == Status::Ready);
            REQUIRE(endpoint.Submit(packet, Caps()));
            CHECK(endpoint.Matches(-3, 0.5F, 0.25F, 0));
        }

        /** @brief Give each voice a distinct signal and side so a doubled or missing route is observable. */
        void MixFallbacks(const SpatialObjectPlan &plan, Bed &bed) {
            for (const auto &route : plan.Routes().subspan(plan.ObjectCount())) {
                REQUIRE(route.fallback);
                const auto &core = *route.fallback;
                auto renderer = core.Prepare(core.Descriptor().stateBytes).Value();
                const bool left = route.voice.slot == 1;
                AudioStereoSpatialTarget target{};
                target.matrix[left ? 0 : 2] = 1;
                REQUIRE(renderer.ApplyPreparedTarget(target, 0, true));
                alignas(64) std::array<float, 32> clip{};
                clip.fill(left ? 0.25F : 0.5F);
                Bed scratch;
                const std::array<std::span<const float>, 1> source{clip};
                const std::array<std::span<float>, 2> destination{scratch.left, scratch.right};
                const auto allocations = Tests::AllocationProbe::Count();
                const auto frees = Tests::AllocationProbe::FreeCount();
                const auto rendered = renderer.ProcessSpatial({source, 17, false}, {destination, 16});
                const auto allocated = Tests::AllocationProbe::Count() - allocations;
                const auto released = Tests::AllocationProbe::FreeCount() - frees;
                CHECK(allocated == 0);
                CHECK(released == 0);
                REQUIRE(rendered.fault == SpatialVoiceFault::None);
                REQUIRE(rendered.progress.produced == 16);
                for (std::size_t i = 0; i < rendered.progress.produced; ++i) {
                    bed.left[i] += scratch.left[i];
                    bed.right[i] += scratch.right[i];
                }
            }
        }

        TEST_CASE("Restored object capacity reranks live voices without retaining a duplicate bed signal", "[audio][spatial][objects]") {
            std::array voices{Voice(1, 9), Voice(2, 3)};
            auto caps = Caps();
            const auto original = Prepare(caps, voices);
            Bed initial;
            MixFallbacks(original, initial);
            std::array<float, 16> mono{};
            mono.fill(0.25F);
            std::array moving{SpatialObjectBuffer{voices[0].voice, {}, mono}};
            SpatialObjectPacket packet;
            Endpoint endpoint;
            REQUIRE(original.Project(caps, initial.View(), moving, packet) == Status::Ready);
            REQUIRE(endpoint.Submit(packet, caps));
            CHECK(endpoint.Matches(0, 0.25F, 0, 0.5F));

            ++caps.revision;
            caps.dynamicCapacity = 0;
            const auto lost = Prepare(caps, voices);
            Bed stereo;
            MixFallbacks(lost, stereo);
            SpatialObjectPacket fallback;
            REQUIRE(lost.Project(caps, stereo.View(), {}, fallback) == Status::Ready);
            REQUIRE(fallback.objects.empty());
            CHECK(std::ranges::count(fallback.bed[0], 0.25F) == 16);
            CHECK(std::ranges::count(fallback.bed[1], 0.5F) == 16);

            ++caps.revision;
            caps.dynamicCapacity = 1;
            REQUIRE_FALSE(endpoint.Submit(packet, caps));
            REQUIRE(original.Project(caps, initial.View(), moving, packet) == Status::CapabilitiesChanged);
            moving[0].voice = voices[1].voice;
            ++voices[1].voice.generation;
            voices[1].priority = 10;
            const auto restored = Prepare(caps, voices);
            Bed recovered;
            MixFallbacks(restored, recovered);
            REQUIRE(restored.Project(caps, recovered.View(), moving, fallback) == Status::InvalidObject);
            REQUIRE(fallback.bedChannels == 0);
            REQUIRE(fallback.objects.empty());
            moving[0].voice = voices[1].voice;
            mono.fill(0.5F);
            REQUIRE(restored.Project(caps, recovered.View(), moving, packet) == Status::Ready);
            REQUIRE(endpoint.Submit(packet, caps));
            CHECK(endpoint.Matches(0, 0.5F, 0.25F, 0));
        }

        TEST_CASE("Spatial device or capability changes invalidate both planned and already borrowed object blocks",
                  "[audio][spatial][objects]") {
            const std::array voices{Voice(1)};
            const auto plan = Prepare(Caps(), voices);
            Bed bed;
            std::array<float, 16> mono{};
            const std::array moving{SpatialObjectBuffer{voices[0].voice, {}, mono}};
            SpatialObjectPacket packet;
            REQUIRE(plan.Project(Caps(), bed.View(), moving, packet) == Status::Ready);
            auto changed = Caps();
            SECTION("Device replacement") {
                ++changed.epoch.device.generation;
            }
            SECTION("Reopen") {
                ++changed.epoch.callbackEpoch;
            }
            SECTION("Format") {
                ++changed.epoch.formatRevision;
            }
            SECTION("Same descriptor with new backend evidence") {
                ++changed.revision;
            }
            SECTION("Lost capacity even before revision publication") {
                changed.dynamicCapacity = 0;
            }
            SECTION("Stale provider") {
                changed.provider = SpatialProviderId::Create(91).Value();
            }
            Endpoint endpoint;
            CHECK_FALSE(endpoint.Submit(packet, changed));
            REQUIRE(plan.Project(changed, bed.View(), moving, packet) == Status::CapabilitiesChanged);
            CHECK(packet.bedChannels == 0);
            CHECK(packet.objects.empty());
            ++changed.revision;
            changed.provider = provider;
            changed.dynamicCapacity = 0;
            const auto replacement = Prepare(changed, voices);
            CHECK(replacement.ObjectCount() == 0);
            CHECK(replacement.Routes()[0].fallback.has_value());
            CHECK(replacement.Project(changed, bed.View(), {}, packet) == Status::Ready);
        }

        TEST_CASE("Spatial admission never substitutes core for mandatory metadata or incompatible fallback", "[audio][spatial][objects]") {
            std::array voices{Voice(1)};
            auto caps = Caps(0);
            SECTION("Exact provider") {
                voices[0].request.policy = SpatialVoicePolicy::RequireExact;
            }
            SECTION("Required operation") {
                voices[0].request.required = SpatialVoiceCapability::ObjectOutput;
            }
            SECTION("Required slot") {
                voices[0].request.requiredObjects = 1;
            }
            SECTION("Unsupported layout") {
                voices[0].request.output = caps.bed = AudioSpeakerPreset::FivePointOne;
            }
            SECTION("Insufficient core state") {
                voices[0].request.maximumStateBytes = 1;
            }
            SECTION("Wrong provider") {
                caps.provider = SpatialProviderId::Create(91).Value();
            }
            SECTION("Core cannot advertise objects") {
                caps.provider = voices[0].request.requested = CoreStereoProviderId();
            }
            SECTION("Binaural provider cannot advertise objects") {
                caps.provider = voices[0].request.requested = HrtfProviderId();
            }
            SECTION("Non-mono input") {
                voices[0].request.input = AudioSpeakerPreset::Stereo;
            }
            SECTION("Stale device") {
                caps.epoch.callbackEpoch = 0;
            }
            SECTION("Invalid rate") {
                caps.sampleRate = 0;
            }
            SECTION("Oversized capacity") {
                caps.dynamicCapacity = MaximumSpatialObjectVoices + 1;
            }
            CHECK(SpatialObjectPlan::Preflight(caps, voices).HasError());
        }

        TEST_CASE("Spatial output rejects stale generations, partial planes and invalid samples without replaying previous views",
                  "[audio][spatial][objects]") {
            std::array voices{Voice(1), Voice(1)};
            ++voices[1].voice.generation;
            CHECK(SpatialObjectPlan::Preflight(Caps(), voices).HasError());
            voices[1] = Voice(2);
            const auto plan = Prepare(Caps(), voices);
            Bed bed;
            std::array<float, 16> mono{};
            std::array moving{SpatialObjectBuffer{voices[0].voice, {}, mono}};
            SpatialObjectPacket packet;
            auto view = bed.View();
            bed.left[16] = std::numeric_limits<float>::quiet_NaN();
            REQUIRE(plan.Project(Caps(), view, moving, packet) == Status::Ready);
            Status expected = Status::InvalidObject;
            SECTION("Reused voice slot") {
                ++moving[0].voice.generation;
            }
            SECTION("Stereo fallback submitted twice") {
                moving[0].voice = voices[1].voice;
            }
            SECTION("Partial mono block") {
                moving[0].mono = moving[0].mono.first(15);
            }
            SECTION("Short bed") {
                view.capacityFrames = 15;
                expected = Status::InvalidBed;
            }
            SECTION("NaN position") {
                moving[0].listenerRelativeMetres.z = std::numeric_limits<float>::quiet_NaN();
                expected = Status::NonFinite;
            }
            SECTION("Nonfinite bed") {
                bed.left[0] = std::numeric_limits<float>::infinity();
                expected = Status::NonFinite;
            }
            SECTION("Nonfinite object") {
                mono[15] = std::numeric_limits<float>::infinity();
                expected = Status::NonFinite;
            }
            CHECK(plan.Project(Caps(), view, moving, packet) == expected);
            CHECK(packet.objects.empty());
            CHECK(packet.bedChannels == 0);
        }

        TEST_CASE("Spatial output admits its full reservation and rejects excess input before projection", "[audio][spatial][objects]") {
            std::array<SpatialObjectVoice, MaximumSpatialObjectVoices + 1> voices{};
            for (std::size_t i = 0; i < voices.size(); ++i)
                voices[i] = Voice(static_cast<std::uint32_t>(i + 1));
            const auto caps = Caps(MaximumSpatialObjectVoices);
            CHECK(SpatialObjectPlan::Preflight(caps, voices).HasError());
            const auto plan = Prepare(caps, std::span(voices).first(MaximumSpatialObjectVoices));
            REQUIRE(plan.ObjectCount() == MaximumSpatialObjectVoices);
            std::array<std::array<float, 16>, MaximumSpatialObjectVoices> signals{};
            std::array<SpatialObjectBuffer, MaximumSpatialObjectVoices> objects{};
            for (std::size_t i = 0; i < objects.size(); ++i)
                objects[i] = {plan.Routes()[i].voice, {}, signals[i]};
            Bed bed;
            SpatialObjectPacket packet;
            REQUIRE(plan.Project(caps, bed.View(), objects, packet) == Status::Ready);
            CHECK(packet.objects.size() == MaximumSpatialObjectVoices);
            REQUIRE(plan.Project(caps, bed.View(), std::span(objects).subspan(1), packet) == Status::InvalidObject);
            CHECK(packet.objects.empty());
        }

        TEST_CASE("Spatial static surround bed retains canonical role order independently of dynamic slots", "[audio][spatial][objects]") {
            auto caps = Caps(0);
            caps.bed = AudioSpeakerPreset::FivePointOne;
            const auto plan = Prepare(caps, {});
            auto layout = MakeAudioSpeakerLayout(caps.bed);
            alignas(64) std::array<std::array<float, 16>, 6> samples{};
            std::array<float *, 6> planes{};
            for (std::size_t i = 0; i < planes.size(); ++i) {
                planes[i] = samples[i].data();
                samples[i][0] = static_cast<float>(i + 1);
            }
            const AudioPlanarBlockView bed{ViewAudioChannelLayout(layout), 48000, planes, 16, 16};
            SpatialObjectPacket packet;
            REQUIRE(plan.Project(caps, bed, {}, packet) == Status::Ready);
            REQUIRE(packet.bedChannels == 6);
            for (std::size_t i = 0; i < packet.bedChannels; ++i)
                CHECK(packet.bed[i].front() == static_cast<float>(i + 1));
            std::swap(layout.orderedChannels[0], layout.orderedChannels[1]);
            CHECK(plan.Project(caps, bed, {}, packet) == Status::InvalidBed);
        }
    }  // namespace
}  // namespace Horo::Audio
