#pragma once

#include "Horo/Runtime/Ui/UiFontFace.h"

#include <hb.h>
#include <vector>

namespace Horo::Runtime::Ui {
    struct UiFontFace::Storage final {
        UiFontFaceDescriptor descriptor;
        std::vector<std::uint8_t> bytes;
        hb_blob_t *blob{};
        hb_face_t *face{};

        ~Storage();
    };
}  // namespace Horo::Runtime::Ui
