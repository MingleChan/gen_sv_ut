# Default CTest still executes everything registered. CI reports the frozen
# Python compatibility cohort separately from continuing native development.
set(svut_legacy_tests legacy_freeze simulation_parity workbench_parity update_parity
    cutover grouped_workbench generation_parity parser_parity model_parity legacy_field_parity
    legacy_observer_parity legacy_obligation_parity)
set(svut_sv_tests field_class field_contract obligation_contract observer_contract
    flow_contract scenario_replay fault_lab)
set(svut_studio_tests case_form rm_completion condition_isolation quick_config
    stimulus_draft config_visual stimulus_layout_2 stimulus_layout_50 studio_layout
    timing_focus layout_responsive view_state project_tools run_summary run_history
    draft_trial_ui scenario_editor editor_replay timing_preview run_history_ui
    run_output review qt_warnings_acceptance gui_launch gui_invalid_project desktop
    simulation_gui simulation_launch simulation_replay failure_diagnosis simulation_reuse rm_identity
    ${SVUT_OPTIONAL_GUI_TESTS})

set(svut_qt_bin "")
if(SVUT_GUI)
    set(svut_qt_bin "$<TARGET_FILE_DIR:Qt6::Core>")
endif()
add_test(NAME installed_native COMMAND "${CMAKE_COMMAND}"
    "-DBUILD_DIR=${CMAKE_BINARY_DIR}" "-DCONFIG=$<CONFIG>"
    "-DRTL=${PROJECT_SOURCE_DIR}/examples/increment.sv"
    "-DCLI=$<TARGET_FILE_NAME:svut>" "-DWITH_STUDIO=${SVUT_GUI}"
    "-DQT_BIN=${svut_qt_bin}" -P "${PROJECT_SOURCE_DIR}/cmake/InstalledNative.cmake")
set_tests_properties(installed_native PROPERTIES TIMEOUT 110)

if(Python3_Interpreter_FOUND)
    add_test(NAME legacy_freeze COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/tools/check_legacy_freeze.py")
    foreach(pair IN ITEMS "field;field_regression" "observer;observer_regression" "obligation;obligation_regression")
        list(GET pair 0 name)
        list(GET pair 1 script)
        add_test(NAME legacy_${name}_parity COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/${script}.py" $<TARGET_FILE:svut> --legacy-parity)
        set_tests_properties(legacy_${name}_parity PROPERTIES TIMEOUT 60)
    endforeach()
endif()

get_property(svut_registered DIRECTORY PROPERTY TESTS)
list(SORT svut_registered)
set(svut_inventory "Test registration / capability inventory (not execution results)\n")
foreach(name IN LISTS svut_registered)
    if(name IN_LIST svut_legacy_tests)
        set(layer legacy_compat)
    elseif(name IN_LIST svut_sv_tests)
        set(layer sv_component)
    elseif(name IN_LIST svut_studio_tests)
        set(layer studio)
    else()
        set(layer native)
    endif()
    set_property(TEST "${name}" APPEND PROPERTY LABELS "${layer}")
    string(APPEND svut_inventory "REGISTERED ${layer} ${name}\n")
endforeach()

macro(svut_note_omitted reason)
    foreach(name ${ARGN})
        if(NOT name IN_LIST svut_registered AND NOT name IN_LIST svut_omitted)
            string(APPEND svut_inventory "NOT_REGISTERED ${name}: ${reason}\n")
            list(APPEND svut_omitted "${name}")
        endif()
    endforeach()
endmacro()

if(NOT Python3_Interpreter_FOUND)
    svut_note_omitted("Python >= 3.12 test runner missing"
        ${svut_legacy_tests} ${svut_sv_tests} delivery_index audit_contract manifest_contract triage_contract
        impact_contract import_integration bind_contract vectors_contract scenario_vectors
        grouped_workbench parser_edges editor_replay ${SVUT_OPTIONAL_PYTHON_TESTS})
else()
    if(NOT SVUT_CLASS_BENCH)
        svut_note_omitted("SVUT_CLASS_BENCH=OFF; requires class-capable Verilator" field_class)
        string(APPEND svut_inventory "OPTIONAL_COVERAGE obligation_contract class bench: disabled (SVUT_CLASS_BENCH=OFF)\n")
    endif()
    if(NOT SVUT_IVERILOG OR NOT SVUT_VVP)
        svut_note_omitted("Icarus iverilog and vvp needed" obligation_contract observer_contract
            flow_contract scenario_replay fault_lab editor_replay)
        string(APPEND svut_inventory "OPTIONAL_COVERAGE field_contract four-state: unavailable (Icarus missing)\n")
    endif()
    execute_process(COMMAND "${Python3_EXECUTABLE}" -B -c "import pyslang"
        RESULT_VARIABLE svut_lint_result OUTPUT_QUIET ERROR_QUIET)
    if(NOT svut_lint_result EQUAL 0)
        svut_note_omitted("pyslang needed" observer_contract)
        string(APPEND svut_inventory "OPTIONAL_COVERAGE pyslang static checks: unavailable (field, obligation, generation, workbench)\n")
    endif()
endif()
if(NOT SVUT_GUI)
    svut_note_omitted("SVUT_GUI=OFF" ${svut_studio_tests})
    string(APPEND svut_inventory "OPTIONAL_COVERAGE installed_native Studio checks: disabled (SVUT_GUI=OFF)\n")
elseif(WIN32)
    svut_note_omitted("not currently registered for Windows" stimulus_draft config_visual
        stimulus_layout_2 stimulus_layout_50 draft_trial_ui simulation_gui simulation_launch
        simulation_replay failure_diagnosis simulation_reuse)
endif()
if(NOT UNIX)
    svut_note_omitted("UNIX required" ${SVUT_OPTIONAL_UNIX_TESTS})
    if("simulation_parity" IN_LIST svut_registered)
        string(APPEND svut_inventory "OPTIONAL_COVERAGE simulation_parity POSIX make/cache/dispatch: not applicable\n")
    endif()
endif()
string(APPEND svut_inventory "MANUAL_ONLY visual_fixture v21_workflows (not registered CTest)\n")
string(APPEND svut_inventory "ONSITE_ONLY V01: commercial UVS/UVD authorization and actual execution environment needed\n")
string(APPEND svut_inventory "ONSITE_ONLY V02: designer task pilot; automated CI is not a substitute\n")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/svut-test-inventory.txt" "${svut_inventory}")
