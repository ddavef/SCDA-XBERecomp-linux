# Splinter Cell: Double Agent (original Xbox), statically recompiled

cmake_minimum_required(VERSION 3.25)
project(scda LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zydis GIT_REPOSITORY https://github.com/zyantific/zydis.git GIT_TAG v4.1.1 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.0 GIT_SHALLOW TRUE)
# SDL3 for controllers and the headset's audio, static so it links into the exe
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
if(NOT WIN32)
    set(SDL_RENDER ON CACHE BOOL "" FORCE)  # the first start's progress window draws with it
endif()
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.16 GIT_SHALLOW TRUE)
# Opus for the wideband voice link, static, without the stack protector and fortify flags that need GCC's libssp
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_STACK_PROTECTOR OFF CACHE BOOL "" FORCE)
set(OPUS_FORTIFY_SOURCE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(opus GIT_REPOSITORY https://github.com/xiph/opus.git GIT_TAG v1.5.2 GIT_SHALLOW TRUE)
# the Vulkan renderer loads vulkan-1.dll at run time: the headers alone
FetchContent_Declare(vulkan_headers GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git GIT_TAG v1.4.304
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(zydis tomlplusplus imgui SDL3 opus vulkan_headers)
if(WIN32)
    # DXC as Microsoft releases it: DXIL for FSR and SPIR-V for Vulkan, which the Windows SDK's build leaves out
    FetchContent_Declare(dxc
        URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/dxc_2025_07_14.zip
        URL_HASH SHA256=9ad895a6b039e3a8f8c22a1009f866800b840a74b50db9218d13319e215ea8a4
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(dxc)
endif()
if(NOT WIN32)
    # the DXGI format enum the renderers share, from Microsoft's headers for Linux (Windows has it in its SDK):
    # downloaded only, its own project is not built
    FetchContent_Declare(directx_headers GIT_REPOSITORY https://github.com/microsoft/DirectX-Headers.git
        GIT_TAG v1.621.0 GIT_SHALLOW TRUE SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(directx_headers)
    set(DXGI_FORMAT_INCLUDE ${directx_headers_SOURCE_DIR}/include/directx)
    # DXC as Microsoft releases it for Linux, the Windows one's release: its headers for the build, and
    # libdxcompiler.so beside the executables for SPIR-V, which the Steam Runtime has none of (the system's is the
    # fallback)
    FetchContent_Declare(dxc
        URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/linux_dxc_2025_07_14.x86_64.tar.gz
        URL_HASH SHA256=f2213da1fc99dc8778c8823078e16ba97c7f80f86a1d4520ab1adf4b462bc48c
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(dxc)
endif()

# the SDK, for its sound alone: a checkout beside this repository, else downloaded
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp)
else()
    set(SDK_TAG main)
    if(NOT WIN32)
        # one commit, so a release builds the same again; moved on with each merge from upstream
        set(SDK_TAG 61add02d5683427087d4a21f3a039d8c2e8f64f7)
    endif()
    FetchContent_Declare(xbe_sdk GIT_REPOSITORY https://github.com/TGP482/XboxXBE-Recomp.git GIT_TAG ${SDK_TAG})
    FetchContent_MakeAvailable(xbe_sdk)
    set(SDK ${xbe_sdk_SOURCE_DIR})
endif()

file(GLOB RECOMP_CONFIGS CONFIGURE_DEPENDS config/*.toml)

# What the game needs to build its code on the player's PC (src/app/game_code.cpp), beside the executables: the
# recompiler, clang and lld from the toolchain building this, the configs and the headers the generated code includes
set(COMPILER_DIR ${CMAKE_BINARY_DIR}/compiler)
get_filename_component(LLVM_BIN ${CMAKE_CXX_COMPILER} DIRECTORY)
if(WIN32)
    set(COMPILER_TOOLS ${LLVM_BIN}/clang.exe ${LLVM_BIN}/lld-link.exe)
endif()  # Linux: a release brings LLVM's own (release.sh), a build of this tree uses the system's
file(GLOB COMPILER_HEADERS CONFIGURE_DEPENDS src/cpu/x86_ops.h src/cpu/x86_context.h)
file(GLOB FREESTANDING_HEADERS CONFIGURE_DEPENDS src/cpu/freestanding/*)
add_custom_target(compiler_files ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${COMPILER_DIR}/config ${COMPILER_DIR}/include/cpu
            ${COMPILER_DIR}/include/freestanding
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${COMPILER_TOOLS}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/LLVM-LICENSE.txt ${COMPILER_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${RECOMP_CONFIGS} ${COMPILER_DIR}/config
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${COMPILER_HEADERS} ${COMPILER_DIR}/include/cpu
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FREESTANDING_HEADERS} ${COMPILER_DIR}/include/freestanding
    VERBATIM)

# x86 to C++ recompiler
file(GLOB RECOMP_SOURCES CONFIGURE_DEPENDS tools/recomp/*.cpp)
add_executable(xbe_recomp ${RECOMP_SOURCES})
set_target_properties(xbe_recomp PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${COMPILER_DIR})
target_include_directories(xbe_recomp PRIVATE src tools/recomp)
target_compile_definitions(xbe_recomp PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xbe_recomp PRIVATE Zydis tomlplusplus::tomlplusplus)

set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)

# AMD FSR 3, built from the open source AMD FSR SDK in third_party/fidelityfx with the glue in src/gpu/fsr; its
# shaders go to the FSR folder beside the exe, compiled when first used
set(FFX_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fidelityfx)
set(FFX_DEFINES FFX_BACKEND_DX12 FFX_UPSCALER NOMINMAX)
file(GLOB_RECURSE FFX_SOURCES CONFIGURE_DEPENDS ${FFX_DIR}/*.cpp)
# upscaling alone: the SDK's frame generation stays out of the build
list(FILTER FFX_SOURCES EXCLUDE REGEX "/framegeneration/")
if(NOT WIN32)
    # Linux: the Vulkan backend alone, the rest of the SDK built for it too, with what it takes from Microsoft's C
    # library (src/platform/linux/ffx_compat.h) ahead of each file
    list(FILTER FFX_SOURCES EXCLUDE REGEX "/backend/dx12/")
    set(FFX_DEFINES FFX_BACKEND_VK FFX_UPSCALER)
    # SHELL: as one, so CMake does not merge it with the files' other -include
    set(FFX_COMPAT "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/ffx_compat.h")
endif()
add_library(fidelityfx STATIC ${FFX_SOURCES})
target_include_directories(fidelityfx PRIVATE ${FFX_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/fsr
    ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(fidelityfx PRIVATE FFX_UPSCALER NOMINMAX UNICODE _UNICODE
    _CRT_SECURE_NO_WARNINGS)
# ffx_message.cpp uses FFX_UNUSED without including the header that defines it
target_compile_options(fidelityfx PRIVATE -w -include ${FFX_DIR}/api/internal/ffx_util.h)
target_link_libraries(fidelityfx PRIVATE Vulkan::Headers)
if(NOT WIN32)
    target_compile_options(fidelityfx BEFORE PRIVATE ${FFX_COMPAT})
    # the upscaler's provider id is written with Microsoft's ui64 suffix
    set_property(SOURCE ${FFX_DIR}/upscalers/fsr3/internal/ffx_provider_fsr3upscale.cpp APPEND PROPERTY
        COMPILE_OPTIONS -fms-extensions)
endif()
# Direct3D 12's and Vulkan's backends in one build: the Vulkan sources call Vulkan by name through vulkan_api, and
# each backend's API entry points carry its name, src/gpu/fsr/backends.cpp picking between them
set(FFX_VK_SOURCES ${FFX_SOURCES})
list(FILTER FFX_VK_SOURCES INCLUDE REGEX "/vk/")
set(FFX_DX12_SOURCES ${FFX_SOURCES})
list(FILTER FFX_DX12_SOURCES EXCLUDE REGEX "/vk/")
if(NOT WIN32)
    # Linux: every source Vulkan's
    set(FFX_VK_SOURCES ${FFX_SOURCES})
    set(FFX_DX12_SOURCES)
endif()
set_property(SOURCE ${FFX_DX12_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS FFX_BACKEND_DX12)
set_property(SOURCE ${FFX_VK_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS FFX_BACKEND_VK)
set_property(SOURCE ${FFX_VK_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
    -include ${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/fsr/ffx_vulkan.h)
foreach(backend dx12 vk)
    string(TOUPPER ${backend} suffix)
    foreach(entry CreateBackend GetDevice GetResourceSizeFromDescription GetBackendContextGpuMemoryUsage)
        set_property(SOURCE ${FFX_DIR}/backend/${backend}/ffx_backends_${backend}.cpp APPEND PROPERTY
            COMPILE_DEFINITIONS ${entry}=${entry}${suffix})
    endforeach()
endforeach()
file(GLOB FSR_GLUE_SOURCES CONFIGURE_DEPENDS src/gpu/fsr/*.cpp)
set_source_files_properties(src/gpu/fsr.cpp ${FSR_GLUE_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-isystem;${FFX_DIR};-I${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/fsr" COMPILE_DEFINITIONS "${FFX_DEFINES}")
if(NOT WIN32)
    # a source's own options are not merged (nor take SHELL:)
    set_property(SOURCE src/gpu/fsr.cpp ${FSR_GLUE_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
        -include ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/ffx_compat.h)
endif()
file(GLOB_RECURSE FSR_SHADERS RELATIVE ${FFX_DIR} CONFIGURE_DEPENDS
    ${FFX_DIR}/api/internal/gpu/*
    ${FFX_DIR}/upscalers/fsr3/include/gpu/*
    ${FFX_DIR}/upscalers/fsr3/internal/shaders/*)
foreach(file ${FSR_SHADERS})
    configure_file(${FFX_DIR}/${file} ${CMAKE_BINARY_DIR}/FSR/shaders/${file} COPYONLY)
endforeach()
configure_file(${FFX_DIR}/license.txt ${CMAKE_BINARY_DIR}/FSR/license.txt COPYONLY)

# the shader compiler for FSR and Vulkan, dxcompiler.dll and dxil.dll: the release's unless SCDA_DXC_DIR says
if(NOT SCDA_DXC_DIR AND WIN32)
    set(SCDA_DXC_DIR ${dxc_SOURCE_DIR}/bin/x64)
endif()

file(GLOB HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER HOST_SOURCES EXCLUDE REGEX "/src/(game|versus)/")
list(APPEND HOST_SOURCES ${FSR_GLUE_SOURCES} ${SDK}/runtime/xdk/dsound.cpp ${SDK}/runtime/xdk/dsp_image.cpp
    ${SDK}/runtime/xdk/sound_capture.cpp ${SDK}/runtime/audio/xaudio2.cpp)
# how this game's DirectSound library is laid out, read from the SDK so a new key there reaches the sound
set(XDK_LAYOUT ${SDK}/xdk/5849/layout.toml)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${XDK_LAYOUT})
file(STRINGS ${XDK_LAYOUT} XDK_KEYS REGEX "^[A-Za-z0-9_]+ *=")
list(TRANSFORM XDK_KEYS REPLACE "^([A-Za-z0-9_]+) *= *([0-9A-Fa-fx]+).*" "XDK_\\1=\\2")
set_source_files_properties(${SDK}/runtime/xdk/dsound.cpp PROPERTIES COMPILE_DEFINITIONS "${XDK_KEYS}")
# SDL's and Opus's headers go to the input, gyro and voice code alone (both are linked LINK_ONLY)
set_source_files_properties(src/core/input.cpp src/core/gyro.cpp src/audio/voice.cpp src/audio/voice_link.cpp
    PROPERTIES
    INCLUDE_DIRECTORIES "${sdl3_SOURCE_DIR}/include;${opus_SOURCE_DIR}/include")

if(NOT WIN32)
    # Linux: the shared sources, without the Windows only ones (Direct3D, XAudio2, and the Win32 window's, whose
    # cursor, splash, relaunch handover, first start and system details src/platform/linux has its own of)
    set(LINUX_LEFT_OUT
        app/cursor app/game_code app/handover app/main app/splash app/system_info
        gpu/d3d11 gpu/d3d12)
    set(LINUX_HOST_SOURCES ${HOST_SOURCES})
    foreach(file ${LINUX_LEFT_OUT})
        list(REMOVE_ITEM LINUX_HOST_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/${file}.cpp)
    endforeach()
    # the SDK's sound plays through src/platform/linux/audio.cpp
    list(REMOVE_ITEM LINUX_HOST_SOURCES ${SDK}/runtime/audio/xaudio2.cpp)
    set_source_files_properties(${SDK}/runtime/xdk/dsound.cpp ${SDK}/runtime/xdk/sound_capture.cpp PROPERTIES
        COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/sdk_compat.h")
    file(GLOB LINUX_PLATFORM_SOURCES CONFIGURE_DEPENDS src/platform/linux/*.cpp)
    list(APPEND LINUX_HOST_SOURCES ${LINUX_PLATFORM_SOURCES})
    # ImGui's SDL3 backend predates SDL 3.2's names (SDL_TRUE); SDL maps them for it alone
    set_source_files_properties(${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp PROPERTIES COMPILE_DEFINITIONS SDL_ENABLE_OLD_NAMES)
    # the compositor's activation tokens for the relaunch handover (src/platform/linux/handover.cpp): the protocol
    # SDL's source carries, made into client code, and libwayland-client
    find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    set(WAYLAND_GEN ${CMAKE_BINARY_DIR}/wayland)
    set(XDG_ACTIVATION_XML ${sdl3_SOURCE_DIR}/wayland-protocols/xdg-activation-v1.xml)
    add_custom_command(
        OUTPUT ${WAYLAND_GEN}/xdg-activation-v1-client-protocol.h ${WAYLAND_GEN}/xdg-activation-v1-protocol.c
        COMMAND ${CMAKE_COMMAND} -E make_directory ${WAYLAND_GEN}
        COMMAND ${WAYLAND_SCANNER} client-header ${XDG_ACTIVATION_XML} ${WAYLAND_GEN}/xdg-activation-v1-client-protocol.h
        COMMAND ${WAYLAND_SCANNER} private-code ${XDG_ACTIVATION_XML} ${WAYLAND_GEN}/xdg-activation-v1-protocol.c
        DEPENDS ${XDG_ACTIVATION_XML}
        VERBATIM)
    list(APPEND LINUX_HOST_SOURCES ${WAYLAND_GEN}/xdg-activation-v1-client-protocol.h
        ${WAYLAND_GEN}/xdg-activation-v1-protocol.c)
    find_package(Threads REQUIRED)
    # the recompiled game code, its own per build tree for a release build (release.sh)
    set(SCDA_GENERATED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/generated CACHE PATH "where xbe_recomp writes the game's C++")
    # lld links the executables where it is installed; the Steam Runtime SDK has the default linker only
    find_program(SCDA_LD_LLD ld.lld)
    set(SCDA_EXE_LINKER)
    if(SCDA_LD_LLD)
        set(SCDA_EXE_LINKER -fuse-ld=lld)
    endif()
    # the game code's partitions are large: fewer at once than the cores, to stay within memory
    set(SCDA_CODE_JOBS 4 CACHE STRING "game code partitions compiled at once")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS game_code=${SCDA_CODE_JOBS})
endif()

# Generate build_info.h and track it as a dependency of version-related
find_package(Git QUIET)
set(BUILD_INFO ${CMAKE_CURRENT_BINARY_DIR}/build_info.h)
add_custom_target(build_info
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${BUILD_INFO} -DGIT=${GIT_EXECUTABLE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/build_info.cmake
    BYPRODUCTS ${BUILD_INFO}
    VERBATIM)
set_source_files_properties(src/app/system_info.cpp src/app/version.rc PROPERTIES
    INCLUDE_DIRECTORIES ${CMAKE_CURRENT_BINARY_DIR} OBJECT_DEPENDS ${BUILD_INFO})
if(NOT WIN32)
    set_source_files_properties(src/platform/linux/system_info.cpp PROPERTIES
        INCLUDE_DIRECTORIES ${CMAKE_CURRENT_BINARY_DIR} OBJECT_DEPENDS ${BUILD_INFO})
endif()

# One executable per recompiled image: the shared host and the game hooks only that image has. The image's code goes
# to <target>.dll beside it, which the executable delay loads: built here from the image's config (partitions as that
# config sets them), while a release leaves it out and the executable builds it from the player's xbe
# (src/app/game_code.cpp, which compiles with the same flags).
function(scda_image target xbe config partitions game_dir)
    set(GEN ${CMAKE_CURRENT_SOURCE_DIR}/generated/${game_dir})
    set(recompile_overrides)
    if(NOT WIN32)
        # Linux: where SCDA_GENERATED_DIR says, so a release build in its own tree leaves this one's alone
        set(GEN ${SCDA_GENERATED_DIR}/${game_dir})
        set(recompile_overrides ${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe} ${GEN})
    endif()
    set(GEN_SOURCES ${GEN}/x86_func_mapping.cpp)
    math(EXPR last "${partitions} - 1")
    foreach(i RANGE ${last})
        list(APPEND GEN_SOURCES ${GEN}/x86_recomp.${i}.cpp)
    endforeach()
    set(import_lib)
    set(import_lib_command)
    if(WIN32)
        set(import_lib ${GEN}/code.lib)
        set(import_lib_command COMMAND ${LLVM_BIN}/lld-link.exe /lib /machine:x64 /def:${GEN}/imports.def
            /out:${GEN}/code.lib)
    endif()
    add_custom_command(
        OUTPUT ${GEN}/codegen.stamp
        BYPRODUCTS ${GEN_SOURCES} ${GEN}/x86_recomp_shared.h ${GEN}/image_symbols.h ${GEN}/exports.def
                   ${GEN}/imports.def ${import_lib}
        COMMAND xbe_recomp config/${config} ${recompile_overrides}
        ${import_lib_command}
        COMMAND ${CMAKE_COMMAND} -E touch ${GEN}/codegen.stamp
        DEPENDS xbe_recomp ${RECOMP_CONFIGS} ${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Recompiling ${xbe}"
        VERBATIM)
    add_custom_target(recompile_${target} DEPENDS ${GEN}/codegen.stamp)
    file(GLOB GAME_SOURCES CONFIGURE_DEPENDS src/${game_dir}/*.cpp)
    # the xbe's SHA-1: the executable checks the game it finds is the release it was made from
    set(xbe_file ${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${xbe_file})
    file(SHA1 ${xbe_file} xbe_sha1)
    set(XBE_HASH ${CMAKE_CURRENT_BINARY_DIR}/${target}_xbe.cpp)
    file(CONFIGURE OUTPUT ${XBE_HASH} CONTENT "extern const char kImageSha1[] = \"${xbe_sha1}\";\n")
    if(NOT WIN32)
        # Linux: the executable exports everything it defines; the game code, <target>.so beside it, binds to that
        # as the executable loads it, linked with the list of the functions the executable overrides
        # (tools/overrides.cmake, written after each link of the executable)
        set(overrides ${COMPILER_DIR}/${target}.overrides)
        add_executable(${target} ${LINUX_HOST_SOURCES} ${GAME_SOURCES} ${XBE_HASH}
            ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
            ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
        add_dependencies(${target} recompile_${target} build_info compiler_files)
        set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON)
        # src first: the SDK's sound builds against this kernel
        target_include_directories(${target} PRIVATE src ${GEN} ${SDK}/runtime)
        target_include_directories(${target} SYSTEM PRIVATE ${imgui_SOURCE_DIR} ${sdl3_SOURCE_DIR}/include
            ${DXGI_FORMAT_INCLUDE} ${WAYLAND_GEN} ${dxc_SOURCE_DIR}/include)
        target_compile_options(${target} PRIVATE -fno-strict-aliasing)
        target_compile_definitions(${target} PRIVATE IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
        target_link_libraries(${target} PRIVATE tomlplusplus::tomlplusplus Vulkan::Headers
            $<LINK_ONLY:SDL3::SDL3-static> $<LINK_ONLY:opus> ${CMAKE_DL_LIBS} Threads::Threads PkgConfig::WAYLAND_CLIENT
            fidelityfx)
        target_link_options(${target} PRIVATE ${SCDA_EXE_LINKER})
        # a byproduct of the link, so Ninja looks at it again afterwards and relinks the game code when it changed
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DEXE=$<TARGET_FILE:${target}> -DOUT=${overrides}
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/overrides.cmake
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${dxc_SOURCE_DIR}/lib/libdxcompiler.so $<TARGET_FILE_DIR:${target}>
            BYPRODUCTS ${overrides}
            VERBATIM)

        # without a C library or crt files, as the first start build links it: its C library calls, and the
        # C++ runtime's its catch clauses need, bind to the libraries the executable loaded
        add_library(${target}_code SHARED ${GEN_SOURCES})
        # relinked with the executable, as a DLL is with its import library: a library without a first start's
        # stamp is current when newer than the executable (src/platform/linux/game_code.cpp)
        set_target_properties(${target}_code PROPERTIES OUTPUT_NAME ${target} PREFIX "" SUFFIX ".so"
            CXX_EXTENSIONS OFF LINK_DEPENDS "${overrides};$<TARGET_FILE:${target}>" JOB_POOL_COMPILE game_code)
        add_dependencies(${target}_code recompile_${target} ${target})
        target_include_directories(${target}_code PRIVATE src ${GEN})
        target_include_directories(${target}_code SYSTEM PRIVATE src/cpu/freestanding)
        target_compile_definitions(${target}_code PRIVATE X86_GAME_CODE)
        target_compile_options(${target}_code PRIVATE -O2 -fno-strict-aliasing -nostdinc -nostdinc++ -w)
        target_link_options(${target}_code PRIVATE -fuse-ld=lld -nostdlib -Wl,--dynamic-list=${overrides})
        # a stamp from an earlier first start build would outrank this library
        add_custom_command(TARGET ${target}_code POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -f ${COMPILER_DIR}/work/${target}/built.txt)
        return()
    endif()
    add_executable(${target} WIN32 ${HOST_SOURCES} ${GAME_SOURCES} ${IMGUI_SOURCES} ${XBE_HASH}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/app/version.rc)
    add_dependencies(${target} recompile_${target} build_info compiler_files)
    # the import library of what the executable exports to its DLL goes to the compiler folder
    set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON ARCHIVE_OUTPUT_DIRECTORY ${COMPILER_DIR})
    # src first: the SDK's sound builds against this kernel
    target_include_directories(${target} PRIVATE src ${GEN} ${SDK}/runtime)
    target_include_directories(${target} SYSTEM PRIVATE ${imgui_SOURCE_DIR})
    target_compile_options(${target} PRIVATE -fno-strict-aliasing)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
    target_link_libraries(${target} PRIVATE tomlplusplus::tomlplusplus Vulkan::Headers $<LINK_ONLY:SDL3::SDL3-static> $<LINK_ONLY:opus> d3d11 d3d12 dxgi dxguid d3dcompiler xaudio2 ole32 windowscodecs dbghelp winmm dwmapi ws2_32)
    target_link_libraries(${target} PRIVATE ${GEN}/code.lib delayimp fidelityfx)
    if(SCDA_DXC_DIR)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SCDA_DXC_DIR}/dxcompiler.dll ${SCDA_DXC_DIR}/dxil.dll
                    $<TARGET_FILE_DIR:${target}>)
    endif()
    target_link_options(${target} PRIVATE -fuse-ld=lld -g -Wl,/delayload:${target}.dll)

    # without a C runtime: the executable passes on what the code calls
    add_library(${target}_code SHARED ${GEN_SOURCES})
    set_target_properties(${target}_code PROPERTIES OUTPUT_NAME ${target} CXX_EXTENSIONS OFF)
    add_dependencies(${target}_code recompile_${target})
    target_include_directories(${target}_code PRIVATE src ${GEN})
    target_include_directories(${target}_code SYSTEM PRIVATE src/cpu/freestanding)
    target_compile_definitions(${target}_code PRIVATE X86_GAME_CODE)
    target_compile_options(${target}_code PRIVATE -fms-compatibility-version=19.40 -O2 -fno-strict-aliasing -nostdinc
        -nostdinc++ -w)
    target_link_libraries(${target}_code PRIVATE ${target})
    target_link_options(${target}_code PRIVATE -fuse-ld=lld -Wl,/noentry,/nodefaultlib,/opt:noicf
        -Wl,/def:${GEN}/exports.def)
    # a stamp from an earlier build on the executable's first start would outrank this DLL
    add_custom_command(TARGET ${target}_code POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -f ${COMPILER_DIR}/work/${target}/built.txt)
endfunction()

scda_image(SCDA default.xbe scda_v2.toml 128 game)        # solo and co-op
scda_image(SCDA_Versus sc4_adv.xbe sc4_adv.toml 64 versus)  # versus
