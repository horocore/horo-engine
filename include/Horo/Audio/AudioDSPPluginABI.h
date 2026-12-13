#pragma once

/** @file AudioDSPPluginABI.h
 * @brief Audio DSP v1 trusted gain insert ABI. All pointers are host-owned borrows.
 */

#include <stdint.h>

#if defined(_WIN32)
#define HORO_AUDIO_DSP_CALL __cdecl
#else
#define HORO_AUDIO_DSP_CALL
#endif
#ifdef __cplusplus
#define HORO_AUDIO_DSP_NOEXCEPT noexcept
extern "C" {
#else
#define HORO_AUDIO_DSP_NOEXCEPT
#endif

/** @brief v1 requires allocation-, blocking-, logging- and external-callback-free processing and reset. */
enum {
    HORO_AUDIO_DSP_NO_ALLOCATION = 1,
    HORO_AUDIO_DSP_NO_BLOCKING = 2,
    HORO_AUDIO_DSP_NO_LOGGING = 4,
    HORO_AUDIO_DSP_NO_CALLBACKS = 8,
    HORO_AUDIO_DSP_RT_V1 = 15
};

/** @brief One contiguous prefix of 64-byte-aligned planar binary32 PCM. Mono is center, stereo is left then right. */
typedef struct HoroAudioDSPBlockV1 {
    const float *input[2];
    float *output[2];
    uint32_t frames;
    uint32_t channels;
    float gain; /**< Current linear gain. Host automation splits the block at sample boundaries. */
    void *scratch;
    uint32_t scratchBytes;
} HoroAudioDSPBlockV1;

/** @brief Report actual work and exact output extent on successful processing. */
typedef struct HoroAudioDSPResultV1 {
    uint32_t processedFrames;
    uint32_t remainingTailFrames;
    uint64_t operations;
} HoroAudioDSPResultV1;

/** @brief Exact Audio DSP interface v1.0, negotiated separately from the module bootstrap ABI.
 * Prepare initializes zeroed, aligned host state and returns zero on success. A failing prepare cleans up its own partial state.
 * Process returns zero only after writing every output sample. Process and reset must obey the RT contract.
 * Destroy runs once per successful preparation, on control while the supplying module is still pinned.
 */
typedef struct HoroAudioDSPTableV1 {
    uint32_t size;
    uint16_t major;
    uint16_t minor;
    uint32_t guarantees;
    uint32_t reserved;
    uint32_t sampleRate;
    uint32_t channels;
    uint32_t maximumFrames;
    uint32_t stateBytes;
    uint32_t scratchBytes;
    uint32_t latencyFrames;
    uint32_t tailFrames;
    uint32_t maximumOperationsPerFrame;
    uint32_t (HORO_AUDIO_DSP_CALL *prepare)(void *state, uint32_t stateBytes, uint32_t selectedFrames) HORO_AUDIO_DSP_NOEXCEPT;
    uint32_t (HORO_AUDIO_DSP_CALL *process)(void *state, const HoroAudioDSPBlockV1 *block,
                                            HoroAudioDSPResultV1 *result) HORO_AUDIO_DSP_NOEXCEPT;
    void (HORO_AUDIO_DSP_CALL *reset)(void *state) HORO_AUDIO_DSP_NOEXCEPT;
    void (HORO_AUDIO_DSP_CALL *destroy)(void *state) HORO_AUDIO_DSP_NOEXCEPT;
} HoroAudioDSPTableV1;

#ifdef __cplusplus
}
#endif
#undef HORO_AUDIO_DSP_NOEXCEPT
