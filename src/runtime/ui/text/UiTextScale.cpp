#include "Horo/Runtime/Ui/UiTextScale.h"

#include "Horo/Runtime/Ui/UiErrors.h"

namespace Horo::Runtime::Ui {
    /** @copydoc UiTextScale::Create */
    Result<UiTextScale> UiTextScale::Create(const std::uint32_t value) {
        if (value == 0 || value > MaximumUiTextLayoutScale)
            return Result<UiTextScale>::Failure(MakeError(UiErrors::TextLayoutInputInvalid));
        return Result<UiTextScale>::Success({value});
    }

    /** @copydoc UiTextScale::IsValid */
    bool UiTextScale::IsValid() const noexcept {
        return value > 0 && value <= MaximumUiTextLayoutScale;
    }
}  // namespace Horo::Runtime::Ui
