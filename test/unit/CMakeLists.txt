
file(GLOB children CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/*)

option(${PROJECT_PREFIX}_TEST_SHUFFLE "Run every gtest binary with --gtest_shuffle (seed from GTEST_RANDOM_SEED, else random and logged)" OFF)
option(${PROJECT_PREFIX}_RENDER_TESTS "Build the image tests (OwlRunner on lavapipe / llvmpipe, label render)" ON)
set(${PROJECT_PREFIX}_RENDER_TEST_SHARDS 12 CACHE STRING "Parallel ctest entries the image tests are split into")
set(${PROJECT_PREFIX}_TEST_TIMEOUT 600 CACHE STRING "Per test binary ctest timeout in seconds (a hung binary costs this much)")
# Outside the build tree, which a CI job cleans first: the cache keys are content hashes, every preset shares it.
set(${PROJECT_PREFIX}_TEST_COOK_CACHE "${CMAKE_SOURCE_DIR}/output/cook_cache" CACHE PATH "Cook cache the end-to-end export tests keep across runs")
set(${PROJECT_PREFIX}_TEST_SHADER_CACHE "${CMAKE_SOURCE_DIR}/output/shader_cache" CACHE PATH "Mesa shader cache the software-rendered image tests keep across runs")
set(${PROJECT_PREFIX}_TEST_EXTRA_ARGS)
if (${PROJECT_PREFIX}_TEST_SHUFFLE)
    list(APPEND ${PROJECT_PREFIX}_TEST_EXTRA_ARGS --gtest_shuffle)
endif ()
# Any sanitizer report must fail the test, under ctest as on the CI.
set(${PROJECT_PREFIX}_TEST_ENVIRONMENT
        "ASAN_OPTIONS=halt_on_error=1:detect_leaks=1:detect_stack_use_after_return=1:strict_init_order=1:check_initialization_order=1"
        "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp"
        "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1"
        "TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1:suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tsan.supp")
# Cross compiled: binfmt_misc runs the tests (and the OwlRunner they start) under qemu-user, which loads the target's
# libraries from the sysroot.
if (CMAKE_CROSSCOMPILING AND CMAKE_SYSROOT)
    list(APPEND ${PROJECT_PREFIX}_TEST_ENVIRONMENT "QEMU_LD_PREFIX=${CMAKE_SYSROOT}")
endif ()
# Lua time quota multiplier for the runs that play games (scenarios, export): emulated builds run scripts many times
# slower, a host call (a save listing, a settings write) then overruns the 250 ms of a native run.
set(${PROJECT_PREFIX}_SCRIPT_TIME_SCALE 1 CACHE STRING "Lua time quota multiplier for the scenario and export tests")
set(${PROJECT_PREFIX}_GAME_TEST_ENVIRONMENT ${${PROJECT_PREFIX}_TEST_ENVIRONMENT}
        "OWL_SCRIPT_TIME_SCALE=${${PROJECT_PREFIX}_SCRIPT_TIME_SCALE}")

# Content tests (content_tests.txt): the cases that check a game and cover no engine line of their own. Labelled
# `content` and `content_<project>` (`<project>` is a sample, `template_<name>`, `engine_demo`, `engine_mods` or
# `fixtures`): a merge request leaves out those of the projects it does not change.
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/content_tests.txt ${PROJECT_PREFIX}_CONTENT_TESTS REGEX "^[a-z]")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/content_tests.txt)

add_custom_target(All_Tests)
# googletest
find_package(GTest REQUIRED)

# Native plugins the plugin tests load from packs: every kind of extension (the SDK example `test/package/plugin.cpp`),
# and a C plugin built for a later minor version. Built against the plugin headers alone, no engine library.
function(owl_add_test_plugin iName iSource)
    add_library(${iName} MODULE ${iSource})
    set_target_properties(${iName} PROPERTIES PREFIX "" FOLDER "UnitTests"
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test/plugins"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test/plugins"
            CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_VISIBILITY_PRESET hidden C_VISIBILITY_PRESET hidden)
    target_include_directories(${iName} PRIVATE ${CMAKE_SOURCE_DIR}/source/owl/public)
endfunction()
if (NOT ${PROJECT_PREFIX}_PLATFORM_WEB)
    owl_add_test_plugin(owl_test_native ${CMAKE_SOURCE_DIR}/test/package/plugin.cpp)
    owl_add_test_plugin(owl_test_newer ${CMAKE_CURRENT_SOURCE_DIR}/test_helper/plugins/newer_plugin.c)
endif ()

foreach (child ${children})
    if (${child} MATCHES "test_helper")
        continue()
    endif ()
    if (${child} STREQUAL "render_tests" AND NOT ${PROJECT_PREFIX}_RENDER_TESTS)
        message(STATUS "OWL_RENDER_TESTS is OFF, skipping 'render_tests'")
        continue()
    endif ()
    if (${child} STREQUAL "owlnest_tests" AND NOT TARGET ${CMAKE_PROJECT_NAME}NestCore)
        message(STATUS "Owl Nest is not built, skipping 'owlnest_tests'")
        continue()
    endif ()
    # A test folder centred on an optional module goes with it (OWL_MODULE_*).
    set(_owl_test_module "")
    if (${child} STREQUAL "physics_tests")
        set(_owl_test_module PHYSICS)
    elseif (${child} STREQUAL "script_tests")
        set(_owl_test_module SCRIPT)
    elseif (${child} STREQUAL "gui_tests")
        set(_owl_test_module GUI)
    endif ()
    if (_owl_test_module AND NOT ${PROJECT_PREFIX}_MODULE_${_owl_test_module})
        message(STATUS "OWL_MODULE_${_owl_test_module} is OFF, skipping '${child}'")
        continue()
    endif ()
    # A page exports no game: the exporter runs in Owl Nest, on a desktop.
    if (${child} STREQUAL "export_tests" AND ${PROJECT_PREFIX}_PLATFORM_WEB)
        message(STATUS "Web build, skipping 'export_tests'")
        continue()
    endif ()
    if (${child} STREQUAL "runner_tests" AND NOT TARGET ${CMAKE_PROJECT_NAME}NestCommands)
        message(STATUS "Owl Nest is not built, skipping 'runner_tests'")
        continue()
    endif ()
    if (IS_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/${child})
        file(GLOB_RECURSE
                SRCS CONFIGURE_DEPENDS
                ${CMAKE_CURRENT_SOURCE_DIR}/${child}/*.cpp
        )
        if ("${SRCS} " STREQUAL " ")
            message(STATUS "Test folder '${child}' is empty, skipping")
        else ()
            # TestTempDirectory.cpp gives each test process a temporary directory of its own.
            add_executable(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${SRCS}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_helper/TestTempDirectory.cpp)
            set_target_properties(${PROJECT_PREFIX_LOWER}_${child}_unit_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
            set_target_properties(${PROJECT_PREFIX_LOWER}_${child}_unit_test PROPERTIES FOLDER "UnitTests")
            target_include_directories(${PROJECT_PREFIX_LOWER}_${child}_unit_test PUBLIC test_helper)
            target_link_libraries(${PROJECT_PREFIX_LOWER}_${child}_unit_test GTest::gtest GTest::gtest_main)
            target_link_libraries(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${ENGINE_NAME})
            target_link_libraries(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${ENGINE_NAME}Private)
            target_link_libraries(${PROJECT_PREFIX_LOWER}_${child}_unit_test Owl_BaseTest)
            # Most files of these binaries include the scene and its components.
            if (${child} MATCHES "^(scene|script|physics|owlnest)_tests$" AND NOT ${PROJECT_PREFIX}_ENABLE_CLANG_TIDY)
                target_precompile_headers(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE test_helper/scenetestpch.h)
            endif ()
            # Under Node, the tests read the repository and write their temporary files on the real file system.
            if (${PROJECT_PREFIX}_PLATFORM_WEB)
                target_link_options(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE "SHELL:-s NODERAWFS=1")
            endif ()
            if (TARGET ${CMAKE_PROJECT_NAME}ShaderCompiler)
                target_link_libraries(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${CMAKE_PROJECT_NAME}ShaderCompiler)
                target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE OWL_WITH_SHADER_COMPILER=1)
            else ()
                target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE OWL_WITH_SHADER_COMPILER=0)
            endif ()
            set(_owl_jolt_tests ${SRCS})
            list(FILTER _owl_jolt_tests INCLUDE REGEX "/Jolt[^/]*_test\\.cpp$")
            owl_jolt_sources(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${_owl_jolt_tests})
            # owlnest_tests exercises the editor sources through the OwlNestCore static library.
            if (${child} STREQUAL "owlnest_tests")
                target_link_libraries(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${CMAKE_PROJECT_NAME}NestCore)
                # The AppImage test builds an image on the runtime of this build tree and runs it.
                if (TARGET ${CMAKE_PROJECT_NAME}AppImageRuntime)
                    add_dependencies(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${CMAKE_PROJECT_NAME}AppImageRuntime)
                    target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                            OWL_APPIMAGE_RUNTIME="$<TARGET_FILE:${CMAKE_PROJECT_NAME}AppImageRuntime>")
                endif ()
            endif ()
            # runner_tests compiles the runner's frame bench sources and runs the OwlRunner executable
            # (headless, null backend) when the editor apps are built.
            if (${child} STREQUAL "plugin_tests" AND TARGET owl_test_native)
                add_dependencies(${PROJECT_PREFIX_LOWER}_${child}_unit_test owl_test_native owl_test_newer)
                target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                        OWL_TEST_PLUGIN="$<TARGET_FILE:owl_test_native>"
                        OWL_TEST_PLUGIN_NEWER="$<TARGET_FILE:owl_test_newer>")
            endif ()
            if (${child} STREQUAL "runner_tests")
                target_include_directories(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                        ${CMAKE_SOURCE_DIR}/source/owlnest/runner)
                target_link_libraries(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${CMAKE_PROJECT_NAME}NestCommands)
                target_sources(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                        ${CMAKE_SOURCE_DIR}/source/owlnest/runner/FrameBench.cpp
                        ${CMAKE_SOURCE_DIR}/source/owlnest/runner/FrameBenchStats.cpp
                        ${CMAKE_SOURCE_DIR}/source/owlnest/runner/ScenarioTest.cpp
                        ${CMAKE_SOURCE_DIR}/source/owlnest/runner/ScenarioWatchdog.cpp
                        ${CMAKE_SOURCE_DIR}/source/owlnest/runner/SmokeTest.cpp)
                if (TARGET ${CMAKE_PROJECT_NAME}Runner)
                    add_dependencies(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${CMAKE_PROJECT_NAME}Runner)
                    target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                            OWL_RUNNER_EXECUTABLE="$<TARGET_FILE:${CMAKE_PROJECT_NAME}Runner>")
                endif ()
            endif ()
            # export_tests find the engine shaders baked by OwlShaderBake, as Owl Nest does from its working directory; they play
            # each game on lavapipe only when the image tests are on (off under emulation, where lavapipe takes hours).
            if (${child} STREQUAL "export_tests")
                target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                        OWL_BAKED_ASSETS_DIR="${CMAKE_BINARY_DIR}/bin/assets"
                        OWL_TEST_COOK_CACHE="${${PROJECT_PREFIX}_TEST_COOK_CACHE}"
                        OWL_RENDER_TESTS=$<BOOL:${${PROJECT_PREFIX}_RENDER_TESTS}>)
            endif ()
            # render_tests run OwlRunner on lavapipe / llvmpipe and compare its captures to reference images; they need
            # a display, so ctest starts them under xvfb-run when it exists. Label `render` to run or skip them alone.
            if (${child} STREQUAL "render_tests")
                target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                        OWL_RENDER_TEST_OUTPUT_DIR="${CMAKE_BINARY_DIR}/render_tests"
                        OWL_TEST_SHADER_CACHE="${${PROJECT_PREFIX}_TEST_SHADER_CACHE}")
                if (TARGET ${CMAKE_PROJECT_NAME}Runner)
                    add_dependencies(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${CMAKE_PROJECT_NAME}Runner)
                    target_compile_definitions(${PROJECT_PREFIX_LOWER}_${child}_unit_test PRIVATE
                            OWL_RUNNER_EXECUTABLE="$<TARGET_FILE:${CMAKE_PROJECT_NAME}Runner>")
                endif ()
            endif ()
            # A category whose cases each start their own process (OwlRunner, OwlNest) is split into parallel ctest
            # entries: gtest shards named `<test>_<n>`, or one entry per gtest filter (`shardFilters`, `shardNames`). The
            # image tests get a fixed X server number per shard (`xvfb-run -a` picks a free one with a race between shards).
            set(shardCount 1)
            set(shardFilters "")
            set(shardNames "")
            set(testLabels "")
            set(testEnvironment "${${PROJECT_PREFIX}_TEST_ENVIRONMENT}")
            if (${child} STREQUAL "render_tests")
                set(shardCount ${${PROJECT_PREFIX}_RENDER_TEST_SHARDS})
                set(testLabels render)
            elseif (${child} STREQUAL "script_tests")
                # The cases that check every shipped script and graph grow with the content: an entry of their own.
                set(shippedCases "ScriptTypeCheckerFixture.Shipped*:VisualScriptDemo.*:VisualScript.SampleGame*")
                set(shardFilters "-${shippedCases}" "${shippedCases}")
                set(shardNames "UTests" "shipped")
                set(shardCount 2)
            elseif (${child} STREQUAL "export_tests")
                # One entry per shipped project (the Engine Demo, the sample games, the project templates) and one for
                # the other cases: ctest balances them over its jobs, the longest first once it measured them (a
                # case takes from seconds to about two minutes on GCC Debug).
                set(exportCase "Shipped/GameExportEndToEnd.PlaysFromItsExportFolder")
                set(shardFilters "-Shipped/*" "${exportCase}/engine_demo")
                set(shardNames "UTests" "engine_demo")
                file(GLOB shippedProjects CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/samples/*/owl_project.yml
                        ${CMAKE_SOURCE_DIR}/engine_assets/project_templates/*/owl_project.yml)
                foreach (shippedProject ${shippedProjects})
                    get_filename_component(projectDirectory ${shippedProject} DIRECTORY)
                    get_filename_component(projectName ${projectDirectory} NAME)
                    if (projectDirectory MATCHES "/project_templates/")
                        set(projectName template_${projectName})
                    endif ()
                    list(APPEND shardFilters "${exportCase}/${projectName}")
                    list(APPEND shardNames ${projectName})
                endforeach ()
                list(LENGTH shardFilters shardCount)
                set(testLabels export)
                set(testEnvironment "${${PROJECT_PREFIX}_GAME_TEST_ENVIRONMENT}")
            endif ()
            set(testNames "")
            foreach (shard RANGE 1 ${shardCount})
                set(testName ${PROJECT_PREFIX_LOWER}_${child}_UTests)
                set(reportName ${child})
                set(shardEnvironment "")
                set(shardArguments "")
                if (shardFilters)
                    math(EXPR shardIndex "${shard} - 1")
                    list(GET shardFilters ${shardIndex} shardFilter)
                    list(GET shardNames ${shardIndex} shardName)
                    set(testName ${PROJECT_PREFIX_LOWER}_${child}_${shardName})
                    set(reportName ${child}_${shardName})
                    set(shardArguments "--gtest_filter=${shardFilter}")
                elseif (shardCount GREATER 1)
                    math(EXPR shardIndex "${shard} - 1")
                    string(APPEND testName _${shard})
                    string(APPEND reportName _${shard})
                    set(shardEnvironment "GTEST_TOTAL_SHARDS=${shardCount};GTEST_SHARD_INDEX=${shardIndex}")
                endif ()
                set(TEST_LAUNCHER "")
                # export_tests also play every exported game on lavapipe: their own server numbers.
                if (${child} STREQUAL "render_tests" OR ${child} STREQUAL "export_tests")
                    find_program(XVFB_RUN_PROGRAM xvfb-run)
                endif ()
                if (${child} STREQUAL "render_tests" AND XVFB_RUN_PROGRAM)
                    math(EXPR serverNumber "70 + ${shard}")
                    set(TEST_LAUNCHER ${XVFB_RUN_PROGRAM} -n ${serverNumber} -s "-screen 0 1280x1024x24")
                elseif (${child} STREQUAL "export_tests" AND XVFB_RUN_PROGRAM)
                    math(EXPR serverNumber "100 + ${shard}")
                    set(TEST_LAUNCHER ${XVFB_RUN_PROGRAM} -n ${serverNumber} -s "-screen 0 1280x1024x24")
                endif ()
                set(testProgram ${CMAKE_BINARY_DIR}/bin/${PROJECT_PREFIX_LOWER}_${child}_unit_test)
                # The Web test is a .js module that Node (Emscripten's emulator) runs.
                if (${PROJECT_PREFIX}_PLATFORM_WEB)
                    set(TEST_LAUNCHER ${CMAKE_CROSSCOMPILING_EMULATOR})
                    set(testProgram $<TARGET_FILE:${PROJECT_PREFIX_LOWER}_${child}_unit_test>)
                endif ()
                add_test(NAME ${testName} COMMAND ${TEST_LAUNCHER} ${testProgram} --gtest_output=xml:test/${reportName}_UTest_Report.xml ${shardArguments} ${${PROJECT_PREFIX}_TEST_EXTRA_ARGS})
                set(testTimeout ${${PROJECT_PREFIX}_TEST_TIMEOUT})
                # An image test on llvmpipe takes up to minutes (ultra clouds) and gtest shards in round robin: twice as long.
                if (${child} STREQUAL "render_tests")
                    math(EXPR testTimeout "2 * ${testTimeout}")
                endif ()
                set_tests_properties(${testName} PROPERTIES TIMEOUT ${testTimeout}
                        ENVIRONMENT "${testEnvironment};${shardEnvironment}")
                if (testLabels)
                    set_tests_properties(${testName} PROPERTIES LABELS "${testLabels}")
                endif ()
                if (shardFilters AND ${child} STREQUAL "export_tests" AND testName IN_LIST ${PROJECT_PREFIX}_CONTENT_TESTS)
                    set_property(TEST ${testName} APPEND PROPERTY LABELS content content_${shardName})
                endif ()
                list(APPEND testNames ${testName})
            endforeach ()
            if (${child} STREQUAL "script_tests")
                # Hostile-script tests rely on the Lua quotas: a quota that never fires must fail, not hang.
                set_tests_properties(${PROJECT_PREFIX_LOWER}_${child}_UTests PROPERTIES TIMEOUT 300)
            endif ()
            # export_tests exports each shipped project with OwlNest and plays it with the exported OwlGameRunner.
            if (${child} STREQUAL "export_tests")
                # One case exports and plays the whole Engine Demo: it grows with the demo (~2 min on GCC Debug).
                set(exportTimeout 1200)
                if (${${PROJECT_PREFIX}_TEST_TIMEOUT} GREATER ${exportTimeout})
                    set(exportTimeout ${${PROJECT_PREFIX}_TEST_TIMEOUT})
                endif ()
                # Under emulation the Engine Demo case alone encodes its Basis textures for about an hour.
                if (CMAKE_CROSSCOMPILING_EMULATOR)
                    math(EXPR exportTimeout "${exportTimeout} * 2")
                endif ()
                # Started first when ctest has no timings yet (a fresh CI tree): the longest entries of the run.
                set_tests_properties(${testNames} PROPERTIES TIMEOUT ${exportTimeout} COST 1000)
                foreach (app_target ${CMAKE_PROJECT_NAME}Nest ${CMAKE_PROJECT_NAME}GameRunner)
                    if (TARGET ${app_target})
                        add_dependencies(${PROJECT_PREFIX_LOWER}_${child}_unit_test ${app_target})
                    endif ()
                endforeach ()
            endif ()
            if (WIN32)
                # A test may link DLLs no program of the tree links.
                target_import_so_files(${PROJECT_PREFIX_LOWER}_${child}_unit_test)
            endif ()

            add_dependencies(All_Tests ${PROJECT_PREFIX_LOWER}_${child}_unit_test)
            add_custom_command(TARGET All_Tests POST_BUILD
                    COMMAND ${PROJECT_PREFIX_LOWER}_${child}_unit_test
                    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
        endif ()
    endif ()
endforeach ()

# Wayland smoke test: the runner presents frames on a headless weston (Vulkan and OpenGL); skipped without weston.
if (${PROJECT_PREFIX}_PLATFORM_LINUX AND ${PROJECT_PREFIX}_RENDER_TESTS AND TARGET ${CMAKE_PROJECT_NAME}Runner)
    add_test(NAME ${PROJECT_PREFIX_LOWER}_wayland_smoke
            COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/wayland_smoke.sh $<TARGET_FILE:${CMAKE_PROJECT_NAME}Runner>
            ${PROJECT_SOURCE_DIR} ${CMAKE_BINARY_DIR}/wayland_smoke)
    set_tests_properties(${PROJECT_PREFIX_LOWER}_wayland_smoke PROPERTIES LABELS "render;wayland" SKIP_RETURN_CODE 77
            TIMEOUT 300 ENVIRONMENT "${${PROJECT_PREFIX}_TEST_ENVIRONMENT}")
endif ()

# Scripted headless runs: OwlRunner plays each test/unit/scenarios/*.owltest and fails on a broken expectation.
if (TARGET ${CMAKE_PROJECT_NAME}Runner)
    file(GLOB SCENARIO_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/*.owltest)
    foreach (scenario ${SCENARIO_FILES})
        get_filename_component(scenarioName ${scenario} NAME_WE)
        add_test(NAME ${PROJECT_PREFIX_LOWER}_scenario_${scenarioName}
                COMMAND $<TARGET_FILE:${CMAKE_PROJECT_NAME}Runner> --scenario ${scenario})
        # A scenario whose first line is `# slow` plays minutes of game time: labelled `slow`, it runs at night only.
        file(STRINGS ${scenario} scenarioHead LIMIT_COUNT 1)
        set(scenarioLabels scenario)
        set(scenarioTest ${PROJECT_PREFIX_LOWER}_scenario_${scenarioName})
        if (scenarioTest IN_LIST ${PROJECT_PREFIX}_CONTENT_TESTS)
            # The project of a scenario: the folder its first `project:` or `scene:` line points into.
            file(STRINGS ${scenario} scenarioSource REGEX "^(project|scene):" LIMIT_COUNT 1)
            if (scenarioSource MATCHES "samples/([^/]+)")
                set(contentProject ${CMAKE_MATCH_1})
            elseif (scenarioSource MATCHES "project_templates/([^/]+)")
                set(contentProject template_${CMAKE_MATCH_1})
            elseif (scenarioSource MATCHES "engine_demo")
                set(contentProject engine_demo)
            elseif (scenarioSource MATCHES "engine_assets/")
                set(contentProject engine_mods)
            else ()
                set(contentProject fixtures)
            endif ()
            list(APPEND scenarioLabels content content_${contentProject})
        endif ()
        if (scenarioHead STREQUAL "# slow")
            list(APPEND scenarioLabels slow)
        endif ()
        # Each scenario has a user directory of its own: the saves and settings of scenarios run in parallel never mix.
        # They share the caches: a font atlas is generated by the first scenario that draws the font, not by each.
        set(scenarioEnvironment ${${PROJECT_PREFIX}_GAME_TEST_ENVIRONMENT}
                "OWL_USER_DIR=${CMAKE_CURRENT_BINARY_DIR}/scenario_users/${scenarioName}"
                "OWL_CACHE_DIR=${CMAKE_CURRENT_BINARY_DIR}/scenario_users/.cache")
        set_tests_properties(${PROJECT_PREFIX_LOWER}_scenario_${scenarioName} PROPERTIES LABELS "${scenarioLabels}"
                TIMEOUT ${${PROJECT_PREFIX}_TEST_TIMEOUT} ENVIRONMENT "${scenarioEnvironment}")
        # Threads share the coverage counters: a scenario on one core of its own is twice as fast as on all of them.
        if (${PROJECT_PREFIX}_ENABLE_COVERAGE)
            set_tests_properties(${PROJECT_PREFIX_LOWER}_scenario_${scenarioName} PROPERTIES PROCESSORS 1
                    PROCESSOR_AFFINITY ON)
        endif ()
        # A scenario with a `# network` line opens a session on a fixed port: two of them never run together, or the
        # second one joins the first one's host.
        file(STRINGS ${scenario} scenarioNetwork REGEX "^# network$" LIMIT_COUNT 1)
        if (scenarioNetwork)
            set_tests_properties(${PROJECT_PREFIX_LOWER}_scenario_${scenarioName} PROPERTIES RESOURCE_LOCK network_port)
        endif ()
    endforeach ()
endif ()

if (${PROJECT_PREFIX}_ENABLE_COVERAGE)

    set(COVERAGE_RESULT_DIR ${CMAKE_BINARY_DIR}/Coverage)
    file(MAKE_DIRECTORY ${COVERAGE_RESULT_DIR})
    if ("d${${PROJECT_PREFIX}_GCOV}" STREQUAL "d")
        if (${PROJECT_PREFIX}_COMPILER_GCC)
            set(COVERAGE_GCOV "gcov")
        elseif (${PROJECT_PREFIX}_COMPILER_CLANG)
            set(COVERAGE_GCOV "llvm gcov")
        endif ()
    else ()
        set(COVERAGE_GCOV "${${PROJECT_PREFIX}_GCOV}")
    endif ()
    set(CMD ${GCOVR} -r ${CMAKE_SOURCE_DIR} -o ${COVERAGE_RESULT_DIR}/index.html --gcov-executable ${COVERAGE_GCOV} .)

    add_custom_command(TARGET All_Tests POST_BUILD
            COMMAND echo "command: '${CMD}'")
    add_custom_command(TARGET All_Tests POST_BUILD
            COMMAND ${CMD}
            COMMAND_EXPAND_LISTS
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
            USES_TERMINAL)
    add_custom_command(TARGET All_Tests POST_BUILD
            COMMAND echo "look at the coverage result: file:///${COVERAGE_RESULT_DIR}/index.html")
endif ()
