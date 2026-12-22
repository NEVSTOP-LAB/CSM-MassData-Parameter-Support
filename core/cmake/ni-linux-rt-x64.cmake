set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

# Keep the SDK path available in CMake's compiler checks.
file(TO_CMAKE_PATH "$ENV{NILRT_SDK_ROOT}" _nilrt_sdk)
set(CMAKE_C_COMPILER
    "${_nilrt_sdk}/sysroots/i686-nilrtsdk-mingw32/usr/bin/x86_64-nilrt-linux/x86_64-nilrt-linux-gcc.exe")
set(CMAKE_SYSROOT "${_nilrt_sdk}/sysroots/core2-64-nilrt-linux")
if(_nilrt_sdk STREQUAL "" OR NOT EXISTS "${CMAKE_C_COMPILER}" OR
   NOT IS_DIRECTORY "${CMAKE_SYSROOT}/usr/include")
  message(FATAL_ERROR "Set NILRT_SDK_ROOT to the extracted NI Linux RT 2017 x64 SDK directory containing sysroots.")
endif()

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
