vke_add_project(shooter)

# miniaudio (single header) for the synthesized sound effects — same pinned
# version as backrooms so FetchContent reuses one download.
include(FetchContent)
FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG        0.11.21
    GIT_SHALLOW    TRUE)
FetchContent_GetProperties(miniaudio)
if(NOT miniaudio_POPULATED)
    FetchContent_Populate(miniaudio)
endif()

target_include_directories(shooter PRIVATE ${miniaudio_SOURCE_DIR})
# stb_image.h for the runtime normal/specular-map bake (Bake.hpp); the
# implementation is already compiled into libvke.
target_include_directories(shooter PRIVATE ${tinyobjloader_SOURCE_DIR}/examples/viewer)
find_package(Threads REQUIRED)
target_link_libraries(shooter PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
