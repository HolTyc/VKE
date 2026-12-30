cmake_minimum_required(VERSION 3.21)
project(VKE LANGUAGES CXX)

add_subdirectory(VulkanEngine)

include(CTest)
if(BUILD_TESTING AND TARGET vke-editor)
    add_executable(editor-core-tests tests/EditorCore.cpp)
    target_compile_features(editor-core-tests PRIVATE cxx_std_20)
    target_include_directories(editor-core-tests PRIVATE VulkanEngine/editor/src)
    target_link_libraries(editor-core-tests PRIVATE vke)
    add_test(NAME editor_core COMMAND editor-core-tests)

    add_executable(scene-format-tests tests/SceneFormat.cpp)
    target_compile_features(scene-format-tests PRIVATE cxx_std_20)
    target_link_libraries(scene-format-tests PRIVATE vke)
    add_test(NAME scene_format COMMAND scene-format-tests)

    add_executable(gameplay-tests tests/Gameplay.cpp)
    target_compile_features(gameplay-tests PRIVATE cxx_std_20)
    target_link_libraries(gameplay-tests PRIVATE vke)
    add_test(NAME gameplay COMMAND gameplay-tests)

    add_executable(world-tests tests/World.cpp)
    target_compile_features(world-tests PRIVATE cxx_std_20)
    target_include_directories(world-tests PRIVATE VulkanEngine/engine/src)
    target_compile_definitions(world-tests PRIVATE
        VKE_EDITOR_TEMPLATE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine/editor/templates"
        VKE_TEST_MODEL="${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine/projects/shooter/assets/models/kaykit/Knight.glb")
    target_link_libraries(world-tests PRIVATE vke-core)
    add_dependencies(world-tests vke-runner)
    foreach(suite IN ITEMS callbacks shapes characters navigation senses project)
        add_test(NAME world_${suite} COMMAND world-tests ${suite})
        set_tests_properties(world_${suite} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endforeach()

    # Drives the real editor with synthetic input, without opening a window.
    add_executable(editor-workflow-tests tests/EditorWorkflow.cpp $<TARGET_OBJECTS:vke-editor-objects>)
    set_target_properties(editor-workflow-tests PROPERTIES ENABLE_EXPORTS ON)
    target_compile_features(editor-workflow-tests PRIVATE cxx_std_20)
    add_dependencies(editor-workflow-tests vke-player vke-runner)
    target_link_libraries(editor-workflow-tests PRIVATE
        -Wl,--whole-archive vke -Wl,--no-whole-archive nlohmann_json::nlohmann_json)
    target_include_directories(editor-workflow-tests PRIVATE VulkanEngine/editor/src)
    target_compile_definitions(editor-workflow-tests PRIVATE
        VKE_EDITOR_TEMPLATE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine/editor/templates"
        VKE_PLAYER_DIR="${CMAKE_BINARY_DIR}/player"
        VKE_TEST_MODEL="${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine/projects/shooter/assets/models/kaykit/Knight.glb")
    foreach(extra IN ITEMS Schema Collaboration GameFeatures)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${extra}.cpp")
            string(TOLOWER "${extra}" suite)
            if(extra STREQUAL GameFeatures)
                set(suite game_features)
            endif()
            add_executable(${suite}-tests tests/${extra}.cpp)
            target_compile_features(${suite}-tests PRIVATE cxx_std_20)
            target_compile_definitions(${suite}-tests PRIVATE
                VKE_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine"
                VKE_EDITOR_TEMPLATE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine/editor/templates")
            if(extra STREQUAL GameFeatures)
                target_link_libraries(${suite}-tests PRIVATE vke nlohmann_json::nlohmann_json)
            else()
                target_link_libraries(${suite}-tests PRIVATE vke-core)
            endif()
            add_test(NAME ${suite} COMMAND ${suite}-tests)
        endif()
    endforeach()
    foreach(suite IN ITEMS transform recovery hierarchy prefab assets gameplay scripts package portals activity)
        add_test(NAME editor_${suite} COMMAND editor-workflow-tests ${suite})
        set_tests_properties(editor_${suite} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endforeach()

    foreach(template IN ITEMS basic2d basic3d)
        add_test(NAME ${template}_scripts
            COMMAND ${CMAKE_COMMAND}
                -DEDITOR=$<TARGET_FILE:vke-editor>
                -DTEMPLATE=${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine/editor/templates/${template}
                -DPROJECT_DIR=${CMAKE_CURRENT_BINARY_DIR}/Testing/${template}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/TemplateScripts.cmake)
    endforeach()
endif()
