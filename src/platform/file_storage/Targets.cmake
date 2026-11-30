include(platform/file_storage/RootedStorageTargets.cmake)

add_library(HoroPlatformErrors STATIC platform/PlatformErrors.cpp)
add_library(HoroEngine::PlatformErrors ALIAS HoroPlatformErrors)
target_compile_features(HoroPlatformErrors PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformErrors PUBLIC HoroEngine::Foundation)

add_library(HoroPlatformFileStorage STATIC
        platform/ConfigurationFileStore.cpp
        platform/Platform.cpp
        platform/PlatformRead.cpp
        platform/NativeFileSystemErrors.cpp
        platform/PlatformPublicationLock.cpp
        platform/ProductProbeLease.cpp
        platform/file_storage/NativePublicationFileSystem.cpp
)
add_library(HoroEngine::PlatformFileStorage ALIAS HoroPlatformFileStorage)
target_compile_features(HoroPlatformFileStorage PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformFileStorage PUBLIC HoroEngine::Foundation
        PRIVATE HoroEngine::PlatformErrors HoroRootedStorageNativeInternal HoroRootedProjectOwnersInternal)
target_include_directories(HoroPlatformFileStorage PRIVATE
        "$<TARGET_PROPERTY:HoroPublicationLockInternal,INTERFACE_INCLUDE_DIRECTORIES>")

if(WIN32)
    target_sources(HoroPlatformFileStorage PRIVATE platform/file_storage/PublicationFileNativeWindows.cpp)
    target_compile_definitions(HoroPlatformFileStorage PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
else()
    target_sources(HoroPlatformFileStorage PRIVATE platform/file_storage/PublicationFileNativePosix.cpp)
endif()
