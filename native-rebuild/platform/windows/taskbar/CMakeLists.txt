add_library(sillune-taskbar-windows STATIC
  taskbar_payload.cpp taskbar_frameworks.cpp taskbar_core_process.cpp taskbar_port.cpp taskbar_visibility.cpp taskbar_watch.cpp taskbar_runtime.cpp taskbar_desktop_recovery.cpp)
target_include_directories(sillune-taskbar-windows PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../../..")
target_compile_features(sillune-taskbar-windows PUBLIC cxx_std_17)
target_compile_definitions(sillune-taskbar-windows PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-taskbar-windows PUBLIC sillune-taskbar-core sillune-platform-windows PRIVATE user32 shell32 shlwapi bcrypt runtimeobject dwmapi)
if(COMMAND sillune_enable_native_warnings)
  sillune_enable_native_warnings(sillune-taskbar-windows)
endif()
