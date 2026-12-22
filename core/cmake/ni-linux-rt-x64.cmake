set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(_nilrt_sdk "/usr/local/oecore-x86_64")
set(CMAKE_C_COMPILER
    "${_nilrt_sdk}/sysroots/x86_64-nilrtsdk-linux/usr/bin/x86_64-nilrt-linux/x86_64-nilrt-linux-gcc")
set(CMAKE_SYSROOT "${_nilrt_sdk}/sysroots/core2-64-nilrt-linux")
if(NOT EXISTS "${CMAKE_C_COMPILER}" OR NOT IS_DIRECTORY "${CMAKE_SYSROOT}/usr/include")
  message(FATAL_ERROR "NI Linux RT x64 SDK not found under ${_nilrt_sdk}; install ni-linuxrt-toolchain.")
endif()

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
