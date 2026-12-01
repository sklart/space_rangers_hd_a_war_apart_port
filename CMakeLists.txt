cmake_minimum_required(VERSION 3.20)
project(SpaceRangersPortChecks LANGUAGES CXX)

include(CTest)
if(NOT BUILD_TESTING)
    return()
endif()

option(SRHD_SANITIZERS "Run host checks with ASan and UBSan" OFF)
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

add_library(switch-user-storage STATIC port/switch/platform/user_root.cpp)
target_include_directories(switch-user-storage PUBLIC port/switch/platform)
target_compile_features(switch-user-storage PUBLIC cxx_std_20)

add_executable(switch-user-storage-test tests/unit/test_switch_user_storage.cpp)
target_link_libraries(switch-user-storage-test PRIVATE switch-user-storage)
add_executable(switch-quicksave-test
    tests/compatibility/test_quicksave_transaction.cpp
    port/switch/platform/quicksave_transaction.cpp)
target_link_libraries(switch-quicksave-test PRIVATE switch-user-storage ZLIB::ZLIB)
add_executable(switch-save-queue-test tests/compatibility/test_save_queue.cpp)
target_include_directories(switch-save-queue-test PRIVATE port/switch/platform)
target_compile_features(switch-save-queue-test PRIVATE cxx_std_20)
target_link_libraries(switch-save-queue-test PRIVATE Threads::Threads)
add_executable(switch-threading-test
    tests/compatibility/test_threading.cpp
    port/switch/platform/threading.cpp)
target_include_directories(switch-threading-test PRIVATE port/switch/platform)
target_compile_features(switch-threading-test PRIVATE cxx_std_20)
target_link_libraries(switch-threading-test PRIVATE Threads::Threads)

set(host_test_targets switch-user-storage-test switch-quicksave-test switch-save-queue-test switch-threading-test)
foreach(target IN LISTS host_test_targets)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
endforeach()

if(SRHD_SANITIZERS)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "The host sanitizer preset needs GCC or Clang on Linux")
    endif()
    foreach(target switch-user-storage ${host_test_targets})
        target_compile_options(${target} PRIVATE -O1 -g -fno-omit-frame-pointer
            -fsanitize=address,undefined -fno-sanitize-recover=all)
    endforeach()
    foreach(target IN LISTS host_test_targets)
        target_link_options(${target} PRIVATE -no-pie -fsanitize=address,undefined)
    endforeach()
endif()

add_test(NAME switch-user-storage COMMAND switch-user-storage-test "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
add_test(NAME switch-quicksave COMMAND switch-quicksave-test "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
add_test(NAME switch-save-queue COMMAND switch-save-queue-test)
add_test(NAME switch-threading COMMAND switch-threading-test)
set_tests_properties(switch-save-queue switch-threading PROPERTIES TIMEOUT 20)
add_test(NAME switch-data-migration
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/test_switch_data_migration.py")
add_test(NAME switch-build-input-selection
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/regression/test_switch_build_inputs.py")
add_test(NAME switch-renderer-profile-comparison
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/test_renderer_profile_report.py")
add_test(NAME switch-battle-log-comparison
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/test_switch_battle_report.py")
