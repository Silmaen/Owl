#
# Owl micro-benchmarks (in-house harness, no external benchmark library).
#
set(OWL_BENCH ${PROJECT_PREFIX_LOWER}_bench)
file(GLOB_RECURSE SRCS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
file(GLOB_RECURSE HDRS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
add_executable(${OWL_BENCH} ${SRCS} ${HDRS})
set_target_properties(${OWL_BENCH} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        FOLDER "Bench")
target_include_directories(${OWL_BENCH} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# The private interface exposes engine internals (shader utilities) like the unit tests do.
target_link_libraries(${OWL_BENCH} PRIVATE ${ENGINE_NAME} ${ENGINE_NAME}Private)
if (TARGET ${CMAKE_PROJECT_NAME}ShaderCompiler)
    target_link_libraries(${OWL_BENCH} PRIVATE ${CMAKE_PROJECT_NAME}ShaderCompiler)
endif ()
# MCP round trips through the editor's server, on a headless session.
target_link_libraries(${OWL_BENCH} PRIVATE ${CMAKE_PROJECT_NAME}NestMcp)
target_compile_definitions(${OWL_BENCH} PRIVATE OWL_BENCH_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if (WIN32)
    target_import_so_files(${OWL_BENCH})
endif ()
