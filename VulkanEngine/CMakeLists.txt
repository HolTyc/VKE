cmake_minimum_required(VERSION 3.21)
project(VulkanEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------- dependencies
find_package(Vulkan REQUIRED)
find_package(glfw3 3.3 REQUIRED)
find_package(glm QUIET) # header-only; falls back to system include path

include(FetchContent)

FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.8
    GIT_SHALLOW    TRUE)

FetchContent_Declare(tinyobjloader
    GIT_REPOSITORY https://github.com/tinyobjloader/tinyobjloader.git
    GIT_TAG        v2.0.0rc13
    GIT_SHALLOW    TRUE)

FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

FetchContent_MakeAvailable(imgui tinyobjloader json)

# cgltf (single header) for binary glTF (.glb) models. Download only — the
# implementation is compiled inside engine/src/scene/CollisionMesh.cpp.
FetchContent_Declare(cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG        v1.14
    GIT_SHALLOW    TRUE)
FetchContent_GetProperties(cgltf)
if(NOT cgltf_POPULATED)
    FetchContent_Populate(cgltf)
endif()

# miniaudio (single header) for vke::Audio. Some projects use it directly.
FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG        0.11.21
    GIT_SHALLOW    TRUE)
FetchContent_GetProperties(miniaudio)
if(NOT miniaudio_POPULATED)
    FetchContent_Populate(miniaudio)
endif()
find_package(Threads REQUIRED)

