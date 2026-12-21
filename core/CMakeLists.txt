cmake_minimum_required(VERSION 3.16)
project(csm_massdata C)

if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/utf-8)
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(CSM_ARCH_TAG x86)
else()
  string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" CSM_PROCESSOR_LOWER)
  if(CSM_PROCESSOR_LOWER MATCHES "^(aarch64|arm64|arm64e)$")
    set(CSM_ARCH_TAG arm64)
  else()
    set(CSM_ARCH_TAG x64)
  endif()
endif()

set(CSM_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../tests")

find_package(Threads REQUIRED)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(csm_massdata SHARED src/csm_massdata.c)
target_include_directories(csm_massdata PUBLIC include)
target_compile_definitions(csm_massdata PRIVATE CSM_MASSDATA_BUILD)
target_link_libraries(csm_massdata PRIVATE Threads::Threads)
if(MSVC)
  target_compile_options(csm_massdata PRIVATE /W4 /WX)
else()
  target_compile_options(csm_massdata PRIVATE -Wall -Wextra -Werror)
endif()
if(NOT WIN32)
  target_link_libraries(csm_massdata PRIVATE m)
  target_link_options(csm_massdata PRIVATE -Wl,-z,nodelete)
  set_target_properties(csm_massdata PROPERTIES C_VISIBILITY_PRESET hidden)
endif()
set_target_properties(csm_massdata PROPERTIES
  OUTPUT_NAME "csm_massdata.${CSM_ARCH_TAG}"
  VERSION 1.0.0
  SOVERSION 1
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(WIN32)
  set(CSM_INSTALL_PLATFORM win)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(CSM_INSTALL_PLATFORM linux)
else()
  string(TOLOWER "${CMAKE_SYSTEM_NAME}" CSM_INSTALL_PLATFORM)
endif()
math(EXPR CSM_INSTALL_BITS "${CMAKE_SIZEOF_VOID_P} * 8")
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../addons/MassData-Parameter/lib"
    CACHE PATH "Install path prefix" FORCE)
endif()
install(TARGETS csm_massdata
  RUNTIME DESTINATION "${CSM_INSTALL_PLATFORM}${CSM_INSTALL_BITS}"
  LIBRARY DESTINATION "${CSM_INSTALL_PLATFORM}${CSM_INSTALL_BITS}"
  ARCHIVE DESTINATION "${CSM_INSTALL_PLATFORM}${CSM_INSTALL_BITS}")
install(FILES include/csm_massdata.h DESTINATION include)

option(CSM_BUILD_FEATURE_EXAMPLE "Build the native feature example library" OFF)
if(CSM_BUILD_FEATURE_EXAMPLE)
  add_library(csm_feature SHARED
    "${CMAKE_CURRENT_SOURCE_DIR}/../example/multi-language/native/csm_feature.c")
  target_include_directories(csm_feature PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../example/multi-language/native")
  target_compile_definitions(csm_feature PRIVATE CSM_FEATURE_BUILD)
  target_link_libraries(csm_feature PRIVATE csm_massdata)
  if(NOT WIN32)
    target_link_libraries(csm_feature PRIVATE m)
  endif()
  set_target_properties(csm_feature PROPERTIES
    OUTPUT_NAME "csm_feature.${CSM_ARCH_TAG}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
  if(NOT WIN32)
    set_target_properties(csm_feature PROPERTIES
      BUILD_RPATH "$ORIGIN"
      INSTALL_RPATH "$ORIGIN")
  endif()
endif()

if(CSM_BUILD_FEATURE_EXAMPLE)
  add_executable(test_csm_feature
    "${CSM_TESTS_DIR}/example/native/test_csm_feature.c")
  target_include_directories(test_csm_feature PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../example/multi-language/native")
  target_link_libraries(test_csm_feature PRIVATE csm_feature csm_massdata)
  if(NOT WIN32)
    target_link_libraries(test_csm_feature PRIVATE m)
  endif()
  set_target_properties(test_csm_feature PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(test_core "${CSM_TESTS_DIR}/core/test_core.c")
  target_link_libraries(test_core PRIVATE csm_massdata Threads::Threads)
  set_target_properties(test_core PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  add_test(NAME core_behavior COMMAND "$<TARGET_FILE:test_core>")
  set_tests_properties(core_behavior PROPERTIES LABELS native)

  add_executable(test_multiple_libraries "${CSM_TESTS_DIR}/core/test_multiple_libraries.c")
  target_link_libraries(test_multiple_libraries PRIVATE csm_massdata Threads::Threads ${CMAKE_DL_LIBS})
  set_target_properties(test_multiple_libraries PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  add_custom_command(TARGET test_multiple_libraries POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:test_multiple_libraries>/copy"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:csm_massdata>"
            "$<TARGET_FILE_DIR:test_multiple_libraries>/copy/$<TARGET_FILE_NAME:csm_massdata>")
  add_test(NAME multiple_libraries_native COMMAND "$<TARGET_FILE:test_multiple_libraries>"
           "$<TARGET_FILE:csm_massdata>"
           "$<TARGET_FILE_DIR:test_multiple_libraries>/copy/$<TARGET_FILE_NAME:csm_massdata>")
  set_tests_properties(multiple_libraries_native PROPERTIES LABELS native)

  add_executable(bench_core "${CSM_TESTS_DIR}/core/bench_core.c")
  target_link_libraries(bench_core PRIVATE csm_massdata)
  set_target_properties(bench_core PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

  add_executable(bench_contention_worker "${CSM_TESTS_DIR}/core/bench_contention_worker.c")
  target_link_libraries(bench_contention_worker PRIVATE csm_massdata)
  set_target_properties(bench_contention_worker PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

  add_executable(mp_worker "${CSM_TESTS_DIR}/core/mp_worker.c")
  target_link_libraries(mp_worker PRIVATE csm_massdata)
  set_target_properties(mp_worker PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  add_executable(mp_a "${CSM_TESTS_DIR}/core/mp_worker.c")
  target_link_libraries(mp_a PRIVATE csm_massdata)
  set_target_properties(mp_a PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  add_executable(mp_b "${CSM_TESTS_DIR}/core/mp_worker.c")
  target_link_libraries(mp_b PRIVATE csm_massdata)
  set_target_properties(mp_b PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

  add_executable(lifecycle_worker "${CSM_TESTS_DIR}/core/lifecycle_worker.c")
  target_link_libraries(lifecycle_worker PRIVATE csm_massdata Threads::Threads)
  set_target_properties(lifecycle_worker PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

  add_executable(labview_scope "${CSM_TESTS_DIR}/core/scope_launcher.c")
  set_target_properties(labview_scope PROPERTIES
    OUTPUT_NAME labview
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME simulation_benchmark_smoke
      COMMAND "${Python3_EXECUTABLE}" "${CSM_TESTS_DIR}/core/test_bench_simulation.py"
              --worker "$<TARGET_FILE:bench_contention_worker>")
    set_tests_properties(simulation_benchmark_smoke PROPERTIES LABELS integration)
    add_test(NAME multiprocess
      COMMAND "${Python3_EXECUTABLE}" "${CSM_TESTS_DIR}/core/test_multiprocess.py"
              --a "$<TARGET_FILE:mp_a>" --b "$<TARGET_FILE:mp_b>")
    add_test(NAME cross_language
      COMMAND "${Python3_EXECUTABLE}" "${CSM_TESTS_DIR}/core/test_cross_language.py"
              --library "$<TARGET_FILE:csm_massdata>"
              --c-exe "$<TARGET_FILE:mp_b>"
              --python-worker "${CSM_TESTS_DIR}/core/mp_python_worker.py")
    add_test(NAME crash_recovery
      COMMAND "${Python3_EXECUTABLE}" "${CSM_TESTS_DIR}/core/test_crash_recovery.py"
              --library "$<TARGET_FILE:csm_massdata>"
              --python-worker "${CSM_TESTS_DIR}/core/crash_writer.py")
    add_test(NAME labview_scope
      COMMAND "${Python3_EXECUTABLE}" "${CSM_TESTS_DIR}/core/test_labview_scope.py"
              --launcher "$<TARGET_FILE:labview_scope>"
              --a "$<TARGET_FILE:mp_a>" --b "$<TARGET_FILE:mp_b>")
    add_test(NAME lifecycle
      COMMAND "${Python3_EXECUTABLE}" "${CSM_TESTS_DIR}/core/test_lifecycle.py"
              --library "$<TARGET_FILE:csm_massdata>"
              --worker "$<TARGET_FILE:lifecycle_worker>")
    add_test(NAME multiple_libraries
      COMMAND "${Python3_EXECUTABLE}" "${CSM_TESTS_DIR}/core/test_lifecycle.py"
              --library "$<TARGET_FILE:csm_massdata>"
              --worker "$<TARGET_FILE:lifecycle_worker>" --only multiple-libraries
              --only status-crash-cleanup)
    if(NOT WIN32)
      add_test(NAME posix_directory_security
        COMMAND "${Python3_EXECUTABLE}"
                "${CSM_TESTS_DIR}/core/test_posix_directory_security.py"
                --library "$<TARGET_FILE:csm_massdata>")
      set_tests_properties(posix_directory_security PROPERTIES LABELS integration)
    endif()
    set_tests_properties(multiprocess cross_language crash_recovery labview_scope lifecycle multiple_libraries
      PROPERTIES LABELS integration)
  endif()

  if(CSM_BUILD_FEATURE_EXAMPLE)
    enable_language(CXX)
    add_executable(test_native_cpp "${CSM_TESTS_DIR}/core/test_native_cpp.cpp")
    target_include_directories(test_native_cpp PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/../example/multi-language/native")
    target_link_libraries(test_native_cpp PRIVATE csm_feature csm_massdata)
    if(NOT WIN32)
      target_link_libraries(test_native_cpp PRIVATE m)
    endif()
    set_target_properties(test_native_cpp PROPERTIES
      CXX_STANDARD 17
      CXX_STANDARD_REQUIRED ON
      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME native_cpp COMMAND "$<TARGET_FILE:test_native_cpp>")
    set_tests_properties(native_cpp PROPERTIES LABELS native)
    add_test(NAME example_feature COMMAND "$<TARGET_FILE:test_csm_feature>")
    set_tests_properties(example_feature PROPERTIES LABELS native)
  endif()
endif()
