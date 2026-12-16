#
# Install script of the Web Engine SDK (cmake/WebSdk.cmake): copies the dependency archives of the game runner's link
# edge to lib/owl_third_party/ and writes OwlEngineWebDependencies.cmake, which OwlEngineConfig.cmake includes.
#
if (NOT OWL_WEB_NINJA OR NOT OWL_WEB_RUNNER)
    message(FATAL_ERROR "WebSdk: OWL_WEB_NINJA and OWL_WEB_RUNNER must be set.")
endif ()
file(STRINGS "${OWL_WEB_NINJA}" _owl_edge REGEX "^build ${OWL_WEB_RUNNER}: ")
if (NOT _owl_edge)
    message(FATAL_ERROR "WebSdk: no link edge of ${OWL_WEB_RUNNER} in ${OWL_WEB_NINJA}; build the runner first.")
endif ()
# The implicit inputs, between `|` and `||`: the archives, the ones of the tree (relative paths) left out.
string(REGEX REPLACE "^[^|]*\\| " "" _owl_inputs "${_owl_edge}")
string(REGEX REPLACE " \\|\\|.*$" "" _owl_inputs "${_owl_inputs}")
string(REPLACE " " ";" _owl_inputs "${_owl_inputs}")
set(_owl_destination "${CMAKE_INSTALL_PREFIX}/lib/owl_third_party")
set(_owl_libraries "")
foreach (_owl_input IN LISTS _owl_inputs)
    if (_owl_input MATCHES "\\.a$" AND IS_ABSOLUTE "${_owl_input}")
        # A Conan archive can be a link (libpng.a -> libpng16.a): its target is copied under the link's name.
        cmake_path(GET _owl_input FILENAME _owl_name)
        file(REAL_PATH "${_owl_input}" _owl_file)
        file(MAKE_DIRECTORY "${_owl_destination}")
        file(COPY_FILE "${_owl_file}" "${_owl_destination}/${_owl_name}" ONLY_IF_DIFFERENT)
        string(APPEND _owl_libraries "\n        \"\${_owl_sdk_archives}/${_owl_name}\"")
    endif ()
endforeach ()
if (NOT _owl_libraries)
    message(FATAL_ERROR "WebSdk: the link edge of ${OWL_WEB_RUNNER} lists no dependency archive.")
endif ()
set(_owl_compile "")
foreach (_owl_option IN LISTS OWL_WEB_COMPILE_OPTIONS)
    string(APPEND _owl_compile " \"${_owl_option}\"")
endforeach ()
set(_owl_link "")
foreach (_owl_option IN LISTS OWL_WEB_LINK_OPTIONS)
    string(APPEND _owl_link "\n        \"${_owl_option}\"")
endforeach ()
file(WRITE "${CMAKE_INSTALL_PREFIX}/lib/cmake/OwlEngine/OwlEngineWebDependencies.cmake"
        "# The dependencies of the static Web engine, written by the install (cmake/WebSdkInstall.cmake).
cmake_path(SET _owl_sdk_archives NORMALIZE \"\${CMAKE_CURRENT_LIST_DIR}/../../owl_third_party\")
set_property(TARGET Owl::OwlEngine APPEND PROPERTY INTERFACE_LINK_LIBRARIES${_owl_libraries})
set_property(TARGET Owl::OwlEngine APPEND PROPERTY INTERFACE_COMPILE_OPTIONS${_owl_compile})
set_property(TARGET Owl::OwlEngine APPEND PROPERTY INTERFACE_LINK_OPTIONS${_owl_link})
# The engine types register from static initialisers nothing references: the program takes the whole archive.
set_property(TARGET Owl::OwlEngine APPEND PROPERTY INTERFACE_LINK_OPTIONS
        \"LINKER:--whole-archive\" \"\$<TARGET_FILE:Owl::OwlEngine>\" \"LINKER:--no-whole-archive\")
unset(_owl_sdk_archives)
")
message(STATUS "WebSdk: dependency archives installed in ${_owl_destination}.")
