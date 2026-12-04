cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(SilluneMinimizeAnimation LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  include(CTest)
  set(SILLUNE_MINIMIZE_STANDALONE ON)
endif()
get_filename_component(SILLUNE_MINIMIZE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)

add_library(sillune-minimize-animation-core STATIC
  "${SILLUNE_MINIMIZE_ROOT}/core/minimize_animation/minimize_animation.cpp"
  "${SILLUNE_MINIMIZE_ROOT}/core/minimize_animation/minimize_animation_store.cpp")
target_include_directories(sillune-minimize-animation-core PUBLIC "${SILLUNE_MINIMIZE_ROOT}")
target_compile_features(sillune-minimize-animation-core PUBLIC cxx_std_17)

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(SILLUNE_MINIMIZE_BITS 64)
else()
  set(SILLUNE_MINIMIZE_BITS 32)
endif()
add_library(SilluneMinimizeHook SHARED minimize_animation_hook.cpp minimize_animation_hook.def)
set_target_properties(SilluneMinimizeHook PROPERTIES PREFIX "" OUTPUT_NAME "SilluneMinimizeHook${SILLUNE_MINIMIZE_BITS}"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_link_libraries(SilluneMinimizeHook PRIVATE sillune-minimize-animation-core user32 gdi32 dwmapi d2d1 shell32 advapi32 ole32 oleaut32 uuid)
add_executable(SilluneMinimizeHost WIN32 minimize_animation_host.cpp dock_genie_renderer.cpp)
set_target_properties(SilluneMinimizeHost PROPERTIES OUTPUT_NAME "SilluneMinimizeHost${SILLUNE_MINIMIZE_BITS}"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_link_libraries(SilluneMinimizeHost PRIVATE sillune-minimize-animation-core user32 d3d11 dxgi dcomp d3dcompiler dwmapi)
add_dependencies(SilluneMinimizeHost SilluneMinimizeHook)
add_library(sillune-minimize-animation-runtime STATIC minimize_animation_runtime.cpp)
target_link_libraries(sillune-minimize-animation-runtime PUBLIC sillune-minimize-animation-core PRIVATE user32)
add_library(sillune-minimize-animation-session STATIC
  "${SILLUNE_MINIMIZE_ROOT}/apps/shell/minimize_animation_session.cpp")
target_link_libraries(sillune-minimize-animation-session PUBLIC sillune-minimize-animation-runtime)
target_include_directories(sillune-minimize-animation-session PUBLIC "${SILLUNE_MINIMIZE_ROOT}")
target_compile_definitions(sillune-minimize-animation-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(SILLUNE_MINIMIZE_STANDALONE)
  target_sources(sillune-minimize-animation-session PRIVATE "${SILLUNE_MINIMIZE_ROOT}/platform/windows/local_settings_file_store.cpp")
  target_link_libraries(sillune-minimize-animation-session PRIVATE shell32 ole32)
else()
  target_link_libraries(sillune-minimize-animation-session PUBLIC sillune-platform-windows)
endif()
foreach(target SilluneMinimizeHook SilluneMinimizeHost sillune-minimize-animation-runtime)
  target_include_directories(${target} PUBLIC "${SILLUNE_MINIMIZE_ROOT}")
  target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    WINVER=0x0A00 _WIN32_WINNT=0x0A00)
endforeach()
if(MINGW)
  target_link_options(SilluneMinimizeHook PRIVATE -static-libgcc -static-libstdc++ -static)
  target_link_options(SilluneMinimizeHost PRIVATE -static -municode)
endif()
if(MSVC)
  foreach(target sillune-minimize-animation-core SilluneMinimizeHook SilluneMinimizeHost sillune-minimize-animation-runtime sillune-minimize-animation-session)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(${target} PRIVATE /utf-8)
  endforeach()
endif()

if(NOT SILLUNE_MINIMIZE_STANDALONE)
  # The main project compiles its native architecture normally. Build only the
  # companion architecture here, so no two build systems write the native DLL.
  if(SILLUNE_MINIMIZE_BITS EQUAL 64)
    set(SILLUNE_MINIMIZE_COMPANION 32)
  else()
    set(SILLUNE_MINIMIZE_COMPANION 64)
  endif()
  find_program(SILLUNE_MINIMIZE_POWERSHELL NAMES pwsh powershell REQUIRED)
  set(SILLUNE_MINIMIZE_COMPANION_HOST "${CMAKE_BINARY_DIR}/SilluneMinimizeHost${SILLUNE_MINIMIZE_COMPANION}.exe")
  set(SILLUNE_MINIMIZE_COMPANION_HOOK "${CMAKE_BINARY_DIR}/SilluneMinimizeHook${SILLUNE_MINIMIZE_COMPANION}.dll")
  set(SILLUNE_MINIMIZE_NOTICE "${CMAKE_BINARY_DIR}/SilluneMinimize.NOTICE.md")
  set(SILLUNE_MINIMIZE_SOURCES "${CMAKE_BINARY_DIR}/SilluneMinimize.SOURCES.md")
  add_custom_command(
    OUTPUT "${SILLUNE_MINIMIZE_COMPANION_HOST}" "${SILLUNE_MINIMIZE_COMPANION_HOOK}"
           "${SILLUNE_MINIMIZE_NOTICE}" "${SILLUNE_MINIMIZE_SOURCES}"
    COMMAND "${SILLUNE_MINIMIZE_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass -File
      "${CMAKE_CURRENT_SOURCE_DIR}/build-minimize-hosts.ps1"
      -OutputDirectory "${CMAKE_BINARY_DIR}" -Architecture "${SILLUNE_MINIMIZE_COMPANION}"
    DEPENDS build-minimize-hosts.ps1 CMakeLists.txt
      minimize_animation_hook.cpp minimize_animation_hook.def minimize_animation_host.cpp
      minimize_animation_ipc.h dock_genie_renderer.cpp dock_genie_renderer.h dock_genie_packet.h
      "${SILLUNE_MINIMIZE_ROOT}/platform/windows/sillune_window_ids.h"
      "${SILLUNE_MINIMIZE_ROOT}/platform/windows/dock/dock_animation_targets.h"
      "${SILLUNE_MINIMIZE_ROOT}/platform/windows/dock/dock_slots.h" NOTICE.md SOURCES.md
      "${SILLUNE_MINIMIZE_ROOT}/core/minimize_animation/minimize_animation.h"
      "${SILLUNE_MINIMIZE_ROOT}/core/minimize_animation/minimize_animation.cpp"
      "${SILLUNE_MINIMIZE_ROOT}/core/minimize_animation/minimize_animation_store.h"
      "${SILLUNE_MINIMIZE_ROOT}/core/minimize_animation/minimize_animation_store.cpp"
      "${SILLUNE_MINIMIZE_ROOT}/core/settings/fixed_json_reader.h"
      "${SILLUNE_MINIMIZE_ROOT}/core/settings/file_store.h"
    VERBATIM)
  add_custom_target(sillune-minimize-animation-payload ALL
    DEPENDS SilluneMinimizeHost "${SILLUNE_MINIMIZE_COMPANION_HOST}" "${SILLUNE_MINIMIZE_COMPANION_HOOK}"
            "${SILLUNE_MINIMIZE_NOTICE}" "${SILLUNE_MINIMIZE_SOURCES}")
  add_dependencies(sillune-minimize-animation-session sillune-minimize-animation-payload)
endif()

if(SILLUNE_MINIMIZE_STANDALONE AND BUILD_TESTING)
  add_executable(sillune-minimize-animation-test "${SILLUNE_MINIMIZE_ROOT}/tests/unit/minimize_animation_test.cpp")
  target_link_libraries(sillune-minimize-animation-test PRIVATE sillune-minimize-animation-core)
  add_executable(sillune-minimize-animation-runtime-test
    "${SILLUNE_MINIMIZE_ROOT}/tests/unit/minimize_animation_runtime_test.cpp")
  target_link_libraries(sillune-minimize-animation-runtime-test PRIVATE sillune-minimize-animation-runtime dwmapi)
  target_compile_definitions(sillune-minimize-animation-runtime-test PRIVATE UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00)
  add_dependencies(sillune-minimize-animation-runtime-test SilluneMinimizeHost)
  add_executable(sillune-minimize-animation-session-test "${SILLUNE_MINIMIZE_ROOT}/tests/unit/minimize_animation_session_test.cpp")
  target_link_libraries(sillune-minimize-animation-session-test PRIVATE sillune-minimize-animation-session)
  target_compile_definitions(sillune-minimize-animation-session-test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  add_dependencies(sillune-minimize-animation-session-test SilluneMinimizeHost)
  if(MINGW)
    target_link_options(sillune-minimize-animation-test PRIVATE -static)
    target_link_options(sillune-minimize-animation-runtime-test PRIVATE -static -municode)
    target_link_options(sillune-minimize-animation-session-test PRIVATE -static)
  endif()
  if(MSVC)
    foreach(target sillune-minimize-animation-test sillune-minimize-animation-runtime-test sillune-minimize-animation-session-test)
      set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
      target_compile_options(${target} PRIVATE /utf-8)
    endforeach()
  endif()
  add_test(NAME sillune-minimize-animation-test COMMAND sillune-minimize-animation-test)
  add_test(NAME sillune-minimize-animation-runtime-test COMMAND sillune-minimize-animation-runtime-test)
  add_test(NAME sillune-minimize-animation-session-test COMMAND sillune-minimize-animation-session-test)
add_test(NAME sillune-dock-genie-test COMMAND sillune-minimize-animation-runtime-test --dock)
set_tests_properties(sillune-dock-genie-test PROPERTIES RUN_SERIAL TRUE TIMEOUT 40)
  set_tests_properties(sillune-minimize-animation-runtime-test PROPERTIES TIMEOUT 70 RUN_SERIAL TRUE)
  set_tests_properties(sillune-minimize-animation-session-test PROPERTIES TIMEOUT 40 RUN_SERIAL TRUE)
endif()
