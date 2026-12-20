# vke-rendezvous: the PIN introduction server for internet multiplayer.
# Deliberately engine-free (no Vulkan/GLFW/glm) so it builds and runs on a
# bare headless VPS; it shares only the wire protocol header with the engine.
add_executable(vke-rendezvous main.cpp)
target_include_directories(vke-rendezvous PRIVATE ${PROJECT_SOURCE_DIR}/engine/src/net)
set_target_properties(vke-rendezvous PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
