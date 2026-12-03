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
add_executable(switch-save-replacement-test tests/compatibility/test_save_replace.cpp)
target_include_directories(switch-save-replacement-test PRIVATE port/switch/platform)
target_compile_features(switch-save-replacement-test PRIVATE cxx_std_20)
add_executable(matrixgame-text-buffer-test
    tests/test_matrixgame_text_buffer.cpp
    port/matrixgame/native-engine/native_text.cpp)
target_include_directories(matrixgame-text-buffer-test PRIVATE port/matrixgame/native-engine)
target_compile_features(matrixgame-text-buffer-test PRIVATE cxx_std_20)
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
add_executable(switch-hid-history-test tests/unit/test_hid_history.cpp)
target_include_directories(switch-hid-history-test PRIVATE port/switch/platform)
target_compile_features(switch-hid-history-test PRIVATE cxx_std_20)
add_executable(switch-diagnostics-test tests/unit/test_diagnostics.cpp)
target_include_directories(switch-diagnostics-test PRIVATE port/switch/platform)
target_compile_features(switch-diagnostics-test PRIVATE cxx_std_20)
add_executable(switch-galaxy-generation-state-test tests/test_galaxy_generation_state.cpp)
add_executable(switch-galaxy-generation-progress-test tests/test_galaxy_generation_progress.cpp)
foreach(target switch-galaxy-generation-state-test switch-galaxy-generation-progress-test)
    target_include_directories(${target} PRIVATE port/switch/platform)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE SRHD_RANGERS_DISABLE_LEGACY_PROFILING=1)
    target_link_libraries(${target} PRIVATE Threads::Threads)
endforeach()
add_library(rangers-input-test-support STATIC port/switch/platform/input_platform.cpp)
target_include_directories(rangers-input-test-support PUBLIC port/switch/platform)
target_compile_features(rangers-input-test-support PUBLIC cxx_std_20)
add_executable(switch-campaign-touch-test tests/test_e2e59_map_swipe.cpp)
target_link_libraries(switch-campaign-touch-test PRIVATE rangers-input-test-support)
add_executable(switch-campaign-actions-test tests/test_e2e515_controller_actions.cpp)
target_link_libraries(switch-campaign-actions-test PRIVATE rangers-input-test-support)
add_executable(switch-arcade-steering-test tests/test_arcade_steering.cpp)
target_link_libraries(switch-arcade-steering-test PRIVATE rangers-input-test-support)
add_executable(switch-pointer-payload-test tests/test_pointer_payload.cpp)
target_include_directories(switch-pointer-payload-test PRIVATE port/switch/platform)
target_compile_features(switch-pointer-payload-test PRIVATE cxx_std_20)
target_link_libraries(switch-pointer-payload-test PRIVATE Threads::Threads)
add_executable(switch-config-bootstrap-test tests/test_config_bootstrap.cpp)
target_include_directories(switch-config-bootstrap-test PRIVATE port/switch/platform)
target_compile_features(switch-config-bootstrap-test PRIVATE cxx_std_20)

add_library(matrixgame-input-test-support STATIC port/matrixgame/native-engine/native_input.cpp)
target_include_directories(matrixgame-input-test-support PUBLIC port/matrixgame/native-engine)
target_compile_features(matrixgame-input-test-support PUBLIC cxx_std_20)
add_executable(switch-battle-touch-test tests/test_matrixgame_touch_gesture.cpp)
target_link_libraries(switch-battle-touch-test PRIVATE matrixgame-input-test-support)
add_executable(switch-battle-input-owner-test
    tests/test_matrixgame_native_input_owner.cpp
    port/matrixgame/native-engine/applet_window_lifecycle.cpp)
target_link_libraries(switch-battle-input-owner-test PRIVATE matrixgame-input-test-support)
add_executable(switch-battle-key-repeat-test tests/test_matrixgame_pad_repeat.cpp)
target_link_libraries(switch-battle-key-repeat-test PRIVATE matrixgame-input-test-support)
add_executable(switch-stick-response-test tests/test_matrixgame_native_stick_policy.cpp)
target_compile_features(switch-stick-response-test PRIVATE cxx_std_20)
add_executable(switch-audio-mixer-test tests/test_audio_mixer.cpp)
add_executable(switch-audio-stream-test tests/test_audio_stream_buffer.cpp)
add_executable(switch-vorbis-read-test tests/test_vorbis_read.cpp)
add_executable(switch-wav-test tests/test_wav_pcm.cpp)
foreach(target switch-audio-mixer-test switch-audio-stream-test switch-vorbis-read-test switch-wav-test)
    target_include_directories(${target} PRIVATE port/switch/platform)
    target_compile_features(${target} PRIVATE cxx_std_20)
