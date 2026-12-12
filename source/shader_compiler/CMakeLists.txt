#
# Shader compiler: Slang, linked by Owl Nest, the development runner, OwlShaderBake, the tests and the benchmarks.
# An object library, so that its objects (and the static initializer that installs the compiler in the engine) land in
# every program that links it; the game runner links none, nor Slang.
#
set(OWL_SHADER_COMPILER ${CMAKE_PROJECT_NAME}ShaderCompiler)
file(GLOB_RECURSE SRCS_SHADER_COMPILER CONFIGURE_DEPENDS *.cpp)
file(GLOB_RECURSE HDRS_SHADER_COMPILER CONFIGURE_DEPENDS *.h)
add_library(${OWL_SHADER_COMPILER} OBJECT ${SRCS_SHADER_COMPILER} ${HDRS_SHADER_COMPILER})
set_target_properties(${OWL_SHADER_COMPILER} PROPERTIES FOLDER "Engine")
# The shader utilities it plugs into are engine internals, as for OwlShaderBake.
target_link_libraries(${OWL_SHADER_COMPILER} PUBLIC ${ENGINE_NAME} ${ENGINE_NAME}Private)

set(StateSave ${CMAKE_MAP_IMPORTED_CONFIG_DEBUG})
set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG Release)
find_package(slang REQUIRED)
message(STATUS "Found slang version ${slang_VERSION} @ ${slang_DIR}")
target_link_libraries(${OWL_SHADER_COMPILER} PUBLIC slang::slang)
if (${PROJECT_PREFIX}_PLATFORM_WINDOWS)
    # slang.dll comes with $<TARGET_RUNTIME_DLLS>; what it loads at run time, the recipe lists (importSharedLibs.py
    # finds it on Linux).
    if (NOT slang_RUNTIME_FILES)
        message(FATAL_ERROR "Slang: the package lists no run time files (slang_RUNTIME_FILES).")
    endif ()
    file(COPY ${slang_RUNTIME_FILES} DESTINATION "${CMAKE_BINARY_DIR}/bin")
endif ()
set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG ${StateSave})
