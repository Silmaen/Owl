"""
Conan 2 recipe of the Owl engine.

Two uses:

- `cmake/Conan.cmake` runs `conan install` on it at configure time and finds the packages through the generated
  `CMakeDeps` files;
- `conan create .` builds and packages OwlEngine (`owlengine/<version>`), then builds `test/package/`
  against it: `find_package(OwlEngine)` on the installed CMake config and a program linked to `Owl::OwlEngine`.

Recipes come from ConanCenter; the few that are missing there live in `conan/recipes/` (a local-recipes-index
remote registered by `cmake/Conan.cmake`). See `doc/pages/design/dependencies.md` for the inventory, the
version choices and the commands.
"""

import os
import re

from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain
from conan.tools.files import load

required_conan_version = ">=2.0"

# Also read by cmake/Conan.cmake on the Web, where Slang is not a package: its version keys the baked shaders.
SLANG_VERSION = "2026.23.1"


class OwlEngineConan(ConanFile):
    """The Owl engine library, and the dependencies of the Owl Nest editor and the tests."""

    name = "owlengine"
    description = "Owl game engine - C++23 multi-backend game engine with ECS architecture"
    license = "MIT"
    homepage = "https://github.com/Silmaen/Owl"
    url = "https://github.com/Silmaen/Owl"
    topics = ("game-engine", "ecs", "vulkan", "opengl")
    package_type = "library"
    test_package_folder = "test/package"
    settings = "os", "arch", "compiler", "build_type"
    options = {
        "shared": [True, False],
        "testing": [True, False],
        "nest": [True, False],
        "tracy": [True, False],
        # Engine modules (OWL_MODULE_*): one turned off drops its packages.
        "render": [True, False],
        "physics": [True, False],
        "audio": [True, False],
        "network": [True, False],
        "script": [True, False],
        "gui": [True, False],
    }
    default_options = {
        "shared": True,
        "testing": False,
        "nest": False,
        "tracy": False,
        "render": True,
        "physics": True,
        "audio": True,
        "network": True,
        "script": True,
        "gui": True,
        # Tracy client: zones cost a flag test until a profiler connects, nothing is buffered before.
        "tracy/*:on_demand": True,
        # LGPL libraries stay shared; imgui is shared so the engine and the editor see one context.
        "imgui/*:shared": True,
        # ImGuizmo declares its functions IMGUI_API (dllimport on Windows): a static ImGuizmo cannot satisfy them.
        "imguizmo/*:shared": True,
        # plutovg (lunasvg's) drops dllimport only with PLUTOVG_BUILD_STATIC, which its recipe does not export.
        "plutovg/*:shared": True,
        "glfw/*:shared": True,
        "openal-soft/*:shared": True,
        "libsndfile/*:shared": True,
        "libsndfile/*:programs": False,
        "xxhash/*:utility": False,
        # libktx only: the KTX command-line tools cap the C++ standard at 17 and pull fmt.
        "ktx/*:tools": False,
        "glad/*:gl_profile": "compatibility",
        "glad/*:gl_version": "4.6",
        "spdlog/*:use_std_fmt": True,
        # The fonts are TrueType / OpenType: no WOFF2 (brotli) nor compressed PCF (bzip2) to read.
        "freetype/*:with_brotli": False,
        "freetype/*:with_bzip2": False,
        # glibc's getaddrinfo_a helper threads escape ThreadSanitizer (crash); the MCP server only binds 127.0.0.1.
        "cpp-httplib/*:use_non_blocking_getaddrinfo": False,
        "spirv-cross/*:build_executable": False,
        "spirv-cross/*:c_api": False,
        "spirv-cross/*:hlsl": False,
        "spirv-cross/*:msl": False,
        "spirv-cross/*:util": False,
    }
    # What a `conan create` needs to configure and install the engine alone (no editor, no tests).
    exports_sources = (
        "CMakeLists.txt",
        "CPackConfig.cmake",
        "DoxyfileTemplate",
        "README.md",
        "CONTRIBUTING.md",
        "CHANGELOG.md",
        "LICENSE",
        "cmake/*",
        "doc/help.yml",
        "doc/pages/*",
        "doc/images/*",
        "engine_assets/*",
        "!engine_assets/help/*",
        "examples/*",
        "source/CMakeLists.txt",
        "source/owl/*",
        "source/shader_compiler/*",
        "source/tools/*",
        "tools/doc/*.py",
    )

    def set_version(self):
        cmake_lists = load(self, os.path.join(self.recipe_folder, "CMakeLists.txt"))
        self.version = re.search(r"project\(\s*Owl\s+VERSION\s+([0-9.]+)", cmake_lists).group(1)

    def validate(self):
        # WebAssembly has no shared library: the Web build links the engine statically into the runner.
        if not self.options.shared and self.settings.os != "Emscripten":
            # A static OwlEngine exports its private dependencies (OwlEnginePrivate): not packaged yet.
            raise ConanInvalidConfiguration(f"{self.ref}: only the shared library is packaged for now")
        if self.options.gui and not self.options.render:
            raise ConanInvalidConfiguration(f"{self.ref}: the gui module needs the render module")

    def configure(self):
        if self.settings.os == "Emscripten":
            # WebAssembly has no shared library: the packages shared elsewhere link statically into the program.
            for package in ("imgui", "imguizmo", "plutovg", "glfw", "openal-soft", "libsndfile"):
                self.options[package].shared = False
        if self.settings.os == "Linux":
            # File dialogues through xdg-desktop-portal over D-Bus: no GTK, whose start-up freezes the UI.
            self.options["nativefiledialog-extended"].portal = True

    def requirements(self):
        # The only public dependency of Owl::OwlEngine (scene/Scene.h, scene/Entity.h include it).
        self.requires("entt/4.0.0", transitive_headers=True)
        # No unwinder in WebAssembly: the memory tracker records no stack trace there.
        if self.settings.os != "Emscripten":
            self.requires("cpptrace/1.0.4")
        self.requires("ktx/4.4.2")
        self.requires("magic_enum/0.10.0")
        self.requires("msdf-atlas-gen/1.4")
        # Android: no file dialogue, no GLFW nor OpenGL 4.5, the system Vulkan loader, shaders baked by the host.
        android = self.settings.os == "Android"
        web = self.settings.os == "Emscripten"
        if not android and not web:
            self.requires("nativefiledialog-extended/1.4.1")
        self.requires("spdlog/1.17.0")
        self.requires("stb/cci.20261021")
        self.requires("taskflow/4.1.0")
        self.requires("tinygltf/3.1.0")
        # External files of a glTF (MeshLoader::getExternalFiles) and the MCP dispatcher (JSON-RPC) of Owl Nest.
        self.requires("nlohmann_json/3.12.0")
        self.requires("ufbx/0.23.2")
        self.requires("rapidyaml/0.15.2")
        # c4core (rapidyaml) includes fast_float in its headers; linked directly so every target finds them (arm64),
        # forced over the 8.2.10 that c4core pins.
        self.requires("fast_float/8.4.0", force=True)
        self.requires("xxhash/0.8.4")
        # libdwarf (cpptrace) asks zstd ~1.5; its zstd calls are unchanged in 1.6.
        self.requires("zstd/1.6.0", force=True)
        if self.options.render and web:
            # WebGPU (emdawnwebgpu) and GLFW (the browser's) come with emsdk; the runner reads baked WGSL only.
            self.requires("lunasvg/3.5.0")
            self.requires("spirv-cross/1.4.357.0")
        elif self.options.render:
            if not android:
                self.requires("glad/2.0.8")
                self.requires("glfw/3.5.1")
                self.requires(f"slang/{SLANG_VERSION}")
                self.requires("vulkan-loader/1.4.357.0")
            self.requires("lunasvg/3.5.0")
            self.requires("spirv-cross/1.4.357.0")
            self.requires("vulkan-headers/1.4.357.0")
            self.requires("vulkan-memory-allocator/3.3.0")
            self.requires("vulkan-utility-libraries/1.4.357.0")
        if self.options.physics:
            self.requires("joltphysics/5.7.0")
        if self.options.audio:
            if self.settings.os == "Emscripten":
                # Its headers only (EFX included): the browser plays through Emscripten's OpenAL, over WebAudio.
                self.requires("openal-soft/1.25.2", libs=False)
            else:
                self.requires("openal-soft/1.25.2")
            self.requires("libsndfile/1.2.2")
        if self.options.network and not web:
            # A page has no UDP socket: the Web build plays over WebSocket only.
            self.requires("enet/1.3.18")
        if self.options.script:
            self.requires("luau/0.749")
        if self.options.gui:
            self.requires("imgui/1.93.1-docking", transitive_headers=True, force=True)
            self.requires("imguizmo/1.10")
        if self.options.tracy:
            self.requires("tracy/0.15.0")
        # Owl Nest only.
        if self.options.nest:
            self.requires("imgui-color-text-edit/1.93.0")
            self.requires("md4c/0.6.0")
            # TLS of the runner downloads (`CPPHTTPLIB_OPENSSL_SUPPORT` on the Nest targets only, the engine and the
            # game runners stay without it).
            self.requires("openssl/4.1.1")
            # The runner archives are tar.gz, unpacked by Owl Nest.
            self.requires("zlib/1.4")
        # MCP HTTP transport on loopback and WebSocket server of the network module, header-only, built without TLS (the
        # recipe defaults); a page uses the WebSocket of the browser.
        if self.options.nest or (self.options.network and not web):
            self.requires("cpp-httplib/0.65.0")
        # Transitive versions newer than the ones their ConanCenter recipes pin.
        self.requires("flac/1.5.0", override=True)

    def build_requirements(self):
        if self.options.testing:
            self.test_requires("gtest/1.18.0")

    def generate(self):
        CMakeDeps(self).generate()
        tc = CMakeToolchain(self)
        # Never write a CMakeUserPresets.json in the source tree.
        tc.user_presets_path = False
        # Only read by `conan create` (CMake driven by Conan); cmake/Conan.cmake ignores this toolchain.
        tc.cache_variables["OWL_CONAN_INSTALL"] = False
        tc.cache_variables["OWL_BUILD_SHARED"] = bool(self.options.shared)
        tc.cache_variables["OWL_BUILD_NEST"] = False
        tc.cache_variables["OWL_TESTING"] = False
        tc.cache_variables["OWL_PROFILER"] = "tracy" if self.options.tracy else "none"
        tc.cache_variables["OWL_USE_CCACHE"] = False
        for module in ("render", "physics", "audio", "network", "script", "gui"):
            tc.cache_variables[f"OWL_MODULE_{module.upper()}"] = bool(self.options.get_safe(module))
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        CMake(self).install()

    def package_info(self):
        # Consumers use the CMake config installed by the engine (lib/cmake/OwlEngine, target Owl::OwlEngine):
        # the one OwlDrone and the CPack archives use, so `test_package` checks it.
        self.cpp_info.set_property("cmake_find_mode", "none")
        self.cpp_info.builddirs = ["."]
        self.cpp_info.libs = ["OwlEngine"]
        self.cpp_info.resdirs = ["assets"]
        self.cpp_info.defines = ["OWL_BUILD_SHARED", f"OWL_PLATFORM_{str(self.settings.os).upper()}"] + [
            f"OWL_WITH_{module.upper()}={int(bool(self.options.get_safe(module)))}"
            for module in ("render", "physics", "audio", "network", "script", "gui")
        ]
