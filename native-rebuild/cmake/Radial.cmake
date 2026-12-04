add_library(sillune-screenshot STATIC
  platform/windows/screenshot/screenshot_image.cpp
  platform/windows/screenshot/screenshot_render.cpp
  platform/windows/screenshot/screenshot_editor.cpp)
target_include_directories(sillune-screenshot PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-screenshot PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-screenshot PUBLIC user32 gdi32 gdiplus comdlg32 comctl32 ole32 dwmapi PRIVATE sillune-widget-ui)
sillune_enable_native_warnings(sillune-screenshot)
add_library(sillune-radial-runtime STATIC
  platform/windows/radial/radial_shortcut.cpp
  platform/windows/radial/radial_window.cpp)
target_include_directories(sillune-radial-runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-radial-runtime PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-radial-runtime PUBLIC sillune-core sillune-widget-ui sillune-widget-material PRIVATE user32 gdi32 gdiplus)
sillune_enable_native_warnings(sillune-radial-runtime)
add_library(sillune-radial-session STATIC apps/shell/radial_session.cpp)
target_include_directories(sillune-radial-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-radial-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-radial-session PUBLIC sillune-radial-runtime sillune-platform-windows sillune-screenshot)
sillune_enable_native_warnings(sillune-radial-session)
