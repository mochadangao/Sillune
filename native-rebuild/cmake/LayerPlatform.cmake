# Windows platform layer: windows, runtimes, rendering. No apps/ sources.
# Statements keep their original relative order; a library sits in the highest
# layer any of its sources belong to.

add_library(sillune-platform-windows STATIC
  platform/windows/win32_window_backend.cpp
  platform/windows/d3d11_glass_backend.cpp
  platform/windows/webview2_runtime.cpp
  platform/windows/mpv_process_controller.cpp
  platform/windows/diagnostics/runtime_log.cpp
  platform/windows/wallpaper/desktop_wallpaper_host.cpp
  platform/windows/wallpaper/media_server.cpp
  platform/windows/wallpaper/static_image.cpp
  platform/windows/wallpaper/system_wallpaper.cpp
  platform/windows/native_home_window.cpp
  platform/windows/local_settings_file_store.cpp
  platform/windows/folia_runtime_download.cpp
  platform/windows/todo/windows_local_time.cpp
)
target_include_directories(sillune-platform-windows PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-platform-windows PUBLIC cxx_std_17)
target_compile_definitions(sillune-platform-windows PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-platform-windows PRIVATE sillune-core sillune-widget-ui sillune-7z user32 gdi32 d3d11 dxgi dcomp uuid ws2_32 bcrypt dwmapi windowscodecs ole32 advapi32 dbghelp winhttp crypt32)
sillune_enable_native_warnings(sillune-platform-windows)

