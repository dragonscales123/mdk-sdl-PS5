# MDK PS5 - build .NET NativeAOT's native runtime for the PS5 (as FreeBSD)
# from a dotnet/runtime checkout (DOTNET_RUNTIME_DIR), with the payload
# SDK's prospero.cmake toolchain. It takes the pieces of src/coreclr's
# top-level build the NativeAOT runtime needs and nothing else (no PAL, no
# hosts, no JIT): Runtime.WorkstationGC, the bootstrapper, aotminipal,
# eventpipe (disabled flavour), and the native libraries (System.Native,
# System.IO.Compression.Native) as static archives.
cmake_minimum_required(VERSION 3.20)
project(MdkPs5NativeAot C CXX ASM)
set(MDK_PS5 1)

if(NOT DOTNET_RUNTIME_DIR)
  message(FATAL_ERROR "set DOTNET_RUNTIME_DIR to a dotnet/runtime checkout")
endif()

include(${DOTNET_RUNTIME_DIR}/eng/native/configurepaths.cmake)
include(${CLR_ENG_NATIVE_DIR}/configurecompiler.cmake)

include_directories("${CLR_SRC_NATIVE_DIR}")
include_directories("${CLR_SRC_NATIVE_DIR}/inc")

set(CLR_DIR ${DOTNET_RUNTIME_DIR}/src/coreclr)
set(VM_DIR ${CLR_DIR}/vm)
set(GENERATED_INCLUDE_DIR ${CMAKE_CURRENT_BINARY_DIR}/inc)
set(GENERATED_EVENTING_DIR ${CMAKE_CURRENT_BINARY_DIR}/Eventing)
set(CMAKE_INSTALL_MESSAGE LAZY)

include(${CLR_DIR}/components.cmake)

set(EP_GENERATED_HEADER_PATH "${GENERATED_INCLUDE_DIR}")
include(${CLR_SRC_NATIVE_DIR}/eventpipe/configure.cmake)
add_subdirectory(${CLR_SRC_NATIVE_DIR}/containers containers)
add_subdirectory(${CLR_SRC_NATIVE_DIR}/eventpipe eventpipe)
add_subdirectory(${CLR_SRC_NATIVE_DIR}/minipal shared_minipal)
add_subdirectory(${CLR_DIR}/minipal minipal)

# The official build generates these from eng/Versions.props; the version is
# the checkout's tag (DOTNET_RUNTIME_VERSION, e.g. 10.0.15).
if(NOT DOTNET_RUNTIME_VERSION)
  set(DOTNET_RUNTIME_VERSION 10.0.0)
endif()
string(REPLACE "." ";" _mdk_ver "${DOTNET_RUNTIME_VERSION}")
list(GET _mdk_ver 0 _mdk_major)
list(GET _mdk_ver 1 _mdk_minor)
list(GET _mdk_ver 2 _mdk_patch)
set(MDK_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(WRITE ${MDK_GENERATED_DIR}/runtime_version.h
"#define RuntimeAssemblyMajorVersion ${_mdk_major}
#define RuntimeAssemblyMinorVersion ${_mdk_minor}
#define RuntimeFileMajorVersion ${_mdk_major}
#define RuntimeFileMinorVersion ${_mdk_minor}
#define RuntimeFileBuildVersion ${_mdk_patch}
#define RuntimeFileRevisionVersion 0
#define RuntimeProductMajorVersion ${_mdk_major}
#define RuntimeProductMinorVersion ${_mdk_minor}
#define RuntimeProductPatchVersion ${_mdk_patch}
#define RuntimeProductVersion ${DOTNET_RUNTIME_VERSION}
")
file(WRITE ${MDK_GENERATED_DIR}/_version.h "#define VER_PRODUCTVERSION_STR \"${DOTNET_RUNTIME_VERSION}\"\n")
include_directories(${MDK_GENERATED_DIR})
include_directories(${CLR_ARTIFACTS_OBJ_DIR})
# PS5: the runtime's bundled libunwind finds the title's unwind tables
# through the linker layout's __eh_frame(_hdr)_start/_end symbols
# (PS5_Vulkan's ps5-pie-unwind.ld), as the SDK's libunwind does: there is no
# dl_iterate_phdr to walk the loaded images with.
add_compile_definitions(_LIBUNWIND_IS_BAREMETAL _LIBUNWIND_SUPPORT_DWARF_INDEX)
add_subdirectory(${CLR_DIR}/nativeaot nativeaot)

set(STATIC_LIBS_ONLY 1)
add_subdirectory(libs libs-native)
