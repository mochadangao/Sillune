# Sessions and feature modules that wire core and platform together (apps/shell).
# Statements keep their original relative order; a library sits in the highest
# layer any of its sources belong to.

add_library(sillune-music-preferences STATIC
  core/music/music_preferences.cpp
  core/music/music_preferences_store.cpp
  core/ui/music_preferences_protocol.cpp
  apps/shell/music_preferences_session.cpp
)
target_include_directories(sillune-music-preferences PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-music-preferences PUBLIC cxx_std_17)
sillune_enable_native_warnings(sillune-music-preferences)

add_library(sillune-desktop-icons-session STATIC apps/shell/desktop_icons_session.cpp)
target_include_directories(sillune-desktop-icons-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-desktop-icons-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-desktop-icons-session PUBLIC sillune-desktop-icons-windows sillune-platform-windows)
sillune_enable_native_warnings(sillune-desktop-icons-session)

add_library(sillune-music-host-runtime STATIC apps/music-host/music_host_runtime.cpp)
target_include_directories(sillune-music-host-runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-music-host-runtime PUBLIC cxx_std_17)
target_link_libraries(sillune-music-host-runtime PUBLIC sillune-core)
sillune_enable_native_warnings(sillune-music-host-runtime)

add_library(sillune-music-library STATIC
  apps/shell/music_library_session.cpp
  apps/shell/music_library_worker.cpp
  platform/windows/music_metadata.cpp
)
target_include_directories(sillune-music-library PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-music-library PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-music-library PUBLIC sillune-music-local PRIVATE sillune-platform-windows ole32 shell32 windowscodecs uuid)
sillune_enable_native_warnings(sillune-music-library)

# Decoder for the first-use music-runtime 7z archive. The LZMA SDK is
# public-domain C and is deliberately built without the project's /W4 /WX
# flags: it is unmodified upstream code.
add_library(sillune-7z STATIC
  vendor/7z/7zAlloc.c
  vendor/7z/7zArcIn.c
  vendor/7z/7zBuf.c
  vendor/7z/7zCrc.c
  vendor/7z/7zCrcOpt.c
  vendor/7z/7zDec.c
  vendor/7z/7zStream.c
  vendor/7z/Bcj2.c
  vendor/7z/Bra.c
  vendor/7z/Bra86.c
  vendor/7z/BraIA64.c
  vendor/7z/CpuArch.c
  vendor/7z/Delta.c
  vendor/7z/Lzma2Dec.c
  vendor/7z/LzmaDec.c
)
target_include_directories(sillune-7z PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/vendor/7z)
target_compile_definitions(sillune-7z PRIVATE _CRT_SECURE_NO_WARNINGS)
set_target_properties(sillune-7z PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)

add_library(sillune-music-accounts STATIC
  apps/shell/music_provider_account_session.cpp
  platform/windows/folia_music_runtime.cpp
  platform/windows/music_provider_http.cpp
  platform/windows/music_login_diagnosis.cpp
  platform/windows/music_provider_crypto.cpp
  platform/windows/music_provider_credentials.cpp
  platform/windows/music_providers/netease_account.cpp
  platform/windows/music_providers/netease_playback.cpp
  platform/windows/music_providers/qq_account.cpp
  platform/windows/music_providers/kugou_account.cpp
)
target_include_directories(sillune-music-accounts PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-music-accounts PUBLIC cxx_std_17)
target_compile_definitions(sillune-music-accounts PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-music-accounts PRIVATE winhttp bcrypt crypt32 ws2_32 shell32 sillune-music-host-client sillune-7z sillune-platform-windows)
sillune_enable_native_warnings(sillune-music-accounts)

add_library(sillune-music-online STATIC
  platform/windows/music_online_provider.cpp
  apps/shell/music_online_session.cpp
  apps/shell/external_lyrics.cpp
)
target_include_directories(sillune-music-online PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-music-online PUBLIC cxx_std_17)
target_compile_definitions(sillune-music-online PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-music-online PUBLIC sillune-music-accounts sillune-core)
sillune_enable_native_warnings(sillune-music-online)

add_library(sillune-music-desktop-session STATIC apps/shell/music_desktop_session.cpp)
target_include_directories(sillune-music-desktop-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-music-desktop-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-music-desktop-session PUBLIC sillune-music-desktop-controls sillune-platform-windows)
sillune_enable_native_warnings(sillune-music-desktop-session)

add_library(sillune-performance-session STATIC apps/shell/performance_session.cpp)

add_library(sillune-pomodoro-session STATIC apps/shell/pomodoro_session.cpp)
target_include_directories(sillune-pomodoro-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-pomodoro-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-pomodoro-session PUBLIC sillune-pomodoro-view sillune-platform-windows)
sillune_enable_native_warnings(sillune-pomodoro-session)

add_library(sillune-moments-session STATIC apps/shell/moments_session.cpp)
target_include_directories(sillune-moments-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-moments-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-moments-session PUBLIC sillune-moments-player sillune-platform-windows PRIVATE shell32 ole32)
sillune_enable_native_warnings(sillune-moments-session)