# mpv C plugin: reads protected wallpapers over a named pipe (sillune:// URLs).
# mpv fills its API function pointers when loading it; nothing links to mpv.
add_library(sillune-mpv-stream SHARED platform/windows/wallpaper/sillune_mpv_stream.cpp)
set_target_properties(sillune-mpv-stream PROPERTIES PREFIX "" OUTPUT_NAME "sillune-mpv-stream"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_include_directories(sillune-mpv-stream PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/vendor/mpv-include)
target_compile_definitions(sillune-mpv-stream PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_dependencies(sillune-platform-windows sillune-mpv-stream)

add_library(sillune-desktop-icons-windows STATIC
  platform/windows/desktop_icons/desktop_icons_port.cpp
  platform/windows/desktop_icons/desktop_icons_runtime.cpp
  platform/windows/desktop_icons/desktop_icons_guard.cpp
  platform/windows/desktop_icons/desktop_icons_recovery.cpp
)
target_include_directories(sillune-desktop-icons-windows PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-desktop-icons-windows PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-desktop-icons-windows PUBLIC sillune-core PRIVATE user32 shell32 oleacc oleaut32 ole32 uuid)
sillune_enable_native_warnings(sillune-desktop-icons-windows)

add_library(sillune-music-host-audio STATIC platform/windows/music_audio_engine.cpp platform/windows/music_http_stream.cpp platform/windows/music_http_flac_decoder.cpp)
target_include_directories(sillune-music-host-audio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-music-host-audio PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-music-host-audio PUBLIC sillune-core PRIVATE winmm mfplat mfreadwrite mfuuid ole32 winhttp)
sillune_enable_native_warnings(sillune-music-host-audio)

add_library(sillune-music-host-client STATIC platform/windows/music_host_client.cpp)
target_include_directories(sillune-music-host-client PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-music-host-client PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-music-host-client PUBLIC sillune-core PRIVATE advapi32)
sillune_enable_native_warnings(sillune-music-host-client)

add_library(sillune-music-local STATIC platform/windows/music_local_files.cpp platform/windows/music_local_lyrics.cpp)
target_include_directories(sillune-music-local PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-music-local PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-music-local PUBLIC sillune-core PRIVATE ole32 shell32 uuid)
sillune_enable_native_warnings(sillune-music-local)

add_library(sillune-installer-shutdown STATIC platform/windows/installer_shutdown.cpp
  platform/windows/desktop_icons/desktop_icons_recovery.cpp)
target_include_directories(sillune-installer-shutdown PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-installer-shutdown PUBLIC cxx_std_17)
target_compile_definitions(sillune-installer-shutdown PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-installer-shutdown PRIVATE user32)
sillune_enable_native_warnings(sillune-installer-shutdown)

add_library(sillune-weather-runtime STATIC
  platform/windows/weather/weather_backend.cpp
  platform/windows/weather/weather_worker.cpp
  platform/windows/weather/weather_http.cpp
  platform/windows/weather/weather_timezone.cpp
)
target_include_directories(sillune-weather-runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-weather-runtime PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-weather-runtime PUBLIC sillune-core PRIVATE winhttp runtimeobject)
sillune_enable_native_warnings(sillune-weather-runtime)

add_library(sillune-performance-runtime STATIC
  platform/windows/performance/performance_sampler.cpp
  platform/windows/performance/performance_monitor.cpp
)
target_include_directories(sillune-performance-runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-performance-runtime PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-performance-runtime PUBLIC sillune-core PRIVATE pdh iphlpapi)
sillune_enable_native_warnings(sillune-performance-runtime)

add_library(sillune-spectrum-runtime STATIC platform/windows/spectrum/spectrum_capture.cpp)
target_include_directories(sillune-spectrum-runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-spectrum-runtime PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-spectrum-runtime PUBLIC sillune-core PRIVATE ole32)
sillune_enable_native_warnings(sillune-spectrum-runtime)

add_library(sillune-window-surface STATIC platform/windows/rounded_window_surface.cpp)
target_include_directories(sillune-window-surface PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-window-surface PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-window-surface PRIVATE dwmapi comctl32 user32 gdi32)
sillune_enable_native_warnings(sillune-window-surface)

add_library(sillune-widget-ui STATIC
  platform/windows/widget_ui/widget_canvas.cpp
  platform/windows/widget_ui/icon_art.cpp
  platform/windows/widget_ui/direct_write_text.cpp
  platform/windows/widget_ui/direct_write_edit.cpp
  platform/windows/widget_ui/direct_write_tooltip.cpp
  platform/windows/widget_ui/ShellMenuThread.cpp
  platform/windows/widget_ui/SilluneWidgetMenu.cpp
  platform/windows/widget_ui/SilluneWidgetColorPicker.cpp
  platform/windows/widget_ui/SilluneWidgetPositionEditor.cpp
)
target_include_directories(sillune-widget-ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-widget-ui PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-widget-ui PRIVATE sillune-window-surface gdiplus dwmapi user32 gdi32 comctl32 uxtheme d2d1 dwrite windowscodecs ole32 uuid imm32 msimg32 shell32)
sillune_enable_native_warnings(sillune-widget-ui)

add_library(sillune-native-clock STATIC
  platform/windows/clock/clock_renderer.cpp
  platform/windows/clock/native_clock_window.cpp
  platform/windows/clock_runtime.cpp
)
target_include_directories(sillune-native-clock PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-native-clock PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-native-clock PUBLIC sillune-widget-material PRIVATE sillune-core sillune-widget-ui d2d1 dwrite windowscodecs ole32 gdiplus user32 gdi32 uuid shell32)
sillune_enable_native_warnings(sillune-native-clock)
find_program(SILLUNE_POWERSHELL NAMES pwsh powershell REQUIRED)
file(GLOB_RECURSE SILLUNE_MATERIAL_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/material/*")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/SilluneGlass.dll" "${CMAKE_BINARY_DIR}/SilluneGlass.NOTICE"
  BYPRODUCTS "${CMAKE_BINARY_DIR}/material-shader-bytecode.h"
  COMMAND "${SILLUNE_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass -File
    "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/material/build-material.ps1" -OutputDirectory "${CMAKE_BINARY_DIR}"
  DEPENDS ${SILLUNE_MATERIAL_SOURCES}
  VERBATIM)
add_custom_target(sillune-material-dll ALL DEPENDS "${CMAKE_BINARY_DIR}/SilluneGlass.dll" "${CMAKE_BINARY_DIR}/SilluneGlass.NOTICE")

add_library(sillune-widget-material STATIC platform/windows/material/widget_material_runtime.cpp)
target_include_directories(sillune-widget-material PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-widget-material PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
sillune_enable_native_warnings(sillune-widget-material)

add_library(sillune-widget-window STATIC platform/windows/widget_ui/native_widget_window.cpp)
target_include_directories(sillune-widget-window PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-widget-window PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-widget-window PUBLIC sillune-core sillune-widget-ui sillune-widget-material PRIVATE user32 gdi32 shell32 shcore)
sillune_enable_native_warnings(sillune-widget-window)

# The native settings panel a widget's "打开设置" opens instead of the WebView manager.
add_library(sillune-settings-panel STATIC platform/windows/settings_panel/settings_panel_window.cpp)
target_include_directories(sillune-settings-panel PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-settings-panel PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-settings-panel PUBLIC sillune-core PRIVATE sillune-widget-ui sillune-widget-material user32 gdi32 dwmapi comctl32 shell32)
sillune_enable_native_warnings(sillune-settings-panel)

add_library(sillune-music-desktop-controls STATIC platform/windows/music_desktop_controls.cpp)
target_include_directories(sillune-music-desktop-controls PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-music-desktop-controls PRIVATE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-music-desktop-controls PUBLIC sillune-widget-window
  PRIVATE sillune-music-library sillune-music-accounts runtimeobject shcore crypt32 windowscodecs ole32 uuid comctl32)
sillune_enable_native_warnings(sillune-music-desktop-controls)

add_library(sillune-performance-view STATIC platform/windows/performance/performance_view.cpp)

add_library(sillune-pomodoro-view STATIC platform/windows/pomodoro/pomodoro_view.cpp)
target_include_directories(sillune-pomodoro-view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-pomodoro-view PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-pomodoro-view PUBLIC sillune-widget-window sillune-core)
sillune_enable_native_warnings(sillune-pomodoro-view)

add_library(sillune-moments-player STATIC platform/windows/moments/moments_player.cpp)
target_include_directories(sillune-moments-player PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-moments-player PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
# Media Foundation itself is loaded at run time (see the source); only its
# interface identifiers are linked.
target_link_libraries(sillune-moments-player PUBLIC sillune-widget-window PRIVATE mfuuid windowscodecs ole32)
sillune_enable_native_warnings(sillune-moments-player)

add_library(sillune-countdown-view STATIC platform/windows/countdown/countdown_view.cpp)
target_include_directories(sillune-countdown-view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-countdown-view PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-countdown-view PUBLIC sillune-widget-window sillune-core)
sillune_enable_native_warnings(sillune-countdown-view)

add_library(sillune-spectrum-view STATIC platform/windows/spectrum/spectrum_view.cpp)
target_include_directories(sillune-spectrum-view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-spectrum-view PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-spectrum-view PUBLIC sillune-widget-ui sillune-core)
sillune_enable_native_warnings(sillune-spectrum-view)

add_library(sillune-weather-view STATIC platform/windows/weather/weather_view.cpp platform/windows/weather/weather_styles.cpp)
target_sources(sillune-weather-view INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/weather/weather_assets.rc")
target_include_directories(sillune-weather-view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-weather-view PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-weather-view PUBLIC sillune-widget-ui sillune-core)
sillune_enable_native_warnings(sillune-weather-view)

add_library(sillune-almanac-view STATIC platform/windows/almanac/almanac_view.cpp)
target_include_directories(sillune-almanac-view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-almanac-view PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-almanac-view PUBLIC sillune-widget-window)
sillune_enable_native_warnings(sillune-almanac-view)
target_include_directories(sillune-performance-view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sillune-performance-view PUBLIC sillune-widget-window sillune-performance-runtime)
sillune_enable_native_warnings(sillune-performance-view)

add_library(sillune-organizer-view STATIC platform/windows/organizer/organizer_view.cpp platform/windows/organizer/organizer_motion.cpp platform/windows/organizer/organizer_text.cpp platform/windows/organizer/organizer_icons.cpp platform/windows/organizer/organizer_icon_client.cpp platform/windows/organizer/organizer_drop_target.cpp platform/windows/organizer/shell_drag.cpp)
target_include_directories(sillune-organizer-view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-organizer-view PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-organizer-view PUBLIC sillune-widget-ui sillune-core PRIVATE sillune-platform-windows normaliz shell32 windowscodecs ole32 uuid)
sillune_enable_native_warnings(sillune-organizer-view)
add_dependencies(sillune-organizer-view SilluneIconHost)

add_library(sillune-native-calendar STATIC
  platform/windows/calendar/calendar_todo_editor.cpp
  platform/windows/calendar/calendar_todo_picker.cpp
  platform/windows/calendar/calendar_todo_draft.cpp
  platform/windows/calendar/calendar_todo_form_layout.cpp
  platform/windows/calendar/calendar_todo_ui.cpp
  platform/windows/calendar/native_calendar_todos.cpp
  platform/windows/calendar/calendar_todo_view.cpp
  platform/windows/calendar/calendar_layout.cpp
  platform/windows/calendar/calendar_snap.cpp
  platform/windows/calendar/calendar_renderer.cpp
  platform/windows/calendar/calendar_month_picker.cpp
  platform/windows/calendar/native_calendar_window.cpp
  platform/windows/calendar/todo_sheet_window.cpp
  platform/windows/calendar_runtime.cpp
)
target_include_directories(sillune-native-calendar PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(sillune-native-calendar SYSTEM PRIVATE "${SILLUNE_WEBVIEW2_PACKAGE}/build/native/include")
target_compile_definitions(sillune-native-calendar PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-native-calendar PUBLIC sillune-core PRIVATE sillune-widget-ui sillune-widget-material sillune-window-surface d2d1 dwrite windowscodecs ole32 gdiplus user32 gdi32 uuid comctl32 imm32 shcore dwmapi shell32)
sillune_enable_native_warnings(sillune-native-calendar)

# sillune-ui-assets regenerates this header after every UI edit. Without an
# explicit object dependency Ninja updates the header but keeps linking the
# previously compiled manifest, so packaged probes report the new UI files as
# damaged. Declaring the byproduct as an object input rebuilds it in the same
# invocation.
set_source_files_properties(platform/windows/ui_integrity.cpp PROPERTIES
  OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/generated/ui_integrity_manifest.h")
add_library(sillune-ui-integrity STATIC platform/windows/ui_integrity.cpp)
target_include_directories(sillune-ui-integrity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE "${CMAKE_BINARY_DIR}/generated")
target_compile_definitions(sillune-ui-integrity PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-ui-integrity PRIVATE bcrypt)
sillune_enable_native_warnings(sillune-ui-integrity)

add_library(sillune-page-window STATIC
  platform/windows/webview_page_window.cpp
  platform/windows/webview_process_memory.cpp
)
target_include_directories(sillune-page-window PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(sillune-page-window SYSTEM PRIVATE "${SILLUNE_WEBVIEW2_PACKAGE}/build/native/include")
target_compile_definitions(sillune-page-window PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_definitions(sillune-page-window PUBLIC _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-page-window PRIVATE sillune-core sillune-window-surface sillune-widget-ui sillune-ui-integrity sillune-platform-windows user32 gdi32 ole32 shell32 uuid dwmapi psapi shcore)
sillune_enable_native_warnings(sillune-page-window)

# Web wallpapers: one shared WebView2 environment, one desktop-layer host and
# controller per display. The loader DLL is deployed beside the shell by
# LayerApps.cmake; nothing else links WebView2.
add_library(sillune-web-wallpaper STATIC
  platform/windows/wallpaper/web_wallpaper_controller.cpp
  platform/windows/wallpaper/web_wallpaper_url.cpp
)
target_include_directories(sillune-web-wallpaper PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(sillune-web-wallpaper SYSTEM PRIVATE "${SILLUNE_WEBVIEW2_PACKAGE}/build/native/include")
target_compile_definitions(sillune-web-wallpaper PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-web-wallpaper PUBLIC sillune-core sillune-platform-windows PRIVATE user32 ole32 shell32 psapi)
sillune_enable_native_warnings(sillune-web-wallpaper)

add_library(sillune-native-reminder STATIC
  platform/windows/reminder/reminder_attention.cpp
  platform/windows/reminder/reminder_presenter.cpp
  platform/windows/reminder/local_reminder_runtime.cpp
)
target_include_directories(sillune-native-reminder PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-native-reminder PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-native-reminder PUBLIC sillune-core PRIVATE sillune-widget-ui gdiplus user32 gdi32 shell32)
sillune_enable_native_warnings(sillune-native-reminder)

add_subdirectory(platform/windows/taskbar)

# Whole-song decode for the 音符律动 melody analysis; runs in the shell, apart
# from the playback host.
add_library(sillune-music-score-source STATIC platform/windows/music_score_source.cpp platform/windows/music_http_stream.cpp platform/windows/music_http_flac_decoder.cpp)
target_include_directories(sillune-music-score-source PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-music-score-source PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-music-score-source PUBLIC sillune-core PRIVATE mfplat mfreadwrite mfuuid ole32 winhttp)
sillune_enable_native_warnings(sillune-music-score-source)
