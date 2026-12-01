# Native window and renderer adapters are composed only for the interactive Editor.

# SDL is the interactive host's platform adapter. Core widget consumers
# and the headless test engine do not own a native window or input backend.
add_library(HoroThirdPartyImGuiSdl3 STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
)
add_library(HoroThirdParty::ImGuiSdl3 ALIAS HoroThirdPartyImGuiSdl3)
target_include_directories(HoroThirdPartyImGuiSdl3 PUBLIC ${imgui_SOURCE_DIR}/backends)
target_link_libraries(HoroThirdPartyImGuiSdl3 PUBLIC HoroThirdPartyImGui ${HORO_SDL3_TARGET})

if(HORO_BUILD_RENDER_OPENGL)
    add_library(HoroThirdPartyImGuiOpenGL STATIC
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    )
    add_library(HoroThirdParty::ImGuiOpenGL ALIAS HoroThirdPartyImGuiOpenGL)
    target_compile_features(HoroThirdPartyImGuiOpenGL PUBLIC cxx_std_20)
    target_include_directories(HoroThirdPartyImGuiOpenGL PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
    )
    target_compile_definitions(HoroThirdPartyImGuiOpenGL PUBLIC GL_SILENCE_DEPRECATION)
    target_link_libraries(HoroThirdPartyImGuiOpenGL PUBLIC HoroThirdPartyImGui OpenGL::GL)
endif()

# The native encoder borrows Horo's command buffer and exact retired frame slot.
# Transform a pinned copy in BUILD; never patch FetchContent's shared source.
if(HORO_BUILD_RENDER_VULKAN AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_horo_imgui_vulkan_slots
        "${CMAKE_CURRENT_BINARY_DIR}/generated/imgui-vulkan/imgui_impl_vulkan_horo.cpp")
    add_custom_command(
        OUTPUT "${_horo_imgui_vulkan_slots}"
        COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/scripts/project.py" imgui-vulkan-slots
            --source "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp"
            --output "${_horo_imgui_vulkan_slots}"
        DEPENDS
            "${PROJECT_SOURCE_DIR}/scripts/project.py"
            "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp"
        COMMENT "Prepare pinned ImGui Vulkan encoder for canonical Horo slots"
        VERBATIM
    )
    add_library(HoroThirdPartyImGuiVulkan STATIC "${_horo_imgui_vulkan_slots}")
    add_library(HoroThirdParty::ImGuiVulkan ALIAS HoroThirdPartyImGuiVulkan)
    target_compile_features(HoroThirdPartyImGuiVulkan PUBLIC cxx_std_20)
    target_include_directories(HoroThirdPartyImGuiVulkan PUBLIC ${imgui_SOURCE_DIR}/backends)
    target_compile_definitions(HoroThirdPartyImGuiVulkan PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
    target_link_libraries(HoroThirdPartyImGuiVulkan PUBLIC HoroThirdPartyImGui Vulkan::Headers)
endif()

if(HORO_BUILD_RENDER_METAL)
    add_library(HoroThirdPartyImGuiMetal STATIC
        ${imgui_SOURCE_DIR}/backends/imgui_impl_metal.mm
    )
    add_library(HoroThirdParty::ImGuiMetal ALIAS HoroThirdPartyImGuiMetal)
    target_compile_features(HoroThirdPartyImGuiMetal PUBLIC cxx_std_20)
    target_compile_options(HoroThirdPartyImGuiMetal PRIVATE -fobjc-arc)
    target_include_directories(HoroThirdPartyImGuiMetal PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
    )
    target_link_libraries(HoroThirdPartyImGuiMetal PUBLIC
        HoroThirdPartyImGui
        "-framework Metal"
        "-framework QuartzCore"
    )
endif()
