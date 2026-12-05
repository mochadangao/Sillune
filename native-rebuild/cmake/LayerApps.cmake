# Executables, their link order and staged assets.
# Statements keep their original relative order; a library sits in the highest
# layer any of its sources belong to.

add_executable(SilluneLauncher WIN32 apps/launcher/main.cpp platform/windows/sillune_app.rc)
# rc.exe 不输出依赖文件，只改 sillune.ico 时增量构建会复用旧的 .res，
# 导致新图标不进入可执行文件；显式把图标登记为资源对象的依赖。
set_source_files_properties(platform/windows/sillune_app.rc PROPERTIES
  OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/sillune.ico")
# 桌面图标看守进程复用这个小型可执行文件：它等待 Shell 结束后，
# 在 Shell 之外把 Explorer 的桌面图标恢复为可见。
target_sources(SilluneLauncher PRIVATE
  platform/windows/desktop_icons/desktop_icons_guard.cpp
  platform/windows/desktop_icons/desktop_icons_recovery.cpp)
target_include_directories(SilluneLauncher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SilluneLauncher PRIVATE user32 shell32)

add_executable(SilluneShell WIN32 apps/shell/main.cpp platform/windows/sillune_app.rc)

# Metadata alone does not register identity. A trusted signed identity package
# can be supplied to the installer for normal per-user registration.
option(SILLUNE_NOTIFICATION_IDENTITY "Build optional desktop notification identity metadata" ON)
if(WIN32 AND MSVC AND SILLUNE_NOTIFICATION_IDENTITY)
  # The MSIX identity is an OS-persisted registration key. Keep the pre-rename
  # name and application id so an existing signed identity upgrades in place;
  # only the display name and executable path change.
  set(SILLUNE_NOTIFICATION_IDENTITY_NAME "Lume.Desktop.NotificationIdentity")
  set(SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER "CN=LumeDesktop" CACHE STRING "Exact subject of the trusted notification identity signing certificate")
  string(STRIP "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER}" sillune_identity_publisher_trimmed)
  if(sillune_identity_publisher_trimmed STREQUAL "")
    message(FATAL_ERROR "SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER must not be empty")
  endif()
  set(SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER}")
  string(REPLACE "&" "&amp;" SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML}")
  string(REPLACE "<" "&lt;" SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML}")
  string(REPLACE ">" "&gt;" SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML}")
  string(REPLACE "\"" "&quot;" SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_XML}")
  set(SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_JSON "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER}")
  string(REPLACE "\\" "\\\\" SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_JSON "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_JSON}")
  string(REPLACE "\"" "\\\"" SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_JSON "${SILLUNE_NOTIFICATION_IDENTITY_PUBLISHER_JSON}")
  set(SILLUNE_NOTIFICATION_IDENTITY_APP_ID "LumeShell")
  set(SILLUNE_NOTIFICATION_IDENTITY_VERSION "${PROJECT_VERSION}.0")
  # An unchanged, already signed sparse identity can be reused for an unsigned
  # local installer. This is separate from all product/installer version fields.
  set(SILLUNE_NOTIFICATION_IDENTITY_REUSE_VERSION "" CACHE STRING "Validated signed identity version reused by the packaging script")
  if(NOT SILLUNE_NOTIFICATION_IDENTITY_REUSE_VERSION STREQUAL "")
    if(NOT SILLUNE_NOTIFICATION_IDENTITY_REUSE_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+$")
      message(FATAL_ERROR "Invalid notification identity reuse version")
    endif()
    set(SILLUNE_NOTIFICATION_IDENTITY_VERSION "${SILLUNE_NOTIFICATION_IDENTITY_REUSE_VERSION}")
  endif()
  set(sillune_identity_source "${CMAKE_CURRENT_SOURCE_DIR}/packaging/notification-identity")
  set(sillune_identity_output "${CMAKE_BINARY_DIR}/notification-identity")
  file(MAKE_DIRECTORY "${sillune_identity_output}/Assets" "${CMAKE_BINARY_DIR}/Assets" "${CMAKE_BINARY_DIR}/generated")
  configure_file("${sillune_identity_source}/SilluneShell.exe.manifest.in"
    "${CMAKE_BINARY_DIR}/generated/SilluneShell.notification-identity.manifest" @ONLY)
  target_sources(SilluneShell PRIVATE "${CMAKE_BINARY_DIR}/generated/SilluneShell.notification-identity.manifest")
  configure_file("${sillune_identity_source}/AppxManifest.xml.in" "${sillune_identity_output}/AppxManifest.xml" @ONLY)
  configure_file("${sillune_identity_source}/identity-config.json.in" "${sillune_identity_output}/identity-config.json" @ONLY)
  foreach(identity_file IN ITEMS README.md Identity-Common.ps1 Register-NotificationIdentity.ps1 Remove-NotificationIdentity.ps1)
    configure_file("${sillune_identity_source}/${identity_file}" "${sillune_identity_output}/${identity_file}" COPYONLY)
  endforeach()
  foreach(identity_asset IN ITEMS Square44x44Logo.png Square150x150Logo.png StoreLogo.png)
    configure_file("${sillune_identity_source}/Assets/${identity_asset}" "${sillune_identity_output}/Assets/${identity_asset}" COPYONLY)
    # Sparse application visual assets also resolve against ExternalLocation.
    # Keep the manifest's Assets paths present beside the application executable.
    configure_file("${sillune_identity_source}/Assets/${identity_asset}" "${CMAKE_BINARY_DIR}/Assets/${identity_asset}" COPYONLY)
  endforeach()
endif()

add_executable(SilluneMusicHost WIN32 apps/music-host/main.cpp platform/windows/sillune_app.rc)

add_executable(SilluneSetupShutdown WIN32 apps/setup-shutdown/main.cpp platform/windows/sillune_app.rc)
target_link_libraries(SilluneSetupShutdown PRIVATE sillune-installer-shutdown shell32)
if(MINGW)
  target_link_options(SilluneSetupShutdown PRIVATE -static)
endif()
sillune_enable_native_warnings(SilluneSetupShutdown)

foreach(target IN ITEMS SilluneLauncher SilluneShell SilluneMusicHost)
  if(MINGW)
    target_link_options(${target} PRIVATE -static)
  endif()
  target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  sillune_enable_native_warnings(${target})
endforeach()
target_link_libraries(SilluneShell PRIVATE sillune-core)
target_link_libraries(SilluneShell PRIVATE sillune-platform-windows)
target_link_libraries(SilluneMusicHost PRIVATE sillune-music-host-runtime sillune-music-host-audio shell32 ole32)
target_link_libraries(SilluneShell PRIVATE sillune-native-clock)
add_dependencies(SilluneShell sillune-material-dll)

add_executable(SilluneIconHost WIN32 platform/windows/organizer/organizer_icon_host.cpp)
target_include_directories(SilluneIconHost PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(SilluneIconHost PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(SilluneIconHost PRIVATE shell32 windowscodecs ole32 uuid)
if(MINGW)
  target_link_options(SilluneIconHost PRIVATE -static -municode)
endif()
sillune_enable_native_warnings(SilluneIconHost)
target_link_libraries(SilluneShell PRIVATE sillune-page-window)
target_link_libraries(SilluneShell PRIVATE sillune-desktop-application)
add_custom_target(sillune-ui-assets ALL
  # Ninja must know who generates this included header, so a UI-only edit
  # rebuilds the compiled manifest in the same invocation after staging.
  BYPRODUCTS "${CMAKE_BINARY_DIR}/generated/ui_integrity_manifest.h"
  COMMAND ${CMAKE_COMMAND} -DUI_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/ui -DUI_DESTINATION=${CMAKE_BINARY_DIR}/ui -DUI_INTEGRITY_HEADER=${CMAKE_BINARY_DIR}/generated/ui_integrity_manifest.h -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/StageUi.cmake
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SILLUNE_WEBVIEW2_PACKAGE}/build/native/x64/WebView2Loader.dll" "${CMAKE_BINARY_DIR}/WebView2Loader.dll"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SILLUNE_WEBVIEW2_PACKAGE}/LICENSE.txt" "${CMAKE_BINARY_DIR}/WebView2-LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SILLUNE_WEBVIEW2_PACKAGE}/NOTICE.txt" "${CMAKE_BINARY_DIR}/WebView2-NOTICE.txt")
add_dependencies(SilluneShell sillune-ui-assets)
add_dependencies(sillune-ui-integrity sillune-ui-assets)
add_dependencies(SilluneShell SilluneMinimizeHost)
add_custom_target(sillune-taskbar-assets ALL
  COMMAND ${CMAKE_COMMAND}
    -DTASKBAR_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/vendor/taskbar-runtime/2026.1
    -DTASKBAR_DESTINATION=${CMAKE_BINARY_DIR}/taskbar-runtime
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/StageTaskbar.cmake)
add_dependencies(SilluneShell sillune-taskbar-assets)
