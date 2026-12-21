#
# Example game executable: its own C++ and Lua on the Owl SDK. Build it with CMake alone:
#   cmake -S . -B build -DCMAKE_PREFIX_PATH=<unpacked SDK>
cmake_minimum_required(VERSION 4.4)
project(OwlExampleGame LANGUAGES CXX)

find_package(OwlEngine CONFIG REQUIRED)

add_executable(example_game main.cpp GameLayer.h GameLayer.cpp)
target_compile_features(example_game PRIVATE cxx_std_23)
target_link_libraries(example_game PRIVATE Owl::OwlEngine)

# The engine libraries next to the executable: an exported game ships the folder of its executable.
if (WIN32)
    add_custom_command(TARGET example_game POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:example_game> $<TARGET_FILE_DIR:example_game>
            COMMAND_EXPAND_LISTS)
else ()
    get_target_property(_owl_library Owl::OwlEngine LOCATION)
    get_filename_component(_owl_library_dir "${_owl_library}" DIRECTORY)
    file(GLOB _owl_libraries "${_owl_library_dir}/*.so*")
    add_custom_command(TARGET example_game POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_owl_libraries} $<TARGET_FILE_DIR:example_game>)
endif ()
