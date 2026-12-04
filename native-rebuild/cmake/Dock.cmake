add_library(sillune-dock-runtime STATIC
  platform/windows/dock/dock_sources.cpp
  platform/windows/dock/dock_desktop_layer.cpp
  platform/windows/dock/dock_window.cpp
  platform/windows/dock/launchpad_window.cpp)
target_include_directories(sillune-dock-runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-dock-runtime PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-dock-runtime PUBLIC sillune-core sillune-widget-ui sillune-widget-material sillune-organizer-view
  PRIVATE user32 gdi32 shell32 ole32 oleaut32 uuid dwmapi version comctl32 shcore)
sillune_enable_native_warnings(sillune-dock-runtime)
add_library(sillune-dock-session STATIC apps/shell/dock_session.cpp)
target_include_directories(sillune-dock-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-dock-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-dock-session PUBLIC sillune-dock-runtime sillune-platform-windows PRIVATE sillune-minimize-animation-runtime gdiplus shell32 ole32 uuid iphlpapi imm32)
sillune_enable_native_warnings(sillune-dock-session)

# Control center opened from the Dock's right end (native panel + system controls).
add_library(sillune-control-center STATIC
  platform/windows/control_center/control_center_window.cpp
  platform/windows/control_center/system_controls.cpp
  platform/windows/control_center/network_controls.cpp)
target_include_directories(sillune-control-center PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-control-center PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-control-center PRIVATE sillune-core sillune-window-surface sillune-widget-ui sillune-widget-material sillune-native-calendar
  sillune-platform-windows user32 ole32 oleaut32 shell32 dwmapi wlanapi dxva2 wbemuuid iphlpapi runtimeobject uuid)
sillune_enable_native_warnings(sillune-control-center)
target_link_libraries(sillune-dock-session PRIVATE sillune-control-center)