add_library(sillune-countdown-session STATIC apps/shell/countdown_session.cpp)
target_include_directories(sillune-countdown-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-countdown-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-countdown-session PUBLIC sillune-countdown-view sillune-platform-windows)
sillune_enable_native_warnings(sillune-countdown-session)

add_library(sillune-weather-session STATIC apps/shell/weather_session.cpp platform/windows/weather/weather_tooltip.cpp)

add_library(sillune-organizer-session STATIC apps/shell/organizer_session.cpp platform/windows/organizer/desktop_organizer_source.cpp)
target_include_directories(sillune-organizer-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-organizer-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-organizer-session PUBLIC sillune-organizer-view sillune-widget-window sillune-platform-windows PRIVATE shell32 ole32 uuid)
sillune_enable_native_warnings(sillune-organizer-session)
target_include_directories(sillune-weather-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-weather-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-weather-session PUBLIC sillune-weather-view sillune-weather-runtime sillune-widget-window sillune-platform-windows PRIVATE comctl32 shell32 advapi32)
sillune_enable_native_warnings(sillune-weather-session)

add_library(sillune-notes-session STATIC apps/shell/notes_session.cpp platform/windows/notes/notes_widget_view.cpp
  platform/windows/notes/notes_page_window.cpp)
target_include_directories(sillune-notes-session SYSTEM PRIVATE "${SILLUNE_WEBVIEW2_PACKAGE}/build/native/include")
target_include_directories(sillune-notes-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-notes-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-notes-session PUBLIC sillune-widget-window sillune-platform-windows PRIVATE sillune-widget-material sillune-window-surface dwmapi shell32 ole32)
sillune_enable_native_warnings(sillune-notes-session)

add_library(sillune-spectrum-session STATIC apps/shell/spectrum_session.cpp)
target_include_directories(sillune-spectrum-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-spectrum-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-spectrum-session PUBLIC sillune-spectrum-view sillune-spectrum-runtime sillune-widget-window sillune-platform-windows PRIVATE gdiplus)
sillune_enable_native_warnings(sillune-spectrum-session)

add_library(sillune-almanac-session STATIC apps/shell/almanac_session.cpp)
target_include_directories(sillune-almanac-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-almanac-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-almanac-session PUBLIC sillune-almanac-view sillune-platform-windows)
sillune_enable_native_warnings(sillune-almanac-session)
target_include_directories(sillune-performance-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-performance-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-performance-session PUBLIC sillune-performance-view sillune-platform-windows)
sillune_enable_native_warnings(sillune-performance-session)

add_library(sillune-calendar-session STATIC apps/shell/calendar_session.cpp apps/shell/todo_session.cpp apps/shell/todo_board.cpp)
target_include_directories(sillune-calendar-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-calendar-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-calendar-session PUBLIC sillune-native-calendar sillune-platform-windows PRIVATE sillune-widget-ui)
sillune_enable_native_warnings(sillune-calendar-session)

add_library(sillune-taskbar-session STATIC apps/shell/taskbar_session.cpp)
target_include_directories(sillune-taskbar-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-taskbar-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-taskbar-session PUBLIC sillune-taskbar-windows)
sillune_enable_native_warnings(sillune-taskbar-session)

add_subdirectory(platform/windows/minimize_animation)

include(cmake/ApplicationSettings.cmake)

include(cmake/UpdateNotification.cmake)

include(cmake/Radial.cmake)

include(cmake/Dock.cmake)

include(cmake/DynamicIsland.cmake)

add_library(sillune-material-permission-session STATIC apps/shell/material_capture_permission_session.cpp)
target_include_directories(sillune-material-permission-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-material-permission-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-material-permission-session PRIVATE sillune-platform-windows runtimeobject user32)
sillune_enable_native_warnings(sillune-material-permission-session)

add_library(sillune-today-todo-session STATIC apps/shell/today_todo_session.cpp platform/windows/today_todo/today_todo_view.cpp)
target_include_directories(sillune-today-todo-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-today-todo-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-today-todo-session PUBLIC sillune-native-calendar sillune-widget-window sillune-platform-windows)
sillune_enable_native_warnings(sillune-today-todo-session)

# What the organizer's native settings panel shows and which page commands its rows stand for.
add_library(sillune-organizer-settings-panel STATIC apps/shell/organizer_settings_panel.cpp)
target_include_directories(sillune-organizer-settings-panel PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sillune-organizer-settings-panel PUBLIC sillune-core)
sillune_enable_native_warnings(sillune-organizer-settings-panel)

# What every widget's native settings panel shows; the organizer's rows are reused.
add_library(sillune-widget-settings-panel STATIC apps/shell/widget_settings_panel.cpp)
target_include_directories(sillune-widget-settings-panel PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sillune-widget-settings-panel PUBLIC sillune-core sillune-organizer-settings-panel)
sillune_enable_native_warnings(sillune-widget-settings-panel)

