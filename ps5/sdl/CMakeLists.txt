# MDK PS5 - SDL3 for the PS5 as a static library, with its GPU API (MDK's
# renderer) on Vulkan. SDL is release 3.4.14 (rexglue-sdk-PS5's pinned
# commit) with rexglue's PS5 backends (patches/sdl-ps5.patch): the console's
# display through the linked RADV (VK_KHR_display), scePad, sceAudioOut.
# The options are rexglue's PS5 set (thirdparty/CMakeLists.txt), plus:
#   SDL_GPU on (rexglue presents with its own Vulkan code, MDK uses SDL_GPU);
#   SDL_SENSOR off (no motion sensors through SDL on the console; the game's
#   gyro aiming just finds none).
cmake_minimum_required(VERSION 3.20)
project(MdkPs5Sdl C)

if(NOT SDL_SOURCE_DIR)
  message(FATAL_ERROR "set SDL_SOURCE_DIR to the patched SDL checkout")
endif()

set(PS5 ON)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
set(SDL_VIDEO ON CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_GPU ON CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_METAL OFF CACHE BOOL "" FORCE)
set(SDL_LOCALE ON CACHE BOOL "" FORCE)
set(SDL_FILE OFF CACHE BOOL "" FORCE)
set(SDL_MISC OFF CACHE BOOL "" FORCE)
foreach(_mdk_sdl_off SDL_X11 SDL_WAYLAND SDL_KMSDRM SDL_OPENGL SDL_OPENGLES SDL_HIDAPI SDL_DBUS
        SDL_IBUS SDL_PIPEWIRE SDL_PULSEAUDIO SDL_ALSA SDL_JACK SDL_SNDIO SDL_OSS SDL_LIBUDEV
        SDL_CAMERA SDL_DIALOG SDL_SENSOR SDL_HAPTIC SDL_POWER SDL_TRAY SDL_LIBURING
        SDL_DLOPEN_NOTES SDL_DISKAUDIO SDL_DUMMYAUDIO SDL_DUMMYVIDEO SDL_OFFSCREEN SDL_INSTALL)
  set(${_mdk_sdl_off} OFF CACHE BOOL "" FORCE)
endforeach()

add_subdirectory(${SDL_SOURCE_DIR} sdl3)
