# Script mode: fails when a Windows program imports a DLL found neither next to it nor on the system.
# -DOWL_CHECK_FILE=<program> -DOWL_CHECK_DIR=<its folder> -DOWL_CHECK_OBJDUMP=<objdump>
cmake_policy(SET CMP0207 NEW)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM "windows+pe")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL "objdump")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${OWL_CHECK_OBJDUMP}")
file(TO_CMAKE_PATH "$ENV{SystemRoot}" _owl_system_root)
file(GET_RUNTIME_DEPENDENCIES
        EXECUTABLES "${OWL_CHECK_FILE}"
        DIRECTORIES "${OWL_CHECK_DIR}" "${_owl_system_root}/System32" "${_owl_system_root}"
        PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
        POST_EXCLUDE_REGEXES "[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\]"
        RESOLVED_DEPENDENCIES_VAR _owl_resolved
        UNRESOLVED_DEPENDENCIES_VAR _owl_unresolved)
if (_owl_unresolved)
    list(JOIN _owl_unresolved ", " _owl_missing)
    message(FATAL_ERROR "${OWL_CHECK_FILE} needs DLLs that $<TARGET_RUNTIME_DLLS> did not copy: ${_owl_missing}.")
endif ()
