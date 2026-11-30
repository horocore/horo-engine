#include "EditorViewportModelErrors.h"

namespace Horo::Editor {
    namespace {
        const ErrorDomainId ViewportDomain{"horo.editor.viewport"};
    }

    namespace ViewportModelErrors {
        const ErrorCodeDescriptor InvalidCamera{
            .domain = ViewportDomain,
            .code = ErrorCode{"editor.viewport.invalid_camera"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Viewport camera is invalid.",
            .remediationHint = "Use finite camera values and valid projection ranges.",
            .retryable = false,
            .userActionable = true,
        };
        const ErrorCodeDescriptor InvalidFocusBounds{
            .domain = ViewportDomain,
            .code = ErrorCode{"editor.viewport.invalid_focus_bounds"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Viewport focus bounds are invalid.",
            .remediationHint = "Provide finite ordered focus bounds.",
            .retryable = false,
            .userActionable = true,
        };
        const ErrorCodeDescriptor InvalidNavigation{
            .domain = ViewportDomain,
            .code = ErrorCode{"editor.viewport.invalid_navigation"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Viewport navigation delta is invalid.",
            .remediationHint = "Use finite navigation values and a positive dolly scale.",
            .retryable = false,
            .userActionable = true,
        };
        const ErrorCodeDescriptor InvalidLightPreview{
            .domain = ViewportDomain,
            .code = ErrorCode{"editor.viewport.invalid_light_preview"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Viewport light preview is invalid.",
            .remediationHint = "Use an existing object and a valid Light component.",
            .retryable = false,
            .userActionable = true,
        };
        const ErrorCodeDescriptor InvalidProjection{
            .domain = ViewportDomain,
            .code = ErrorCode{"editor.viewport.invalid_projection"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Viewport projection is invalid.",
            .remediationHint = "Use supported finite projection parameters.",
            .retryable = false,
            .userActionable = true,
        };
        const ErrorCodeDescriptor InvalidTransformPreview{
            .domain = ViewportDomain,
            .code = ErrorCode{"editor.viewport.invalid_transform_preview"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Viewport transform preview is invalid.",
            .remediationHint = "Use an existing object and a finite transform.",
            .retryable = false,
            .userActionable = true,
        };
    }  // namespace ViewportModelErrors
}  // namespace Horo::Editor
