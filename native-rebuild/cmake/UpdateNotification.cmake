include_guard(GLOBAL)
get_filename_component(_update_notification_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
add_library(sillune-update-notification-core STATIC
  "${_update_notification_root}/core/update_notification/update_notification.cpp")
target_include_directories(sillune-update-notification-core PUBLIC "${_update_notification_root}")
target_link_libraries(sillune-update-notification-core PUBLIC sillune-application-settings-session)
sillune_enable_native_warnings(sillune-update-notification-core)
add_library(sillune-update-presenter STATIC
  "${_update_notification_root}/platform/windows/update_notification/update_presenter.cpp")
target_include_directories(sillune-update-presenter PUBLIC "${_update_notification_root}")
target_compile_definitions(sillune-update-presenter PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(sillune-update-presenter PRIVATE sillune-widget-material sillune-widget-ui user32 gdi32 gdiplus)
sillune_enable_native_warnings(sillune-update-presenter)
add_library(sillune-update-notification-session STATIC
  "${_update_notification_root}/apps/shell/update_notification_session.cpp")
target_include_directories(sillune-update-notification-session PUBLIC "${_update_notification_root}")
target_compile_definitions(sillune-update-notification-session PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sillune-update-notification-session PUBLIC sillune-update-notification-core
  PRIVATE sillune-update-presenter user32 shell32)
sillune_enable_native_warnings(sillune-update-notification-session)
if(BUILD_TESTING)
  add_executable(sillune-desktop-update-notification-test
    "${_update_notification_root}/tests/unit/desktop_update_notification_test.cpp")
  target_link_libraries(sillune-desktop-update-notification-test PRIVATE sillune-desktop-application)
  target_compile_definitions(sillune-desktop-update-notification-test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  if(MINGW)
    target_link_options(sillune-desktop-update-notification-test PRIVATE -static)
  endif()
  sillune_enable_native_warnings(sillune-desktop-update-notification-test)
  add_test(NAME sillune-desktop-update-notification-test
    COMMAND sillune-desktop-update-notification-test "${CMAKE_BINARY_DIR}/update-composition-test-data")
  set_tests_properties(sillune-desktop-update-notification-test PROPERTIES TIMEOUT 25 RUN_SERIAL TRUE LABELS "update-notification;isolated")
  add_executable(sillune-update-notification-policy-test
    "${_update_notification_root}/tests/unit/update_notification_policy_test.cpp")
  target_link_libraries(sillune-update-notification-policy-test PRIVATE sillune-update-notification-core)
  if(MINGW)
    target_link_options(sillune-update-notification-policy-test PRIVATE -static)
  endif()
  sillune_enable_native_warnings(sillune-update-notification-policy-test)
  add_test(NAME sillune-update-notification-policy-test COMMAND sillune-update-notification-policy-test)
  set_tests_properties(sillune-update-notification-policy-test PROPERTIES
    TIMEOUT 15 LABELS "update-notification;isolated")
  add_executable(sillune-update-notification-session-test
    "${_update_notification_root}/tests/unit/update_notification_session_test.cpp")
  target_link_libraries(sillune-update-notification-session-test PRIVATE sillune-update-notification-session)
  target_compile_definitions(sillune-update-notification-session-test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  if(MINGW)
    target_link_options(sillune-update-notification-session-test PRIVATE -static)
  endif()
  sillune_enable_native_warnings(sillune-update-notification-session-test)
  add_test(NAME sillune-update-notification-session-test
    COMMAND sillune-update-notification-session-test "${CMAKE_BINARY_DIR}/update-notification-test-data")
  set_tests_properties(sillune-update-notification-session-test PROPERTIES
    TIMEOUT 15 RUN_SERIAL TRUE LABELS "update-notification;isolated")
  add_executable(sillune-application-settings-update-observer-test
    "${_update_notification_root}/tests/unit/application_settings_update_observer_test.cpp")
  target_link_libraries(sillune-application-settings-update-observer-test PRIVATE sillune-application-settings-session)
  target_compile_definitions(sillune-application-settings-update-observer-test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  add_executable(sillune-update-presenter-test "${_update_notification_root}/tests/unit/update_presenter_test.cpp")
  target_link_libraries(sillune-update-presenter-test PRIVATE sillune-update-presenter user32 gdi32)
  target_compile_definitions(sillune-update-presenter-test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  # Keep the ABI fixture separate from production SilluneGlass.dll and fallback tests.
  add_library(sillune-update-material-fixture SHARED "${_update_notification_root}/tests/unit/update_presenter_test.cpp")
  target_include_directories(sillune-update-material-fixture PRIVATE "${_update_notification_root}")
  target_compile_definitions(sillune-update-material-fixture PRIVATE SILLUNE_UPDATE_MATERIAL_FIXTURE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(sillune-update-material-fixture PRIVATE user32)
  set_target_properties(sillune-update-material-fixture PROPERTIES PREFIX "" OUTPUT_NAME "SilluneGlass"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/update-presenter-fixture")
  foreach(_target IN ITEMS sillune-application-settings-update-observer-test sillune-update-presenter-test sillune-update-material-fixture)
    if(MINGW)
      target_link_options(${_target} PRIVATE -static)
    endif()
    sillune_enable_native_warnings(${_target})
  endforeach()
  set_target_properties(sillune-update-presenter-test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/update-presenter-fallback")
  add_dependencies(sillune-update-presenter-test sillune-update-material-fixture)
  add_custom_command(TARGET sillune-update-presenter-test POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "$<TARGET_FILE:sillune-update-presenter-test>" "$<TARGET_FILE_DIR:sillune-update-material-fixture>/sillune-update-presenter-test.exe")
  add_test(NAME sillune-application-settings-update-observer-test COMMAND sillune-application-settings-update-observer-test)
  set_tests_properties(sillune-application-settings-update-observer-test PROPERTIES TIMEOUT 20 LABELS "update-notification;isolated")
  add_test(NAME sillune-update-presenter-test COMMAND sillune-update-presenter-test)
  add_test(NAME sillune-update-presenter-fixture-test
    COMMAND "$<TARGET_FILE_DIR:sillune-update-material-fixture>/sillune-update-presenter-test.exe" --fixture)
  set_tests_properties(sillune-update-presenter-test sillune-update-presenter-fixture-test PROPERTIES
    TIMEOUT 30 RUN_SERIAL TRUE LABELS "update-notification;isolated")
endif()