# Dear ImGui core + GLFW/Vulkan backends, built as a static library.
add_library(imgui_vulkan STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(imgui_vulkan PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/misc/cpp
    ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui_vulkan PUBLIC Vulkan::Vulkan glfw)

# ------------------------------------------------------ shaders (GLSL -> SPIR-V)
find_program(GLSLANG_VALIDATOR glslangValidator REQUIRED)

file(GLOB SHADER_SOURCES CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/assets/shaders/*.vert
    ${PROJECT_SOURCE_DIR}/assets/shaders/*.frag)
# Included by shaders, here and in projects.
file(GLOB VKE_SHADER_INCLUDES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/assets/shaders/*.glsl)

set(SPIRV_OUTPUTS)
foreach(INCLUDED ${VKE_SHADER_INCLUDES})
    get_filename_component(NAME ${INCLUDED} NAME)
    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/assets/shaders/${NAME}
        COMMAND ${CMAKE_COMMAND} -E copy ${INCLUDED} ${CMAKE_BINARY_DIR}/assets/shaders/${NAME}
        DEPENDS ${INCLUDED})
    list(APPEND SPIRV_OUTPUTS ${CMAKE_BINARY_DIR}/assets/shaders/${NAME})
endforeach()
foreach(SHADER ${SHADER_SOURCES})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    set(SPV ${CMAKE_BINARY_DIR}/assets/shaders/${SHADER_NAME}.spv)
    add_custom_command(
        OUTPUT ${SPV}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/assets/shaders
        COMMAND ${GLSLANG_VALIDATOR} -V ${SHADER} -o ${SPV}
        DEPENDS ${SHADER} ${VKE_SHADER_INCLUDES}
        COMMENT "Compiling shader ${SHADER_NAME}")
    list(APPEND SPIRV_OUTPUTS ${SPV})
endforeach()
add_custom_target(vke_shaders ALL DEPENDS ${SPIRV_OUTPUTS})

# ---------------------------------------------------------------- engine (vke)
file(GLOB_RECURSE VKE_SOURCES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/engine/src/*.cpp)

# Shared, windowless project and simulation code. The same object files
# also go into the full static library for whole-archive script exports.
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/engine/src/serial/*.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/tools/*.cpp)
foreach(name IN ITEMS core/Core core/File core/Input core/Trace scene/Scene
                      scene/Physics scene/Portal scene/CollisionMesh scene/Shapes scene/Navigation
                      scene/SpriteShadows
                      script/ScriptHost script/ScriptSchema script/GameProcess
                      net/Lockstep game/SpriteAnimation)
    list(APPEND CORE_SOURCES ${PROJECT_SOURCE_DIR}/engine/src/${name}.cpp)
endforeach()
list(REMOVE_ITEM VKE_SOURCES ${CORE_SOURCES})
add_library(vke-core-objects OBJECT ${CORE_SOURCES})
target_include_directories(vke-core-objects PUBLIC ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(vke-core-objects PUBLIC GLM_FORCE_RADIANS GLM_FORCE_DEPTH_ZERO_TO_ONE)
target_include_directories(vke-core-objects PRIVATE ${cgltf_SOURCE_DIR}) # reads level meshes
target_link_libraries(vke-core-objects PUBLIC tinyobjloader nlohmann_json::nlohmann_json Threads::Threads ${CMAKE_DL_LIBS})
if(TARGET glm::glm)
    target_link_libraries(vke-core-objects PUBLIC glm::glm)
endif()
add_library(vke-core STATIC)
target_link_libraries(vke-core PUBLIC vke-core-objects vke-paths)
add_library(vke STATIC ${VKE_SOURCES} $<TARGET_OBJECTS:vke-core-objects>)
target_include_directories(vke PUBLIC ${PROJECT_SOURCE_DIR}/engine/include)
target_include_directories(vke PRIVATE ${cgltf_SOURCE_DIR})
target_include_directories(vke SYSTEM PRIVATE ${miniaudio_SOURCE_DIR})
target_include_directories(vke PRIVATE ${tinyobjloader_SOURCE_DIR}/examples/viewer) # stb_image.h for CPU-baked GLB base colors
target_link_libraries(vke PUBLIC Vulkan::Vulkan glfw imgui_vulkan tinyobjloader)
target_link_libraries(vke PRIVATE nlohmann_json::nlohmann_json) # json stays out of public headers
target_link_libraries(vke PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m) # audio
if(TARGET glm::glm)
    target_link_libraries(vke PUBLIC glm::glm)
endif()
target_compile_definitions(vke PUBLIC
    GLM_FORCE_RADIANS
    GLM_FORCE_DEPTH_ZERO_TO_ONE)

# ScriptHost shells out to g++ to hot-compile project scripts; it needs the
# engine (and glm, when not on the default include path) header locations.
set(VKE_GLM_INC "")
if(TARGET glm::glm)
    get_target_property(VKE_GLM_INC glm::glm INTERFACE_INCLUDE_DIRECTORIES)
endif()
if(NOT VKE_GLM_INC)
    # Some glm packages (e.g. installed 1.0.1) export the target without the
    # include property — locate the headers directly so hot-compiled editor
    # scripts still find <glm/glm.hpp>.
    find_path(VKE_GLM_INC glm/glm.hpp)
endif()
if(NOT VKE_GLM_INC)
    set(VKE_GLM_INC "")
endif()
# Vulkan headers may live off the default include path too (engine headers
# include <vulkan/vulkan.h>), so scripts get that directory as well.
set(VKE_SCRIPT_INC "${VKE_GLM_INC}")
if(Vulkan_INCLUDE_DIRS)
    list(APPEND VKE_SCRIPT_INC ${Vulkan_INCLUDE_DIRS})
endif()
# ':'-joined ( ';' would splinter the -D value in the generated shell command)
list(JOIN VKE_SCRIPT_INC ":" VKE_SCRIPT_INC)
add_library(vke-paths STATIC ${PROJECT_SOURCE_DIR}/engine/paths/BuildPaths.cpp)
target_include_directories(vke-paths PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(vke-paths PRIVATE
    VKE_ASSET_DIR="${CMAKE_BINARY_DIR}/assets"
    VKE_ENGINE_INCLUDE_DIR="${PROJECT_SOURCE_DIR}/engine/include"
    VKE_GLM_INCLUDE_DIR="${VKE_SCRIPT_INC}")
target_link_libraries(vke PUBLIC vke-paths)
add_dependencies(vke vke_shaders)

# ------------------------------------------------------------- game projects
# Every projects/<name>/CMakeLists.txt is added automatically; inside it call
# vke_add_project(<name>) — see cmake/VkeProject.cmake for the expected layout.
include(cmake/VkeProject.cmake)

file(GLOB VKE_PROJECT_LISTS ${PROJECT_SOURCE_DIR}/projects/*/CMakeLists.txt)
foreach(PROJECT_LIST ${VKE_PROJECT_LISTS})
    get_filename_component(PROJECT_DIR ${PROJECT_LIST} DIRECTORY)
    add_subdirectory(${PROJECT_DIR})
endforeach()

# ------------------------------------------------------------------ editor
add_subdirectory(editor)
add_subdirectory(player)

# ------------------------------------------------------------------- tools
# vke-rendezvous: PIN introduction server for internet multiplayer (also
# buildable standalone on a VPS — see tools/rendezvous/main.cpp).
add_subdirectory(tools/rendezvous)
if(TARGET vke-editor)
    add_subdirectory(tools/cli)
endif()