add_library(sillune-desktop-application STATIC apps/shell/desktop_application.cpp apps/shell/glass_settings_session.cpp apps/shell/diagnostic_operations.cpp apps/shell/island_adapter.cpp apps/shell/music_session.cpp apps/shell/music_background_session.cpp platform/windows/application_tray.cpp
  platform/windows/tray_panel.cpp platform/windows/shell_activation.cpp platform/windows/restart_watcher.cpp platform/windows/music_system_fonts.cpp apps/shell/music_font_asset_session.cpp)

add_library(sillune-desktop-service-lifecycle STATIC apps/shell/desktop_service_lifecycle.cpp)
target_include_directories(sillune-desktop-service-lifecycle PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-desktop-service-lifecycle PUBLIC cxx_std_17)
sillune_enable_native_warnings(sillune-desktop-service-lifecycle)

add_library(sillune-music-library-coordinator STATIC apps/shell/music_library_coordinator.cpp)
target_include_directories(sillune-music-library-coordinator PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(sillune-music-library-coordinator PUBLIC cxx_std_17)
sillune_enable_native_warnings(sillune-music-library-coordinator)

add_library(sillune-wallpaper-diagnostics STATIC
  apps/shell/wallpaper_resource_monitor.cpp apps/shell/wallpaper_resource_history.cpp
  platform/windows/wallpaper_resource_sampler.cpp)
target_include_directories(sillune-wallpaper-diagnostics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-wallpaper-diagnostics PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-wallpaper-diagnostics PRIVATE pdh psapi)
sillune_enable_native_warnings(sillune-wallpaper-diagnostics)

add_library(sillune-diagnostic-report STATIC
  apps/shell/diagnostic_report.cpp apps/shell/self_check.cpp apps/shell/resource_snapshot.cpp)
target_include_directories(sillune-diagnostic-report PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-diagnostic-report PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-diagnostic-report PRIVATE sillune-taskbar-windows sillune-platform-windows sillune-wallpaper-diagnostics
  psapi dxgi d3d11 bcrypt shcore wevtapi version shell32 ole32)
sillune_enable_native_warnings(sillune-diagnostic-report)

add_library(sillune-diagnostic-job-session STATIC apps/shell/diagnostic_job_session.cpp)
target_include_directories(sillune-diagnostic-job-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-diagnostic-job-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-diagnostic-job-session PRIVATE sillune-diagnostic-report user32)
sillune_enable_native_warnings(sillune-diagnostic-job-session)

add_library(sillune-island-media-adapter STATIC apps/shell/island_media_adapter.cpp)
target_include_directories(sillune-island-media-adapter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-island-media-adapter PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_features(sillune-island-media-adapter PUBLIC cxx_std_17)
sillune_enable_native_warnings(sillune-island-media-adapter)

add_library(sillune-wallpaper-session STATIC apps/shell/wallpaper_session.cpp platform/windows/wallpaper/download.cpp platform/windows/wallpaper/asset_proxy.cpp)
target_include_directories(sillune-wallpaper-session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-wallpaper-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-wallpaper-session PUBLIC sillune-platform-windows sillune-wallpaper-diagnostics sillune-web-wallpaper PRIVATE ole32 shell32 wtsapi32 dwmapi winhttp bcrypt crypt32 ws2_32)
sillune_enable_native_warnings(sillune-wallpaper-session)
target_include_directories(sillune-desktop-application PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sillune-desktop-application PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-desktop-application PUBLIC sillune-calendar-session sillune-today-todo-session sillune-performance-session sillune-pomodoro-session sillune-countdown-session sillune-moments-session sillune-spectrum-session sillune-almanac-session sillune-weather-session sillune-organizer-session sillune-desktop-icons-session sillune-taskbar-session sillune-minimize-animation-session sillune-wallpaper-session sillune-native-clock sillune-page-window sillune-native-reminder sillune-application-settings-session sillune-update-notification-session sillune-music-host-client sillune-music-local sillune-music-preferences sillune-music-accounts sillune-music-score-source sillune-settings-panel sillune-organizer-settings-panel sillune-widget-settings-panel PRIVATE shell32 ole32 bcrypt)
sillune_enable_native_warnings(sillune-desktop-application)
target_link_libraries(sillune-desktop-application PUBLIC sillune-music-online)
target_link_libraries(sillune-desktop-application PUBLIC sillune-radial-session sillune-dock-session)
target_link_libraries(sillune-desktop-application PUBLIC sillune-dynamic-island)
target_link_libraries(sillune-desktop-application PRIVATE sillune-material-permission-session)
target_link_libraries(sillune-desktop-application PRIVATE sillune-diagnostic-job-session sillune-island-media-adapter)
target_link_libraries(sillune-desktop-application PRIVATE sillune-desktop-service-lifecycle)
target_link_libraries(sillune-desktop-application PRIVATE sillune-music-library-coordinator)
target_link_libraries(sillune-desktop-application PUBLIC sillune-music-library sillune-music-desktop-session sillune-notes-session)
