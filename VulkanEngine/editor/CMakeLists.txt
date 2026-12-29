# vke-editor: the standalone engine editor. Added explicitly (not via the
# projects/ auto-discovery) because hot-reloaded game scripts dlopen against
# this executable: every engine symbol must end up in its dynamic symbol table,
# hence whole-archive linking + ENABLE_EXPORTS.
#
# Linux-only for now: the whole-archive flags below are GNU-ld syntax and the
# script hot-reload pipeline shells out to g++ producing .so files. Games in
# projects/ build and run fine on macOS without it.

if(APPLE)
    message(STATUS "vke-editor: skipped on macOS (games in projects/ still build)")
    return()
endif()

file(GLOB_RECURSE EDITOR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
list(FILTER EDITOR_SOURCES EXCLUDE REGEX "/src/main\\.cpp$")

# Everything but main(), shared with the tests that drive the editor.
add_library(vke-editor-objects OBJECT ${EDITOR_SOURCES})
target_link_libraries(vke-editor-objects PUBLIC vke nlohmann_json::nlohmann_json)
target_include_directories(vke-editor-objects PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(vke-editor-objects PUBLIC
    VKE_EDITOR_TEMPLATE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/templates"
    VKE_PLAYER_DIR="${CMAKE_BINARY_DIR}/player")

add_executable(vke-editor src/main.cpp $<TARGET_OBJECTS:vke-editor-objects>)
add_dependencies(vke-editor vke-player) # copied into packaged games
set_target_properties(vke-editor PROPERTIES
    ENABLE_EXPORTS ON  # --export-dynamic: scripts.so resolves vke symbols from the exe
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

target_link_libraries(vke-editor PRIVATE
    -Wl,--whole-archive vke -Wl,--no-whole-archive
    nlohmann_json::nlohmann_json)

# Use the typeface already shipped with our pinned Dear ImGui sources.
configure_file(${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf
               ${CMAKE_BINARY_DIR}/assets/editor/Roboto-Medium.ttf COPYONLY)
