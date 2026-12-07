cmake_minimum_required(VERSION 3.25)
project(SilluneNativeRebuild VERSION 1.1.6 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

include(CTest)
include(cmake/NativeWarnings.cmake)
include(cmake/WebView2Sdk.cmake)

include(cmake/LayerCore.cmake)
include(cmake/LayerPlatform.cmake)
include(cmake/LayerSessions.cmake)
include(cmake/LayerApps.cmake)

add_subdirectory(tests/unit)

# Packaging consumes exact target paths from this configuration. Never select
# an acceptance executable by searching output directories for the first match.
set(sillune_acceptance_probe_targets
  sillune-interface-scale-window-test
  sillune-ui-integrity-test
  sillune-window-layer-policy-test
  sillune-widget-display-restore-test
  sillune-application-tray-menu-test
  sillune-wallpaper-session-test
  sillune-dynamic-island-test sillune-desktop-dynamic-island-test
  sillune-island-almanac-test
  sillune-island-shape-mask-test sillune-island-animation-updates-test sillune-island-content-motion-test
  sillune-today-todo-session-test sillune-desktop-today-todo-test
  sillune-dock-context-menu-test
  sillune-desktop-dock-settings-test
  sillune-dock-interaction-test
  sillune-dock-snapshot-cache-test
  sillune-dock-reflection-test
  sillune-organizer-desktop-test
  sillune-organizer-model-test
  sillune-organizer-collapse-test
  sillune-dock-application-layer-test
  sillune-launchpad-collection-test
  sillune-diagnostics-collector-test
  sillune-webview-page-window-test sillune-organizer-icon-fixture
  sillune-application-settings-protocol-test sillune-application-settings-service-test
  sillune-application-settings-update-test sillune-application-settings-file-test sillune-application-settings-session-test
  sillune-application-settings-installer-test
  sillune-application-settings-update-observer-test
  sillune-update-notification-policy-test sillune-update-notification-session-test sillune-update-presenter-test
  sillune-desktop-update-notification-test
  sillune-account-security-test sillune-account-jwt-test sillune-account-storage-test sillune-account-avatar-test
  sillune-account-http-test sillune-account-backend-test sillune-account-session-test sillune-account-protocol-test
  sillune-account-rotation-test sillune-account-background-test sillune-account-engagement-test
  sillune-shell-activation-test sillune-webview-application-commands-test sillune-desktop-settings-account-test
  sillune-installer-shutdown-test
  sillune-music-model-test sillune-music-cache-test sillune-music-provider-test sillune-music-local-files-test
  sillune-music-host-protocol-test sillune-music-host-runtime-test sillune-music-audio-engine-test sillune-music-http-stream-test
  sillune-music-host-client-test sillune-music-host-integration-test sillune-music-session-test sillune-music-lyrics-test
  sillune-music-preferences-test sillune-desktop-music-preferences-test sillune-music-background-session-test
  sillune-music-auth-account-test sillune-music-auth-http-test sillune-music-auth-credentials-test
  sillune-music-auth-netease_account-test sillune-music-auth-qq_account-test sillune-music-auth-kugou_account-test
  sillune-desktop-music-account-test sillune-music-system-fonts-test
  sillune-music-font-assets-test sillune-music-webview-resources-test
  sillune-music-library-test sillune-music-library_session-test sillune-music-library_worker-test
  sillune-music-library_protocol-test sillune-music-metadata-test sillune-desktop-music-library-test
  sillune-music-online_lyrics-test sillune-music-online_provider-test sillune-music-online_session-test
  sillune-music-provider_credential_lease-test sillune-music-desktop_controls-test sillune-music-desktop_session-test
  sillune-reminder-ledger-test sillune-local_reminder_runtime-test sillune-reminder_presenter-test
  sillune-todo-session-test sillune-todo-board-test sillune-desktop-reminder-test sillune-native-material-test sillune-material-shader-test
  sillune-material-capture-compatibility-test sillune-material-capture-retirement-test sillune-material-presentation-recovery-test
  sillune-mpv-process-controller-test
  sillune-material-capture-permission-test sillune-material-capture-permission-session-test
  sillune-desktop-service-lifecycle-test sillune-music-library-coordinator-test
  sillune-island-media-adapter-test sillune-diagnostic-job-session-test
  sillune-notes-material-selection-test sillune-music-material-menu-test
  sillune-desktop-island-notifications-test
  sillune-island-notification-audio-test
  sillune-external-lyrics-test
  sillune-calendar-todo-editor-test sillune-calendar-todo-material-test sillune-calendar-todo-render-test
  sillune-todo-sheet-native-test sillune-control-center-native-test
  sillune-native-calendar-window-test sillune-native-widget-window-test sillune-native-clock-window-test sillune-widget-layer-stress-test
  sillune-weather-session-test sillune-weather-view-test sillune-almanac-session-test sillune-performance-session-test sillune-spectrum-session-test sillune-spectrum-capture-test
  sillune-organizer-session-test sillune-organizer-icons-test sillune-organizer-icon-host-test
  sillune-organizer-interaction-test sillune-organizer-motion-test sillune-organizer-drop-target-test sillune-widget-menu-native-test
  sillune-desktop-icons-runtime-test sillune-desktop-icons-session-test
  sillune-taskbar-controller-test sillune-taskbar-store-test sillune-taskbar-runtime-test sillune-taskbar-session-test sillune-taskbar-payload-test sillune-taskbar-frameworks-test
  sillune-taskbar-visibility-test sillune-taskbar-port-test
  sillune-diagnostic-report-test
  sillune-minimize-animation-test sillune-minimize-animation-runtime-test sillune-minimize-animation-session-test
  sillune-desktop-taskbar-test)
# sillune-desktop-minimize-test drives the minimize card, hidden while
# options.minimizeVisible is false; it still builds for when it returns.
set(sillune_acceptance_probe_json "{\n")
set(sillune_acceptance_probe_separator "")
foreach(probe IN LISTS sillune_acceptance_probe_targets)
  string(APPEND sillune_acceptance_probe_json
    "${sillune_acceptance_probe_separator}  \"${probe}\": \"$<TARGET_FILE:${probe}>\"")
  set(sillune_acceptance_probe_separator ",\n")
endforeach()
string(APPEND sillune_acceptance_probe_json "\n}\n")
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/acceptance-probes-$<CONFIG>.json"
  CONTENT "${sillune_acceptance_probe_json}")
