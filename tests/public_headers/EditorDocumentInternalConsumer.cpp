#include "editor/document/RuntimeSceneConversion.h"
#include "editor/core/document/SceneDocumentSnapshot.h"

#if __has_include("editor/core/document/SceneDocument.h")
#error "Runtime conversion exposes the Scene document owner."
#endif
