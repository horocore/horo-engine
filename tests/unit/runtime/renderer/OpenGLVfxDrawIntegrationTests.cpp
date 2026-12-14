#include "../../../support/renderer/RenderBackendDrainTestSupport.h"
#include "AllocationProbe.h"
#include "Horo/Runtime/Render/MaterialBindingErrors.h"
#include "Horo/Runtime/Render/RenderShaderResourceErrors.h"
#include "Horo/Runtime/Render/VfxFrameUpload.h"
#include "Horo/Runtime/Render/VfxShaderParameters.h"
#include "Horo/Vfx/VfxWorld.h"
#include "OpenGLBackendInternal.h"
#include "OpenGLMaterialFixture.h"
#include "OpenGLRenderBackendErrors.h"
#include "OpenGLRenderTestSupport.h"
#include "OpenGLResourceGraphTestSupport.h"
#include "RenderFrontendErrors.h"
#include "RenderFrontendResourceAccess.h"
#include "RenderTransientGraphTestSupport.h"
#include "TypedIdentityTestSupport.h"

#include <functional>
#include <limits>
#include <optional>
#include <thread>

namespace Horo::Render::OpenGLResourceTests {
    /** @brief Borrows the existing deterministic resource dispatch; never creates a real context. */
    Detail::OpenGLCommandFunctions ResourceProbeFunctions() noexcept;
}  // namespace Horo::Render::OpenGLResourceTests

namespace Horo::Render::OpenGLMaterialTests {
    namespace {
#include "OpenGLMaterialDispatchFixture.inl"
    }  // namespace

#include "OpenGLVfxDrawPreparationTests.inl"
#include "OpenGLVfxMaterialFixture.inl"
}  // namespace Horo::Render::OpenGLMaterialTests
