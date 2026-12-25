#
# Consumer of the installed OwlEngine package: no Owl build setting may leak into this project.
#
cmake_minimum_required(VERSION 4.4)
project(OwlTestPackage LANGUAGES CXX)

# OWL_TEST_GUI: the package was built with the Gui module (owlengine option `gui`).
option(OWL_TEST_GUI "Check the Owl::Gui component too" ON)
if (OWL_TEST_GUI)
    find_package(OwlEngine CONFIG REQUIRED COMPONENTS Gui)
else ()
    find_package(OwlEngine CONFIG REQUIRED)
endif ()

# <owl.h> with Owl::OwlEngine alone: EnTT is its only public dependency (no imgui, no rapidyaml).
add_executable(owl_test_package main.cpp)
target_link_libraries(owl_test_package PRIVATE Owl::OwlEngine)

# A native plugin on the plugin headers of the SDK alone (`app/plugin/Plugin.h`, no engine library), which
# owl_test_package opens and checks; the Web loads no plugin at run time.
if (NOT EMSCRIPTEN)
    add_library(owl_test_plugin MODULE plugin.cpp)
    set_target_properties(owl_test_plugin PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
    target_compile_features(owl_test_plugin PRIVATE cxx_std_23)
    target_include_directories(owl_test_plugin PRIVATE
            $<TARGET_PROPERTY:Owl::OwlEngine,INTERFACE_INCLUDE_DIRECTORIES>)
    add_dependencies(owl_test_package owl_test_plugin)
    target_compile_definitions(owl_test_package PRIVATE OWL_TEST_PLUGIN="$<TARGET_FILE:owl_test_plugin>")
endif ()

# <owlgui.h> with the optional Owl::Gui target, which brings imgui.
if (OWL_TEST_GUI)
    add_executable(owl_test_package_gui gui_main.cpp)
    target_link_libraries(owl_test_package_gui PRIVATE Owl::Gui)
endif ()
