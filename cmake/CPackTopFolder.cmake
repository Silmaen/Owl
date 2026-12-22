#
# CPack post-build script: the top-level folder of an archive carries the name of the archive.
#
# CPack names the top-level folder of every component archive after CPACK_PACKAGE_FILE_NAME (`Owl-<version>-...`),
# whatever the component: this script renames it to the archive's own name (`OwlEngine-<version>-...`,
# `OwlNest-<version>-...`) so that an unpacked archive gives a folder of the name of the archive.
#
# Run by CPack (CPACK_POST_BUILD_SCRIPTS) after the packaging, with CPACK_PACKAGE_FILES the archives written.
#
foreach (_archive IN LISTS CPACK_PACKAGE_FILES)
    get_filename_component(_file "${_archive}" NAME)
    string(REGEX REPLACE "\\.(tar\\.gz|zip)$" "" _wanted "${_file}")
    execute_process(COMMAND ${CMAKE_COMMAND} -E tar tf "${_archive}"
            OUTPUT_VARIABLE _listing RESULT_VARIABLE _status)
    if (NOT _status EQUAL 0)
        message(FATAL_ERROR "CPackTopFolder: cannot list '${_archive}'.")
    endif ()
    string(REGEX MATCH "^[^/\n]+" _current "${_listing}")
    if (_current STREQUAL "" OR _current STREQUAL _wanted)
        continue()
    endif ()
    set(_work "${_archive}.rename")
    file(REMOVE_RECURSE "${_work}")
    file(MAKE_DIRECTORY "${_work}")
    execute_process(COMMAND ${CMAKE_COMMAND} -E tar xf "${_archive}"
            WORKING_DIRECTORY "${_work}" RESULT_VARIABLE _status)
    if (NOT _status EQUAL 0)
        message(FATAL_ERROR "CPackTopFolder: cannot unpack '${_archive}'.")
    endif ()
    file(RENAME "${_work}/${_current}" "${_work}/${_wanted}")
    if (_file MATCHES "\\.zip$")
        set(_format "--format=zip")
        set(_flags "cf")
    else ()
        set(_format "")
        set(_flags "czf")
    endif ()
    execute_process(COMMAND ${CMAKE_COMMAND} -E tar ${_flags} "${_archive}.new" ${_format} "${_wanted}"
            WORKING_DIRECTORY "${_work}" RESULT_VARIABLE _status)
    if (NOT _status EQUAL 0)
        message(FATAL_ERROR "CPackTopFolder: cannot repack '${_archive}'.")
    endif ()
    file(RENAME "${_archive}.new" "${_archive}")
    file(REMOVE_RECURSE "${_work}")
    message(STATUS "CPackTopFolder: '${_file}' has the top-level folder '${_wanted}'.")
endforeach ()

# The staging tree nests the top-level folder twice (`<folder>/<component>/<folder>/...`): past 260 characters on
# Windows, `git clean` cannot remove it from a runner's checkout. The archives beside it are kept for CPack to copy.
if (DEFINED CPACK_TOPLEVEL_DIRECTORY AND IS_DIRECTORY "${CPACK_TOPLEVEL_DIRECTORY}")
    file(GLOB _staged LIST_DIRECTORIES true "${CPACK_TOPLEVEL_DIRECTORY}/*")
    foreach (_entry IN LISTS _staged)
        if (IS_DIRECTORY "${_entry}")
            file(REMOVE_RECURSE "${_entry}")
        endif ()
    endforeach ()
endif ()
