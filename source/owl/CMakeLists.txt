#
# base library
#

# List or source files
file(GLOB_RECURSE SRCS CONFIGURE_DEPENDS
        *.cpp
)
file(GLOB_RECURSE HDRS_PRIVATE CONFIGURE_DEPENDS
        private/*.h
)
# public headers (those in the package)
file(GLOB_RECURSE HDRS_PUBLIC CONFIGURE_DEPENDS
        public/*.h
)

# ---------========= Optional modules (OWL_MODULE_*) =========---------
# A module turned OFF leaves out its backend sources and third parties. Its public API stays (Null backend, or the
# no-op implementation of `<module>/disabled/`), except Gui whose headers leave the package. OWL_WITH_<MODULE> (0 or
# 1) tells the code, the engine's as the consumers'.
set(_owl_excluded "")
if (NOT ${PROJECT_PREFIX}_MODULE_RENDER OR NOT ${PROJECT_PREFIX}_PLATFORM_WEB)
    list(APPEND _owl_excluded "/private/renderer/gpu/webgpu/")
endif ()
if (${PROJECT_PREFIX}_MODULE_RENDER AND ${PROJECT_PREFIX}_PLATFORM_WEB)
    list(APPEND _owl_excluded "/private/renderer/gpu/(opengl|vulkan)/" "/private/core/external/(opengl46|vma)\\.h$")
endif ()
if (NOT ${PROJECT_PREFIX}_MODULE_RENDER)
    list(APPEND _owl_excluded "/private/renderer/gpu/(opengl|vulkan)/" "/private/(window|input)/glfw/"
            "/private/renderer/utils/shaderFileUtils\\.(cpp|h)$" "/private/core/external/(glfw3|opengl46|lunasvg)\\.h$")
endif ()
# Android: the native activity window and input instead of GLFW, Vulkan only (no OpenGL 4.5), no file dialogue.
if (${PROJECT_PREFIX}_PLATFORM_ANDROID)
    list(APPEND _owl_excluded "/private/renderer/gpu/opengl/" "/private/(window|input)/glfw/"
            "/private/core/external/(glfw3|opengl46)\\.h$" "/private/platform/FileDialog\\.cpp$")
else ()
    list(APPEND _owl_excluded "/private/(window|input|platform)/android/")
endif ()
if (${PROJECT_PREFIX}_MODULE_PHYSICS)
    list(APPEND _owl_excluded "/private/physics/disabled/")
else ()
    list(APPEND _owl_excluded "/private/physics/(PhysicCommand|SolverTaskPool|JoltWorld)\\.(cpp|h)$")
endif ()
if (NOT ${PROJECT_PREFIX}_MODULE_AUDIO)
    list(APPEND _owl_excluded "/private/sound/openal/" "/private/core/external/openal\\.h$")
endif ()
if (NOT ${PROJECT_PREFIX}_MODULE_NETWORK)
    list(APPEND _owl_excluded "/private/network/enet/" "/private/network/websocket/" "/private/core/external/enet\\.h$")
elseif (${PROJECT_PREFIX}_PLATFORM_WEB)
    list(APPEND _owl_excluded "/private/network/enet/" "/private/core/external/enet\\.h$")
endif ()
if (${PROJECT_PREFIX}_MODULE_SCRIPT)
    list(APPEND _owl_excluded "/private/script/disabled/")
else ()
    list(APPEND _owl_excluded "/private/script/(LuaBindings|LuaEngine|LuaNetBindings|ScriptConsole|ScriptEngine|ScriptInstance|ScriptTypeChecker|visual/BindingNodes)\\.cpp$"
            "/private/script/(LuaBindings|LuaEngine|LuaNetBindings)\\.h$"
            "/private/core/external/(lua|luau_analysis)\\.h$")
endif ()
if (NOT ${PROJECT_PREFIX}_MODULE_GUI)
    list(APPEND _owl_excluded "/(private|public)/gui/" "/public/owlgui\\.h$" "/private/core/external/imgui\\.h$")
endif ()
foreach (_owl_regex IN LISTS _owl_excluded)
    list(FILTER SRCS EXCLUDE REGEX "${_owl_regex}")
    list(FILTER HDRS_PRIVATE EXCLUDE REGEX "${_owl_regex}")
    list(FILTER HDRS_PUBLIC EXCLUDE REGEX "${_owl_regex}")
endforeach ()
unset(_owl_regex)
unset(_owl_excluded)
add_library(${ENGINE_NAME}Private INTERFACE)
target_include_directories(${ENGINE_NAME}Private INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/private>)
target_compile_definitions(${ENGINE_NAME}Private INTERFACE ${PROJECT_PREFIX}_ENGINE_BUILD)
target_sources(${ENGINE_NAME}Private INTERFACE ${HDRS_PRIVATE})

# exclude precompiled headers from source
list(REMOVE_ITEM SRCS ${CMAKE_CURRENT_SOURCE_DIR}/private/${PROJECT_PREFIX_LOWER}pch.cpp)
list(REMOVE_ITEM HDRS_PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/private/${PROJECT_PREFIX_LOWER}pch.h)
# precompiled headers
if (NOT ${PROJECT_PREFIX}_ENABLE_CLANG_TIDY)
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/private/${PROJECT_PREFIX_LOWER}pch.h")
        target_precompile_headers(${ENGINE_NAME}Private INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/private/${PROJECT_PREFIX_LOWER}pch.h)
    endif ()
endif ()

if (${PROJECT_PREFIX}_BUILD_SHARED)
    add_library(${ENGINE_NAME} SHARED)
    target_compile_definitions(${ENGINE_NAME} PUBLIC ${PROJECT_PREFIX}_BUILD_SHARED)
    target_compile_definitions(${ENGINE_NAME} PRIVATE ${PROJECT_PREFIX}_BUILD_DLL)
else ()
    add_library(${ENGINE_NAME} STATIC)
    set_target_properties(${ENGINE_NAME} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    # The engine types register from static initialisers that nothing references (extra data, components...): a
    # program takes the whole archive, or the linker drops them and the registries stay empty.
    target_link_options(${ENGINE_NAME} INTERFACE
            "LINKER:--whole-archive" "$<TARGET_FILE:${ENGINE_NAME}>" "LINKER:--no-whole-archive")
endif ()
target_sources(${ENGINE_NAME}
        PRIVATE
        ${SRCS}
        PUBLIC FILE_SET HEADERS
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/public FILES
        ${HDRS_PUBLIC}
)
# The file set puts public/ on the include path of the consumers, and include/ once installed.
set_target_properties(${ENGINE_NAME} PROPERTIES FOLDER "Engine")
# Commit of the configured tree, in a generated header only Core.cpp includes: a new commit rebuilds one file.
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/core/BuildInfo.h
        CONTENT "#pragma once\n#define ${PROJECT_PREFIX}_GIT_COMMIT \"${${PROJECT_PREFIX}_GIT_HASH}\"\n" @ONLY)
target_include_directories(${ENGINE_NAME} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
# Owl_Base carries the project's own warnings (-Weverything, -Werror in CI...) and build settings: in-tree consumers
# (editor, tests) inherit them, the installed package does not. It only exports what the public headers need.
target_link_libraries(${ENGINE_NAME} PUBLIC $<BUILD_INTERFACE:${CMAKE_PROJECT_NAME}_Base>)
target_compile_features(${ENGINE_NAME} PUBLIC cxx_std_23)
foreach (_owl_module RENDER PHYSICS AUDIO NETWORK SCRIPT GUI)
    if (${PROJECT_PREFIX}_MODULE_${_owl_module})
        target_compile_definitions(${ENGINE_NAME} PUBLIC ${PROJECT_PREFIX}_WITH_${_owl_module}=1)
    else ()
        target_compile_definitions(${ENGINE_NAME} PUBLIC ${PROJECT_PREFIX}_WITH_${_owl_module}=0)
    endif ()
endforeach ()
# Engine internals: the GLFW window and input of the render module (the browser's too), with OpenGL where the
# native GPU backends are built.
if (${PROJECT_PREFIX}_MODULE_RENDER AND NOT ${PROJECT_PREFIX}_PLATFORM_ANDROID)
    target_compile_definitions(${ENGINE_NAME}Private INTERFACE ${PROJECT_PREFIX}_WITH_DESKTOP=1)
else ()
    target_compile_definitions(${ENGINE_NAME}Private INTERFACE ${PROJECT_PREFIX}_WITH_DESKTOP=0)
endif ()
unset(_owl_module)
# The GPU backends of the render module: Vulkan (with OpenGL on the desktop) natively, WebGPU in the browser.
if (${PROJECT_PREFIX}_MODULE_RENDER AND NOT ${PROJECT_PREFIX}_PLATFORM_WEB)
    target_compile_definitions(${ENGINE_NAME} PUBLIC ${PROJECT_PREFIX}_WITH_NATIVE_GPU=1 ${PROJECT_PREFIX}_WITH_WEBGPU=0)
elseif (${PROJECT_PREFIX}_MODULE_RENDER)
    target_compile_definitions(${ENGINE_NAME} PUBLIC ${PROJECT_PREFIX}_WITH_NATIVE_GPU=0 ${PROJECT_PREFIX}_WITH_WEBGPU=1)
else ()
    target_compile_definitions(${ENGINE_NAME} PUBLIC ${PROJECT_PREFIX}_WITH_NATIVE_GPU=0 ${PROJECT_PREFIX}_WITH_WEBGPU=0)
endif ()
if (${PROJECT_PREFIX}_PLATFORM_WINDOWS)
    target_compile_definitions(${ENGINE_NAME} INTERFACE $<INSTALL_INTERFACE:${PROJECT_PREFIX}_PLATFORM_WINDOWS>)
elseif (${PROJECT_PREFIX}_PLATFORM_ANDROID)
    target_compile_definitions(${ENGINE_NAME} INTERFACE $<INSTALL_INTERFACE:${PROJECT_PREFIX}_PLATFORM_ANDROID>)
elseif (${PROJECT_PREFIX}_PLATFORM_LINUX)
    target_compile_definitions(${ENGINE_NAME} INTERFACE $<INSTALL_INTERFACE:${PROJECT_PREFIX}_PLATFORM_LINUX>)
endif ()
target_link_libraries(${ENGINE_NAME} PRIVATE ${ENGINE_NAME}Private)
if (${PROJECT_PREFIX}_PLATFORM_LINUX)
    # Export only the OWL_API symbols, as the Windows DLL does, and none of the static third-party libraries.
    set_target_properties(${ENGINE_NAME} PROPERTIES CXX_VISIBILITY_PRESET hidden)
    target_link_options(${ENGINE_NAME} PRIVATE "LINKER:--exclude-libs,ALL")
endif ()

# ---------========= PRIVATE third party =========---------
# core
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE magic_enum REQUIRED)
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE msdf-atlas-gen REQUIRED)
# No unwinder in a browser.
if (NOT ${PROJECT_PREFIX}_PLATFORM_WEB)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE cpptrace REQUIRED)
endif ()
# No native dialogue on Android nor in a browser.
if (NOT ${PROJECT_PREFIX}_PLATFORM_ANDROID AND NOT ${PROJECT_PREFIX}_PLATFORM_WEB)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE nfd REQUIRED)
endif ()
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE stb_image REQUIRED)
# libpng (PNG writing; already a dependency of msdf-atlas-gen)
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE PNG REQUIRED)
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE TinyGLTF REQUIRED MODULE_TARGET "tinygltf::tinygltf")
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE nlohmann_json REQUIRED)
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE ufbx REQUIRED)
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE spdlog REQUIRED)
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE zstd REQUIRED MODULE_TARGET "zstd::libzstd_static")
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE xxHash REQUIRED MODULE_TARGET "xxHash::xxhash")
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE Ktx REQUIRED MODULE_TARGET "KTX::ktx")
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE Taskflow REQUIRED MODULE_TARGET "Taskflow::Taskflow")
# yaml-cpp: the public headers carry YAML as text (renderer/RenderStack.h), never yaml-cpp types
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE yaml-cpp REQUIRED)
# rapidyaml: read side of scenes, prefabs and entity snapshots (core/YamlNode.h); writing stays on yaml-cpp
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE ryml REQUIRED MODULE_TARGET "ryml::ryml")
# fast_float: included by the c4core headers of rapidyaml; the arm64 build does not get it through ryml::ryml
owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE FastFloat REQUIRED MODULE_TARGET "FastFloat::fast_float")
# Tracy client (OWL_PROFILER=tracy): private, the OWL_PROFILE_* macros of the public headers never include it
if (${PROJECT_PREFIX}_PROFILER_BACKEND STREQUAL "tracy")
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE Tracy CONFIG REQUIRED MODULE_TARGET "Tracy::TracyClient")
endif ()

# render: GPU backends, GLFW, the window icon (lunasvg), Vulkan and SPIRV-Cross; Slang is OwlShaderCompiler's
if (${PROJECT_PREFIX}_MODULE_RENDER AND ${PROJECT_PREFIX}_PLATFORM_WEB)
    # WebGPU through emdawnwebgpu and GLFW 3.4 through its Emscripten port (canvas, gamepads), both emsdk ports.
    # Slang is no package here: its version, which keys the baked shaders, comes from the conanfile.
    file(STRINGS ${CMAKE_SOURCE_DIR}/conanfile.py _owl_slang_line REGEX "^SLANG_VERSION = ")
    string(REGEX REPLACE "^SLANG_VERSION = \"([^\"]+)\".*" "\\1" _owl_slang_version "${_owl_slang_line}")
    target_compile_definitions(${ENGINE_NAME} PRIVATE ${PROJECT_PREFIX}_SLANG_VERSION="${_owl_slang_version}")
    unset(_owl_slang_line)
    unset(_owl_slang_version)
    target_compile_options(${ENGINE_NAME}Private INTERFACE "--use-port=emdawnwebgpu" "--use-port=contrib.glfw3")
    target_link_options(${ENGINE_NAME}Private INTERFACE "--use-port=emdawnwebgpu" "--use-port=contrib.glfw3")
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE lunasvg REQUIRED)
    # The SPIR-V reflection of the shader utilities (shaderFileUtils).
    find_package(spirv-cross REQUIRED)
    target_link_libraries(${ENGINE_NAME}Private INTERFACE spirv-cross-cpp)
elseif (${PROJECT_PREFIX}_MODULE_RENDER)
    # Only its version, part of the cache key of the baked shaders: the engine does not link Slang. Android has no
    # Slang package (the host bakes its shaders): the version comes from the recipe.
    if (${PROJECT_PREFIX}_PLATFORM_ANDROID)
        file(STRINGS ${CMAKE_SOURCE_DIR}/conanfile.py _owl_slang_line REGEX "^SLANG_VERSION = ")
        string(REGEX REPLACE "^SLANG_VERSION = \"([^\"]+)\".*" "\\1" slang_VERSION "${_owl_slang_line}")
        unset(_owl_slang_line)
    else ()
        find_package(slang REQUIRED)
    endif ()
    target_compile_definitions(${ENGINE_NAME} PRIVATE ${PROJECT_PREFIX}_SLANG_VERSION="${slang_VERSION}")
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE lunasvg REQUIRED)
    if (${PROJECT_PREFIX}_PLATFORM_ANDROID)
        owl_target_link_vulkan_android(${ENGINE_NAME})
    else ()
        owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE glad 2.0 REQUIRED)
        owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE glfw3 MODULE_TARGET glfw REQUIRED)
        owl_target_link_vulkan(${ENGINE_NAME})
    endif ()
    # Vulkan Memory Allocator (header only)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE VulkanMemoryAllocator REQUIRED MODULE_TARGET "GPUOpen::VulkanMemoryAllocator")
endif ()

# physics
if (${PROJECT_PREFIX}_MODULE_PHYSICS)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE Jolt REQUIRED MODULE_TARGET "Jolt::Jolt")
    owl_jolt_sources(${ENGINE_NAME} ${CMAKE_CURRENT_SOURCE_DIR}/private/physics/JoltWorld.cpp)
endif ()

# audio
if (${PROJECT_PREFIX}_MODULE_AUDIO)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE OpenAL CONFIG REQUIRED)
    if (${PROJECT_PREFIX}_PLATFORM_WEB)
        # Emscripten's OpenAL, over WebAudio; the package brings the headers only.
        target_link_libraries(${ENGINE_NAME}Private INTERFACE openal)
    endif ()
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE SndFile REQUIRED MODULE_TARGET "SndFile::sndfile")
endif ()

# network
if (${PROJECT_PREFIX}_MODULE_NETWORK AND ${PROJECT_PREFIX}_PLATFORM_WEB)
    # The WebSocket API of the browser.
    target_link_options(${ENGINE_NAME}Private INTERFACE "-lwebsocket.js")
elseif (${PROJECT_PREFIX}_MODULE_NETWORK)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE enet REQUIRED MODULE_TARGET "enet::enet")
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE httplib REQUIRED)
    if (WIN32)
        # cpp-httplib requires Windows 10, MinGW defaults to an older target.
        target_compile_definitions(${ENGINE_NAME}Private INTERFACE _WIN32_WINNT=0x0A00)
    endif ()
endif ()

# script
if (${PROJECT_PREFIX}_MODULE_SCRIPT)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE Luau CONFIG REQUIRED)
    if (MINGW)
        # lld and ld find std::string members both in Luau.Analysis and in the libstdc++ import library: same code.
        target_link_options(${ENGINE_NAME}Private INTERFACE "LINKER:--allow-multiple-definition")
    endif ()
endif ()

# gui: ImGui is private to the engine; the gui/ headers that include it come with Owl::Gui
if (${PROJECT_PREFIX}_MODULE_GUI)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE imguizmo REQUIRED)
    owl_target_link_libraries(${ENGINE_NAME}Private INTERFACE imgui REQUIRED)
endif ()

# ---------========= PUBLIC third party =========---------

# Entt: the only public dependency of Owl::OwlEngine (scene/Scene.h, scene/Entity.h)
owl_target_link_libraries(${ENGINE_NAME} PUBLIC EnTT REQUIRED)

# Owl::Gui: the engine plus imgui, for the consumers of <owlgui.h> (the editor, a game's own tools)
if (${PROJECT_PREFIX}_MODULE_GUI)
    add_library(${ENGINE_NAME}Gui INTERFACE)
    add_library(Owl::Gui ALIAS ${ENGINE_NAME}Gui)
    set_target_properties(${ENGINE_NAME}Gui PROPERTIES EXPORT_NAME Gui)
    target_link_libraries(${ENGINE_NAME}Gui INTERFACE ${ENGINE_NAME} imgui::imgui)
    # Build tree only, as for the engine: imgui_stdlib and the backends (the editor uses imgui_stdlib).
    target_link_libraries(${ENGINE_NAME}Gui INTERFACE $<BUILD_INTERFACE:${PROJECT_PREFIX_LOWER}_imgui_bindings>)
endif ()


# additional windows libs
if (${PROJECT_PREFIX}_PLATFORM_WINDOWS)
    target_link_libraries(${ENGINE_NAME} PUBLIC Mf Mfplat Mfreadwrite)

    if (${PROJECT_PREFIX}_BUILD_SHARED)
        add_custom_command(TARGET ${ENGINE_NAME} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_RUNTIME_DLLS:${ENGINE_NAME}>" "$<TARGET_FILE_DIR:${ENGINE_NAME}>"
                COMMAND_EXPAND_LISTS
                COMMENT "Copy the shared dll"
        )
    else ()
        if (${PROJECT_PREFIX}_MODULE_RENDER)
            set(vulkan_libs
                    vulkan-1
            )
            foreach (l_lib ${vulkan_libs})
                add_custom_command(TARGET ${ENGINE_NAME} POST_BUILD
                        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VulkanLoader_DIR}/../../bin/${l_lib}.dll" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
                        COMMAND_EXPAND_LISTS
                        COMMENT "Copy the vulkan shared dll"
                )
            endforeach ()
        endif ()
        if (${PROJECT_PREFIX}_MODULE_AUDIO)
            add_custom_command(TARGET ${ENGINE_NAME} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OpenAL_DIR}/../../../bin/OpenAL32$<$<CONFIG:Debug>:d>.dll" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
                    COMMAND_EXPAND_LISTS
                    COMMENT "Copy the OpenAL shared dll"
            )
        endif ()
    endif ()
elseif (${PROJECT_PREFIX}_PLATFORM_LINUX)
    target_import_so_files(${ENGINE_NAME})
elseif (${PROJECT_PREFIX}_PLATFORM_ANDROID)
    # Native activity glue: compiled into the application library, whose android_main it calls (app/EntryPoint.h);
    # the engine only reads its android_app structure. -u keeps ANativeActivity_onCreate, which nothing references.
    add_library(${PROJECT_PREFIX_LOWER}_android_glue STATIC
            "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
    target_include_directories(${PROJECT_PREFIX_LOWER}_android_glue PUBLIC
            "${ANDROID_NDK}/sources/android/native_app_glue")
    target_link_libraries(${PROJECT_PREFIX_LOWER}_android_glue PUBLIC android log)
    target_link_options(${PROJECT_PREFIX_LOWER}_android_glue INTERFACE "LINKER:-u,ANativeActivity_onCreate")
    set_target_properties(${PROJECT_PREFIX_LOWER}_android_glue PROPERTIES FOLDER "Engine")
    target_include_directories(${ENGINE_NAME}Private INTERFACE "${ANDROID_NDK}/sources/android/native_app_glue")
    target_link_libraries(${ENGINE_NAME} PRIVATE android log)
    target_link_libraries(${ENGINE_NAME} INTERFACE $<BUILD_INTERFACE:${PROJECT_PREFIX_LOWER}_android_glue>)
    # Export only the OWL_API symbols, as on Linux.
    set_target_properties(${ENGINE_NAME} PROPERTIES CXX_VISIBILITY_PRESET hidden)
    target_link_options(${ENGINE_NAME} PRIVATE "LINKER:--exclude-libs,ALL")
endif ()
# ------------------------------------------------------------------------------
#    Installations
# ------------------------------------------------------------------------------
# Two CPack components from one tree: the Engine SDK (lib/, include/, assets/, CMake config) and, with the editor,
# the Nest application (everything in bin/<platform>_<arch>/, third-party shared libraries included).
# No SDK for the Web: the engine links statically into the runner.
if (NOT ${PROJECT_PREFIX}_PLATFORM_WEB)
    install(TARGETS ${ENGINE_NAME}
            EXPORT OwlEngineTargets
            COMPONENT Engine
            LIBRARY DESTINATION lib
            ARCHIVE DESTINATION lib
            RUNTIME DESTINATION bin
            FRAMEWORK DESTINATION lib
            FILE_SET HEADERS DESTINATION include
    )
    if (${PROJECT_PREFIX}_MODULE_GUI)
        install(TARGETS ${ENGINE_NAME}Gui
                EXPORT OwlEngineGuiTargets
                COMPONENT Engine
        )
    endif ()
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/engine_assets/
            DESTINATION assets
            COMPONENT Engine
            # A bundle generated there by an older configure.
            PATTERN "help" EXCLUDE
    )
    install(DIRECTORY ${${PROJECT_PREFIX}_HELP_DIR}/
            DESTINATION assets/help
            COMPONENT Engine
    )
endif ()
if (${PROJECT_PREFIX}_BUILD_NEST)
    install(TARGETS ${ENGINE_NAME}
            COMPONENT Nest
            LIBRARY DESTINATION ${${PROJECT_PREFIX}_INSTALL_BIN}
            RUNTIME DESTINATION ${${PROJECT_PREFIX}_INSTALL_BIN}
            FRAMEWORK DESTINATION ${${PROJECT_PREFIX}_INSTALL_BIN}
    )
    # The tested tree also holds the tests and what their runs wrote (logs, settings, recovery, caches): the third-party
    # runtime is listed when installing (its names come from the build), never the whole bin/ folder.
    install(CODE "set(OWL_RUNTIME_FROM \"${CMAKE_BINARY_DIR}/bin\")\nset(OWL_RUNTIME_TO \"${${PROJECT_PREFIX}_INSTALL_BIN}\")"
            COMPONENT Nest
    )
    install(SCRIPT ${CMAKE_SOURCE_DIR}/cmake/InstallRuntime.cmake COMPONENT Nest)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/engine_assets/
            DESTINATION ${${PROJECT_PREFIX}_INSTALL_BIN}/assets
            COMPONENT Nest
            PATTERN "help" EXCLUDE
    )
    install(DIRECTORY ${${PROJECT_PREFIX}_HELP_DIR}/
            DESTINATION ${${PROJECT_PREFIX}_INSTALL_BIN}/assets/help
            COMPONENT Nest
    )
endif ()
