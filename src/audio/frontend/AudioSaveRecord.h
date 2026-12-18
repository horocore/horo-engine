#pragma once

#include "Horo/Audio/AudioSaveState.h"
#include "Horo/Runtime/Save/SaveCanonicalCodec.h"

namespace Horo::Audio::Detail {
    /** @brief Upper bound including all supported counted fields and their canonical length prefixes. */
    inline constexpr std::size_t MaximumAudioRecordBytes = 4096;

    [[nodiscard]] Result<Runtime::CanonicalEncodedValue> EncodeAudioSaveRecord(const AudioSaveState &state);
}  // namespace Horo::Audio::Detail
