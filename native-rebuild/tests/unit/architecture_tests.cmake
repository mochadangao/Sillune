find_program(SILLUNE_ARCHITECTURE_NODE NAMES node node.exe)
if(SILLUNE_ARCHITECTURE_NODE)
  add_test(NAME sillune-source-boundaries-test
    COMMAND "${SILLUNE_ARCHITECTURE_NODE}" "${PROJECT_SOURCE_DIR}/tests/scripts/source-boundaries-test.mjs")
  set_tests_properties(sillune-source-boundaries-test PROPERTIES TIMEOUT 15 LABELS "isolated;architecture")
endif()
