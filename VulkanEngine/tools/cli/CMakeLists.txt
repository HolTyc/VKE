# Only the disposable worker loads native game or test libraries.
find_package(PNG REQUIRED)
add_executable(vke-runner Runner.cpp Pictures.cpp ${PROJECT_SOURCE_DIR}/editor/src/Project.cpp)
target_include_directories(vke-runner PRIVATE ${PROJECT_SOURCE_DIR}/editor/src ${PROJECT_SOURCE_DIR}/engine/src/serial
    ${PROJECT_SOURCE_DIR}/engine/src/net)
target_link_libraries(vke-runner PRIVATE -Wl,--whole-archive vke -Wl,--no-whole-archive
    PNG::PNG nlohmann_json::nlohmann_json)
set_target_properties(vke-runner PROPERTIES ENABLE_EXPORTS ON RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
add_dependencies(vke-editor vke-runner)

add_executable(vke-cli Main.cpp Commands.cpp Build.cpp Mcp.cpp
    ${PROJECT_SOURCE_DIR}/editor/src/Project.cpp ${PROJECT_SOURCE_DIR}/editor/src/Package.cpp)
set_target_properties(vke-cli PROPERTIES OUTPUT_NAME vke RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_include_directories(vke-cli PRIVATE ${PROJECT_SOURCE_DIR}/editor/src)
target_compile_definitions(vke-cli PRIVATE
    VKE_EDITOR_TEMPLATE_DIR="${PROJECT_SOURCE_DIR}/editor/templates"
    VKE_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs"
    VKE_PLAYER_DIR="${CMAKE_BINARY_DIR}/player")
target_link_libraries(vke-cli PRIVATE vke-core)
add_dependencies(vke-cli vke-runner vke-player)
