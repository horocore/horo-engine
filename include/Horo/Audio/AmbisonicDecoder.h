#pragma once

/** @file AmbisonicDecoder.h
 * @brief Control-prepared first-order AmbiX rotation, speaker and binaural decoding.
 */

#include "Horo/Audio/AudioPlanarBlock.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Math/SceneMath.h"

#include <array>
#include <span>
#include <vector>

namespace Horo::Audio {
    /** @brief Explicit source metadata. Adapters must convert other conventions before canonical processing. */
    enum class AmbisonicConvention : std::uint8_t {
        Unspecified,
        AcnSn3d,
        AcnN3d,
        FuMa
    };

    /** @brief Control-side description of one authored or generated field and its output. */
    struct AmbisonicDecodeRequest final {
        AmbisonicConvention convention{};
        AudioProcessingFormat input;          /**< First-order ACN/SN3D W,Y,Z,X. X is front, Y left, Z up. */
        AudioProcessingFormat output;         /**< Same sample rate. Canonical speaker roles may be permuted. */
        Math::Quaternion listenerOrientation; /**< Listener-local to world, in Horo's right-handed scene coordinates. */
        std::uint32_t maximumFrames{MaximumAudioCallbackFrames};
    };

    /** @brief One causal tap of a supplied binaural decoder, each ear in listener-local ACN/SN3D order. */
    struct AmbisonicBinauralTap final {
        std::array<float, 4> left{};
        std::array<float, 4> right{};
    };

    /** @brief Bounded callback outcome. A rejected call preserves output and history. */
    struct AmbisonicDecodeResult final {
        bool accepted{};
        std::uint32_t processedFrames{};
        std::uint32_t sanitizedSamples{}; /**< Each nonfinite field sample or unrepresentable result replaced with silence. */
    };

    /**
     * @brief Single-owner first-order decoder. Prepare and destroy outside the callback.
     *
     * World X,Y,Z Ambisonic axes correspond to Horo -Z,-X,+Y. Rotation projects the
     * directional components onto the listener's axes and preserves W. Speaker decoding
     * uses (W + X cos(azimuth) + Y sin(azimuth))/2, left-positive degrees. Front L/R
     * use +/-30, center 0, 5.1 sides +/-110, 7.1 sides +/-90 and backs +/-150.
     * Mono carries W only. LFE is silent. The horizontal speaker matrix discards local Z.
     * Binaural decoding convolves the rotated field with explicitly supplied filters.
     * Staging, filter storage and history are fixed before publication. No provider discovery.
     */
    class AmbisonicDecoder final {
    public:
        static constexpr std::size_t MaximumTaps = 128; /**< Maximum FIR taps per input component per ear. */
        static constexpr std::uint32_t MatrixVersion = 1;

        /** @brief Prepare a mono, stereo, 5.1 or 7.1 speaker decoder.
         * @param request Exact canonical field and requested speaker format.
         * @return Prepared decoder or typed rejection for unsupported or malformed input.
         * @throws std::bad_alloc On format allocation failure.
         */
        [[nodiscard]] static Result<AmbisonicDecoder> CreateSpeakers(const AmbisonicDecodeRequest &request);

        /** @brief Prepare two independent ears using caller-supplied causal filters, starting at tap zero.
         * @param request Exact canonical field and stereo output.
         * @param filterRate Filter design rate, required to equal the field and output rate.
         * @param taps One through MaximumTaps, finite and copied on control. No implicit ear model.
         * @return Prepared decoder or typed rejection for unsupported or malformed input.
         * @throws std::bad_alloc On format, filter or history allocation failure.
         */
        [[nodiscard]] static Result<AmbisonicDecoder> CreateBinaural(const AmbisonicDecodeRequest &request, std::uint32_t filterRate,
                                                                     std::span<const AmbisonicBinauralTap> taps);

        AmbisonicDecoder(AmbisonicDecoder &&) = default;
        AmbisonicDecoder &operator=(AmbisonicDecoder &&) = default;
        AmbisonicDecoder(const AmbisonicDecoder &) = delete;
        AmbisonicDecoder &operator=(const AmbisonicDecoder &) = delete;

        /** @brief Update the listener basis at a quiescent boundary. Prior FIR samples keep their original orientation.
         * @param orientation Finite unit listener-local to world quaternion.
         * @return False preserves the prior orientation.
         */
        [[nodiscard]] bool SetListenerOrientation(Math::Quaternion orientation) noexcept;

        /** @brief Decode the valid input prefix without allocation or implicit clipping.
         * @param input Exact admitted ACN/SN3D layout. Feed TailFrames() zeros at end of stream to drain.
         * @param output Disjoint matching planes. Capacity after the converted prefix is untouched.
         * @return Progress and sanitization count. Successful calls update output.validFrames.
         */
        [[nodiscard]] AmbisonicDecodeResult Process(const AudioPlanarBlockView &input, AudioPlanarBlockView &output) noexcept;

        /** @brief Query the finite response length after the last input. @return Additional frames to drain. */
        [[nodiscard]] std::uint32_t TailFrames() const noexcept;
        /** @brief Clear all filter history while preserving the admitted orientation and format. */
        void Reset() noexcept;

    private:
        using Field = std::array<double, 4>;
        explicit AmbisonicDecoder(const AmbisonicDecodeRequest &request, std::span<const AmbisonicBinauralTap> taps);

        /** @brief Rotate one finite field into listener space. */
        [[nodiscard]] Field Rotate(const Field &world) const noexcept;
        /** @brief Convolve one ear against the complete prepared ring. */
        [[nodiscard]] double Ear(bool left) const noexcept;

        AudioProcessingFormat input_;
        AudioProcessingFormat output_;
        std::uint32_t maximumFrames_{};
        std::array<Math::Vec3, 3> axes_{};
        std::array<Field, 8> rows_{};
        std::vector<AmbisonicBinauralTap> filters_;
        std::vector<Field> history_;
        std::size_t cursor_{};
        std::size_t leftEar_{};
    };
}  // namespace Horo::Audio