endforeach()

set(host_test_targets switch-user-storage-test switch-quicksave-test switch-save-replacement-test
    matrixgame-text-buffer-test switch-save-queue-test
    switch-threading-test switch-hid-history-test switch-diagnostics-test switch-campaign-touch-test switch-campaign-actions-test
    switch-galaxy-generation-state-test switch-galaxy-generation-progress-test
    switch-arcade-steering-test switch-pointer-payload-test switch-config-bootstrap-test
    switch-battle-touch-test switch-battle-input-owner-test switch-battle-key-repeat-test switch-stick-response-test
    switch-audio-mixer-test switch-audio-stream-test switch-vorbis-read-test switch-wav-test)
foreach(target IN LISTS host_test_targets)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
endforeach()

if(SRHD_SANITIZERS)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "The host sanitizer preset needs GCC or Clang on Linux")
    endif()
    foreach(target switch-user-storage rangers-input-test-support matrixgame-input-test-support ${host_test_targets})
        target_compile_options(${target} PRIVATE -O1 -g -fno-omit-frame-pointer
            -fsanitize=address,undefined -fno-sanitize-recover=all)
    endforeach()
    foreach(target IN LISTS host_test_targets)
        target_link_options(${target} PRIVATE -no-pie -fsanitize=address,undefined)
    endforeach()
endif()

add_test(NAME switch-user-storage COMMAND switch-user-storage-test "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
add_test(NAME switch-quicksave COMMAND switch-quicksave-test "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
add_test(NAME switch-save-replacement COMMAND switch-save-replacement-test
    "${CMAKE_CURRENT_BINARY_DIR}/fixtures/save-replacement")
add_test(NAME matrixgame-text-buffer COMMAND matrixgame-text-buffer-test)
add_test(NAME switch-save-queue COMMAND switch-save-queue-test)
add_test(NAME switch-threading COMMAND switch-threading-test)
add_test(NAME switch-hid-history COMMAND switch-hid-history-test)
add_test(NAME switch-diagnostics COMMAND switch-diagnostics-test)
add_test(NAME switch-galaxy-generation-state COMMAND switch-galaxy-generation-state-test)
add_test(NAME switch-galaxy-generation-progress COMMAND switch-galaxy-generation-progress-test)
add_test(NAME switch-campaign-touch COMMAND switch-campaign-touch-test)
add_test(NAME switch-campaign-actions COMMAND switch-campaign-actions-test)
add_test(NAME switch-arcade-steering COMMAND switch-arcade-steering-test)
add_test(NAME switch-pointer-payload COMMAND switch-pointer-payload-test)
add_test(NAME switch-config-bootstrap COMMAND switch-config-bootstrap-test)
add_test(NAME switch-battle-touch COMMAND switch-battle-touch-test)
add_test(NAME switch-battle-input-owner COMMAND switch-battle-input-owner-test)
add_test(NAME switch-battle-key-repeat COMMAND switch-battle-key-repeat-test)
add_test(NAME switch-stick-response COMMAND switch-stick-response-test)
add_test(NAME switch-audio-mixer COMMAND switch-audio-mixer-test)
add_test(NAME switch-audio-stream COMMAND switch-audio-stream-test)
add_test(NAME switch-vorbis-read COMMAND switch-vorbis-read-test)
add_test(NAME switch-wav COMMAND switch-wav-test)
set_tests_properties(switch-save-queue switch-threading PROPERTIES TIMEOUT 20)
add_test(NAME switch-data-migration
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/test_switch_data_migration.py")
add_test(NAME switch-build-input-selection
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/regression/test_switch_build_inputs.py")
add_test(NAME switch-renderer-profile-comparison
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/test_renderer_profile_report.py")
add_test(NAME switch-battle-log-comparison
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/test_switch_battle_report.py")
