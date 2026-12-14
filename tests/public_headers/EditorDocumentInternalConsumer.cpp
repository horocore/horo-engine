#include "editor/core/document/SceneDocumentSnapshot.h"
#include "editor/document/RuntimeSceneConversion.h"

#if __has_include("editor/core/document/SceneDocument.h")
#error "Runtime conversion exposes the Scene document owner."
#endif
