# Shared by the full engine and the isolated Editor Core build.

include(HoroPrefabPersistence)
include(application/project/VersionTargets.cmake)

include(cmake/AssetModelTargets.cmake)
include(runtime/ai/SceneModelTargets.cmake)
include(runtime/navigation/SceneModelTargets.cmake)
include(physics/ModelTargets.cmake)
include(audio/SceneModelTargets.cmake)
include(runtime/animation/SceneModelTargets.cmake)

include(gameplay/api/AuthoringTargets.cmake)
include(runtime/scene/AuthoringTargets.cmake)
include(runtime/scene/PrimitiveCatalogTargets.cmake)
include(runtime/prefab/AuthoringTargets.cmake)
include(scene/source/Targets.cmake)
