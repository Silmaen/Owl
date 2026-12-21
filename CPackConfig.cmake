#
# Packaging configuration
#
# Packaging configuration: every tree can run `cpack`, which writes one archive per component, `OwlEngine-…` (the
# SDK) and, when the editor is built, `OwlNest-…` (the application).
include(GNUInstallDirs)
# Install CMake export targets
install(EXPORT OwlEngineTargets
        FILE OwlEngineTargets.cmake
        NAMESPACE Owl::
        DESTINATION lib/cmake/OwlEngine
        COMPONENT Engine)
# Owl::Gui in a file of its own: OwlEngineConfig.cmake loads it (and imgui) only for the Gui component.
if (${PROJECT_PREFIX}_MODULE_GUI)
    install(EXPORT OwlEngineGuiTargets
            FILE OwlEngineGuiTargets.cmake
            NAMESPACE Owl::
            DESTINATION lib/cmake/OwlEngine
            COMPONENT Engine)
endif ()
# The engine modules built in, as find_package(OwlEngine COMPONENTS ...) names them.
set(${PROJECT_PREFIX}_PACKAGE_MODULES "")
foreach (_owl_module Render Physics Audio Network Script Gui)
    string(TOUPPER "${_owl_module}" _owl_module_upper)
    if (${PROJECT_PREFIX}_MODULE_${_owl_module_upper})
        list(APPEND ${PROJECT_PREFIX}_PACKAGE_MODULES ${_owl_module})
    endif ()
endforeach ()
unset(_owl_module)
unset(_owl_module_upper)
# Create file for use of find_package
include(CMakePackageConfigHelpers)
write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/OwlEngineConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY AnyNewerVersion
)
configure_package_config_file(
        ${CMAKE_CURRENT_LIST_DIR}/cmake/config/OwlEngineConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/OwlEngineConfig.cmake
        INSTALL_DESTINATION lib/cmake/OwlEngine)
install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/OwlEngineConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/OwlEngineConfigVersion.cmake
        DESTINATION lib/cmake/OwlEngine
        COMPONENT Engine)

set(CPACK_PACKAGE_NAME "Owl")
set(CPACK_PACKAGE_VENDOR "${${PROJECT_PREFIX}_AUTHOR}")
set(CPACK_PACKAGE_VERSION_MAJOR ${CMAKE_PROJECT_VERSION_MAJOR})
set(CPACK_PACKAGE_VERSION_MINOR ${CMAKE_PROJECT_VERSION_MINOR})
set(CPACK_PACKAGE_VERSION_PATCH ${CMAKE_PROJECT_VERSION_PATCH})
set(CPACK_PACKAGE_VERSION "${CPACK_PACKAGE_VERSION_MAJOR}.${CPACK_PACKAGE_VERSION_MINOR}.${CPACK_PACKAGE_VERSION_PATCH}")
# OWL_GIT_HASH (abbreviated commit of the configured tree) comes from cmake/BaseConfig.cmake.
if (${PROJECT_PREFIX}_PACK_TIME)
    string(TIMESTAMP NOW "-%Y%m%d_%H%M")
endif ()

if (${PROJECT_PREFIX}_DISTRIBUTION)
    set(${PROJECT_PREFIX}_OS_VERSION "${${PROJECT_PREFIX}_DISTRIBUTION}")
else ()

    if (${PROJECT_PREFIX}_PLATFORM_ANDROID)
        set(${PROJECT_PREFIX}_OS_VERSION "${CMAKE_SYSTEM_VERSION}")
    elseif (${PROJECT_PREFIX}_PLATFORM_IOS OR ${PROJECT_PREFIX}_PLATFORM_MACOS)
        set(${PROJECT_PREFIX}_OS_VERSION "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif ()
endif ()

if (${PROJECT_PREFIX}_GLIBC_STR)
    set(_owl_package_suffix "${CPACK_PACKAGE_VERSION}${NOW}-${${PROJECT_PREFIX}_GIT_HASH}-${${PROJECT_PREFIX}_PLATFORM_STR}-${${PROJECT_PREFIX}_GLIBC_STR}-${${PROJECT_PREFIX}_ARCH_STR}")
else ()
    set(_owl_package_suffix "${CPACK_PACKAGE_VERSION}${NOW}-${${PROJECT_PREFIX}_GIT_HASH}-${${PROJECT_PREFIX}_PLATFORM_STR}-${${PROJECT_PREFIX}_ARCH_STR}")
endif ()
if (NOT ${PROJECT_PREFIX}_BUILD_SHARED)
    set(_owl_package_suffix "${_owl_package_suffix}-static")
endif ()
set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${_owl_package_suffix}")

set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
# Every entry of an archive goes under one top-level folder of the name of the archive (`OwlEngine-…`, `OwlNest-…`):
# CPack names it after the package, the post-build script after the archive.
set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_POST_BUILD_SCRIPTS "${CMAKE_CURRENT_LIST_DIR}/cmake/CPackTopFolder.cmake")
# The NDK toolchain compiles with debug information in every build type: the SDK ships stripped binaries (the engine
# goes from about 530 MB to 21 MB).
if (${PROJECT_PREFIX}_PLATFORM_ANDROID)
    set(CPACK_STRIP_FILES TRUE)
endif ()
set(CPACK_COMPONENTS_ALL Engine)
set(CPACK_ARCHIVE_ENGINE_FILE_NAME "OwlEngine-${_owl_package_suffix}")
if (${PROJECT_PREFIX}_BUILD_NEST)
    list(APPEND CPACK_COMPONENTS_ALL Nest)
    set(CPACK_ARCHIVE_NEST_FILE_NAME "OwlNest-${_owl_package_suffix}")
endif ()
message(STATUS "PACKAGING Expected packages: ${CPACK_ARCHIVE_ENGINE_FILE_NAME} ${CPACK_ARCHIVE_NEST_FILE_NAME}")

if (${PROJECT_PREFIX}_PLATFORM_WINDOWS)
    set(CPACK_GENERATOR "ZIP")
else ()
    set(CPACK_GENERATOR "TGZ")
endif ()

message(STATUS "Using ${CPACK_GENERATOR} Package generator")
