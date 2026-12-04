add_library(sillune-dynamic-island STATIC
  core/dynamic_island/island_model.cpp
  apps/shell/dynamic_island_session.cpp
  apps/shell/island_notification_preferences.cpp
  apps/shell/island_tools_preferences.cpp
  apps/shell/island_reminder_scheduler.cpp
  platform/windows/dynamic_island/notification_receiver.cpp
  platform/windows/dynamic_island/notification_icon.cpp
  platform/windows/dynamic_island/notification_audio.cpp
  platform/windows/dynamic_island/island_window.cpp
  platform/windows/dynamic_island/island_tools_data.cpp
  platform/windows/dynamic_island/compact_widgets.cpp
  platform/windows/dynamic_island/island_preview.cpp
  platform/windows/dynamic_island/system_media_session.cpp
  platform/windows/dynamic_island/player_position.cpp)
target_sources(sillune-dynamic-island INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/dynamic_island/island_assets.rc")
target_include_directories(sillune-dynamic-island PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(sillune-dynamic-island PRIVATE ${CMAKE_BINARY_DIR})
add_dependencies(sillune-dynamic-island sillune-material-dll)
target_compile_definitions(sillune-dynamic-island PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-dynamic-island PUBLIC sillune-core sillune-platform-windows sillune-widget-ui sillune-widget-material sillune-native-calendar sillune-performance-runtime sillune-performance-view sillune-organizer-view PRIVATE user32 gdi32 gdiplus windowscodecs crypt32 runtimeobject shell32 dwmapi ole32 oleaut32 uiautomationcore d3d11 winmm)
sillune_enable_native_warnings(sillune-dynamic-island)
