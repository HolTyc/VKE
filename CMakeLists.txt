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

    foreach(template IN ITEMS basic2d basic3d)
        add_test(NAME ${template}_scripts
            COMMAND ${CMAKE_COMMAND}
                -DEDITOR=$<TARGET_FILE:vke-editor>
                -DTEMPLATE=${CMAKE_CURRENT_SOURCE_DIR}/VulkanEngine/editor/templates/${template}
                -DPROJECT_DIR=${CMAKE_CURRENT_BINARY_DIR}/Testing/${template}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/TemplateScripts.cmake)
    endforeach()
endif()
