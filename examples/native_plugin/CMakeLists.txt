#
# Example native plugin, the one of the Engine Demo pack `demo.native`, on the plugin headers of the Owl SDK alone
# (`app/plugin/Plugin.h`, no engine library to link). Build it with CMake alone:
#   cmake -S . -B build -DCMAKE_PREFIX_PATH=<unpacked SDK>
# then copy `demo_native.so` (`.dll`) into the pack, at the path its `extension.yml` names for the platform.
cmake_minimum_required(VERSION 4.4)
project(OwlExampleNativePlugin LANGUAGES CXX)

find_package(OwlEngine CONFIG REQUIRED)

add_library(demo_native MODULE demo_native.cpp)
set_target_properties(demo_native PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
target_compile_features(demo_native PRIVATE cxx_std_23)
target_include_directories(demo_native PRIVATE $<TARGET_PROPERTY:Owl::OwlEngine,INTERFACE_INCLUDE_DIRECTORIES>)
