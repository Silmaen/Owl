#
# The Web Engine SDK: the engine is a static library, so the package carries the archives of its dependencies and the
# Emscripten options a program must be compiled and linked with (threads, native exceptions, the emsdk ports). The
# archives are the ones the game runner links (its link edge in build.ninja, read when installing); the options are
# the build's own, from Owl_Base and OwlEnginePrivate.
#
set(_owl_web_compile_options "")
set(_owl_web_link_options "")
foreach (_owl_target ${CMAKE_PROJECT_NAME}_Base ${ENGINE_NAME}Private)
    get_target_property(_owl_options ${_owl_target} INTERFACE_COMPILE_OPTIONS)
    foreach (_owl_option IN LISTS _owl_options)
        if (_owl_option MATCHES "^(-pthread|-fwasm-exceptions|--use-port=.*)$")
            list(APPEND _owl_web_compile_options "${_owl_option}")
        endif ()
    endforeach ()
    get_target_property(_owl_options ${_owl_target} INTERFACE_LINK_OPTIONS)
    foreach (_owl_option IN LISTS _owl_options)
        if (_owl_option MATCHES "^(-pthread|-fwasm-exceptions|--use-port=.*|SHELL:-s .*|-l.*|LINKER:.*)$")
            list(APPEND _owl_web_link_options "${_owl_option}")
        endif ()
    endforeach ()
endforeach ()
list(REMOVE_DUPLICATES _owl_web_compile_options)
list(REMOVE_DUPLICATES _owl_web_link_options)
install(CODE "set(OWL_WEB_NINJA \"${CMAKE_BINARY_DIR}/build.ninja\")
set(OWL_WEB_RUNNER \"bin/${CMAKE_PROJECT_NAME}GameRunner.html\")
set(OWL_WEB_COMPILE_OPTIONS \"${_owl_web_compile_options}\")
set(OWL_WEB_LINK_OPTIONS \"${_owl_web_link_options}\")"
        COMPONENT Engine)
install(SCRIPT ${CMAKE_SOURCE_DIR}/cmake/WebSdkInstall.cmake COMPONENT Engine)
unset(_owl_target)
unset(_owl_option)
unset(_owl_options)
unset(_owl_web_compile_options)
unset(_owl_web_link_options)
