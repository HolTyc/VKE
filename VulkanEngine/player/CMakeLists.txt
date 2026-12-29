# vke-player: runs a packaged project without the editor. Linked like the
# editor, because compiled scripts resolve engine symbols from the executable.
if(APPLE)
    return()
endif()

add_executable(vke-player src/main.cpp ${PROJECT_SOURCE_DIR}/editor/src/Project.cpp)
target_include_directories(vke-player PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
target_link_libraries(vke-player PRIVATE
    -Wl,--whole-archive vke -Wl,--no-whole-archive nlohmann_json::nlohmann_json)
# Everything a game needs next to it lives in this folder. The library path is
# relative, so that it works wherever the game ends up.
set_target_properties(vke-player PROPERTIES
    ENABLE_EXPORTS ON
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/player
    SKIP_BUILD_RPATH ON
    LINK_FLAGS "-Wl,--enable-new-dtags,-rpath,'$ORIGIN/lib'")

# GLFW is the one library a player's computer is unlikely to have.
get_target_property(VKE_GLFW_TYPE glfw TYPE)
if(NOT VKE_GLFW_TYPE STREQUAL "STATIC_LIBRARY")
    add_custom_command(TARGET vke-player POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/player/lib
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:glfw>
                ${CMAKE_BINARY_DIR}/player/lib/$<TARGET_SONAME_FILE_NAME:glfw>)
endif()
