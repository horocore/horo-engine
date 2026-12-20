#pragma once

/**
 * @file PageReadStatus.h
 * @brief Shared scheduler result checks for page consumers and the delivery owner.
 */

#include "Horo/VirtualTexture/PageExtraction.h"
#include "Horo/VirtualTexture/PageProvider.h"

#include <utility>

namespace Horo::VirtualTexture::Detail {
    /**
     * @brief Interpret one scheduler snapshot without consuming the read or accessing worker output.
     * @param snapshot Owned scheduler evidence for the original page job.
     * @return False while pending, true on success, or the cancellation or original worker failure.
     */
    [[nodiscard]] inline Result<bool> PageDecodeReady(std::optional<JobSnapshot> snapshot) {
        if (!snapshot)
            return Result<bool>::Failure(MakeError(PageReadErrors::Closed));
        auto &terminal = snapshot->terminalResult;
        if (!terminal)
            return Result<bool>::Success(false);
        if (terminal->state == JobState::Cancelled)
            return Result<bool>::Failure(MakeError(ExtractionCancelled));
        if (terminal->error)
            return Result<bool>::Failure(std::move(*terminal->error));
        return Result<bool>::Success(true);
    }
}  // namespace Horo::VirtualTexture::Detail
