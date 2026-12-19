#
# What the Engine SDK carries besides the engine, so that a consumer needs nothing else (no Conan, no package of its
# own): the headers of the public dependencies (EnTT, and imgui for Owl::Gui) under include/owl_third_party/, the
# imgui library, and the third-party runtime the engine loads (lib/ on Linux and Android, bin/ on Windows).
# OwlEngineConfig.cmake defines EnTT::EnTT and imgui::imgui from them when the consumer has not. Included from the
# engine's folder, where the imported targets of its dependencies are visible; the library names go to the cache for
# the package configuration (CPackConfig.cmake).
#

# The root folder of the Conan package behind an imported target: the parent of its include folder.
function(owl_sdk_package_root TARGET OUT)
    get_target_property(_includes ${TARGET} INTERFACE_INCLUDE_DIRECTORIES)
    # CMakeDeps writes $<$<CONFIG:Release>:path>; the third parties are Release in every build type.
    string(REGEX REPLACE "\\$<\\$<CONFIG:[A-Za-z]*>:([^>]*)>" "\\1" _includes "${_includes}")
    list(GET _includes 0 _include)
    if (NOT IS_DIRECTORY "${_include}")
        message(FATAL_ERROR "SDK: no include folder for ${TARGET} (${_includes}).")
    endif ()
    cmake_path(GET _include PARENT_PATH _root)
    set(${OUT} "${_root}" PARENT_SCOPE)
endfunction()

owl_sdk_package_root(EnTT::EnTT _owl_entt_root)
install(DIRECTORY "${_owl_entt_root}/include/entt"
        DESTINATION include/owl_third_party
        COMPONENT Engine)

set(_owl_sdk_imgui_library "")
set(_owl_sdk_imgui_implib "")
if (${PROJECT_PREFIX}_MODULE_GUI)
    owl_sdk_package_root(imgui::imgui _owl_imgui_root)
    # The headers of the imgui package (imgui.h includes its configuration and export headers).
    file(GLOB _owl_imgui_headers "${_owl_imgui_root}/include/*.h")
    install(FILES ${_owl_imgui_headers}
            DESTINATION include/owl_third_party
            COMPONENT Engine)
    # The shared imgui (one context for the engine and its consumer), installed from its package: a `conan create`
    # build does not copy the runtime next to its binaries. Its import library on Windows goes to lib/.
    if (${PROJECT_PREFIX}_PLATFORM_WINDOWS)
        file(GLOB _owl_imgui_implib "${_owl_imgui_root}/lib/*imgui*.dll.a" "${_owl_imgui_root}/lib/*imgui*.lib")
        file(GLOB _owl_imgui_dll "${_owl_imgui_root}/bin/*imgui*.dll")
        if (NOT _owl_imgui_implib OR NOT _owl_imgui_dll)
            message(FATAL_ERROR "SDK: no imgui import library or DLL in ${_owl_imgui_root}.")
        endif ()
        install(FILES ${_owl_imgui_implib} DESTINATION lib COMPONENT Engine)
        install(FILES ${_owl_imgui_dll} DESTINATION bin COMPONENT Engine)
        cmake_path(GET _owl_imgui_implib FILENAME _owl_sdk_imgui_implib)
        cmake_path(GET _owl_imgui_dll FILENAME _owl_sdk_imgui_library)
    elseif (${PROJECT_PREFIX}_PLATFORM_WEB)
        # The static imgui is one of the dependency archives the Web SDK copies to lib/owl_third_party/ (WebSdk.cmake).
        set(_owl_sdk_imgui_library "owl_third_party/libimgui.a")
    else ()
        file(GLOB _owl_imgui_library "${_owl_imgui_root}/lib/libimgui.so")
        if (NOT _owl_imgui_library)
            message(FATAL_ERROR "SDK: no libimgui.so in ${_owl_imgui_root}/lib.")
        endif ()
        install(FILES ${_owl_imgui_library} DESTINATION lib COMPONENT Engine)
        cmake_path(GET _owl_imgui_library FILENAME _owl_sdk_imgui_library)
    endif ()
endif ()

set(${PROJECT_PREFIX}_SDK_IMGUI_LIBRARY "${_owl_sdk_imgui_library}" CACHE INTERNAL "imgui runtime file of the SDK")
set(${PROJECT_PREFIX}_SDK_IMGUI_IMPLIB "${_owl_sdk_imgui_implib}" CACHE INTERNAL "imgui import library of the SDK")

# The third-party runtime, with the engine: on Android the stripped libraries the runner archive packs (the NDK's
# libc++_shared.so included), elsewhere the ones the build copied next to the binaries.
if (${PROJECT_PREFIX}_PLATFORM_ANDROID)
    install(DIRECTORY "${CMAKE_BINARY_DIR}/android-runner/lib/arm64-v8a/"
            DESTINATION lib
            COMPONENT Engine
            FILES_MATCHING PATTERN "*.so"
            PATTERN "libOwl*" EXCLUDE)
    return()
endif ()
if (${PROJECT_PREFIX}_PLATFORM_WINDOWS)
    set(_owl_sdk_runtime_to bin)
else ()
    set(_owl_sdk_runtime_to lib)
endif ()
install(CODE "set(OWL_RUNTIME_FROM \"${CMAKE_BINARY_DIR}/bin\")\nset(OWL_RUNTIME_TO \"${_owl_sdk_runtime_to}\")"
        COMPONENT Engine)
install(SCRIPT ${CMAKE_SOURCE_DIR}/cmake/InstallRuntime.cmake COMPONENT Engine)
unset(_owl_sdk_runtime_to)
