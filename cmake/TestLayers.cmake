# Default CTest still executes everything registered. CI reports the frozen
# Python compatibility cohort separately from continuing native development.
set(svut_legacy_tests legacy_freeze simulation_parity workbench_parity update_parity
    cutover grouped_workbench generation_parity parser_parity model_parity legacy_field_parity
    legacy_observer_parity legacy_obligation_parity)
set(svut_sv_tests field_class field_contract obligation_contract observer_contract
    flow_contract scenario_replay fault_lab p08_fourstate p08_class)
set(svut_studio_tests offline_analysis_ui protocol_dialog_ui protocol_import_ui protocol_filelist_ui
    protocol_replay_ui protocol_composition_ui case_form rm_completion condition_isolation quick_config
    stimulus_draft config_visual stimulus_layout_2 stimulus_layout_50 studio_layout
    timing_focus layout_responsive view_state direct_file_conflict_ui project_tools project_tools_canonical
    run_summary run_history draft_trial_ui scenario_editor editor_replay timing_preview
    run_history_ui run_output review qt_warnings_acceptance gui_launch gui_invalid_project
    desktop simulation_gui simulation_launch simulation_replay failure_diagnosis
    simulation_reuse rm_identity event_timeline_ui event_timeline_paths wave_jump_ui
    w22_paths mini_wave_ui parameter_sweep_ui sequence_shrink_ui scenario_wave_ui
    scenario_wave_actual bulk_table_ui scenario_events_ui timing_drag_ui script_golden_ui
    script_golden_ui_actual auxiliary_ledger auxiliary_studio auxiliary_form_ui
    burst_form_ui s12_studio_ui multiclock_ui
    dpi_model_panel_ui p06_form_ui p08_studio_untagged p08_studio_tagged event_values_ui
    action_routes ux01_action_contract ux02_navigation_contract ux03_overview_contract ux04_bulk_contract ux04_keyboard_matrix regress_policy_ledger regress_policy_mixed_ui on03_gui_policy_contract on02_negative_ui_contract on02_table_tool_repair on01_import_ui on01_import_readonly_ui on01_missing_tools_contract run_primary_budget task_workspace_zones task_workspace_ui bitfield_ui e01_entry_parity generic_scenario_editor hot_reverify hot_diagnostic_cap
    blueprint_early_ui validation_tools_ui validation_tools_ui_actual_s05
    validation_tools_ui_actual_f08 table_check_ui on05_table_ui on04_receipt on04_f2_ui_contract on04_example_error on04_table_error on04_runtime_error on04_link_replacement backend_quick_ui backend_quick_studio_parity
    project_ir_studio project_ir_formal_ui triage_studio_sparse triage_studio_large triage_studio_tamper
    gp02_audit_ui gp01_verify_ui gp03_gui_gate gp03_live_registry_parity ev01_evolution_ui ev02_rules_ui ev03_shrink_selective_ui ev04_behaviors_ui ev05_wave_source_ui ev06_env_stability_ui on05_f4_ui evidence_bundle_panel code_coverage_ui u02_matrix_actual ai_draft_actual
    ai_draft_panel ai_diagnosis_panel ai_coverage_suggestions_ui coverage_gap_panel
    coverage_merge_ui scenario_coverage_panel coverage_workspace_navigation trust_hud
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
    add_test(NAME test_inventory_contract COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/test_inventory_contract.py"
        "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/svut-test-inventory.txt")
    set_tests_properties(test_inventory_contract PROPERTIES TIMEOUT 30)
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

set(svut_omitted "")
macro(svut_note_omitted reason)
    foreach(name ${ARGN})
        if(NOT name IN_LIST svut_registered AND NOT name IN_LIST svut_omitted)
            string(APPEND svut_inventory "NOT_REGISTERED ${name}: ${reason}\n")
            list(APPEND svut_omitted "${name}")
        endif()
    endforeach()
endmacro()

# Requirement ID mapping for every conditional test so CI inventories always
# report exact missing prerequisites and affected roadmap IDs (B02).
set(svut_slang_ok FALSE)
if(Python3_Interpreter_FOUND)
    if(DEFINED SVUT_PROJECT_IR_SLANG_RESULT AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
        set(svut_slang_ok TRUE)
    else()
        execute_process(COMMAND "${Python3_EXECUTABLE}" -B -c "import pyslang"
            RESULT_VARIABLE svut_lint_result OUTPUT_QUIET ERROR_QUIET)
        if(svut_lint_result EQUAL 0)
            set(svut_slang_ok TRUE)
        endif()
    endif()
endif()

# Complete catalog of conditional tests: "name|req_ids|primary_gate"
set(svut_conditional_catalog
    # GUI-gated tests (also check secondary gates when SVUT_GUI=ON)
    "gp02_audit_ui|GP02,A01,A02,A03,A04|gui"
    "gp01_verify_ui|GP01,E05,A02|gui_unix_python_icarus"
    "gp03_gui_gate|GP03,U01,E03|gui"
    "gp03_live_registry_parity|GP03,U01,E03|gui_python"
    "gp03_registry_gate|GP03,B02,E03|python"
    "ev01_evolution_ui|EV01,I04,I05,P09,P10|gui"
    "ev02_rules_ui|EV02,F07,S09,S10|gui_icarus"
    "ev03_shrink_selective_ui|EV03,R04,R03,I04|gui_icarus"
    "ev04_behaviors_ui|EV04,C01,C02,C03,C04,C05|gui_icarus"
    "ev05_wave_source_ui|EV05,D05,D09,D10|gui_unix"
    "ev06_env_stability_ui|EV06,B01,B02|gui_unix_icarus"
    "on05_f4_ui|ON05,D01,D03,D04,D05,E08,R03|gui_unix_python_icarus"
    "event_timeline_ui|D04|gui"
    "event_timeline_paths|D04|gui"
    "wave_jump_ui|D05|gui"
    "w22_paths|D09,D10,E04|gui"
    "mini_wave_ui|D10|gui"
    "case_form|U01|gui"
    "rm_completion|U01|gui"
    "condition_isolation|U01|gui"
    "quick_config|U01|gui"
    "stimulus_draft|U01|gui_not_win32"
    "config_visual|U01|gui_not_win32"
    "stimulus_layout_2|U02|gui_not_win32"
    "stimulus_layout_50|U02|gui_not_win32"
    "studio_layout|U02|gui"
    "timing_focus|P01|gui"
    "layout_responsive|U02|gui"
    "view_state|U01|gui"
    "direct_file_conflict_ui|UX02,I05|gui"
    "project_tools|I01|gui"
    "project_tools_canonical|E06|gui"
    "parameter_sweep_ui|E07|gui_e07"
    "sequence_shrink_ui|R04|gui_class_slang"
    "scenario_wave_ui|S14|gui_python"
    "scenario_wave_actual|S14|gui_class_slang"
    "bulk_table_ui|U03|gui_python"
    "scenario_events_ui|S05|gui_python"
    "timing_drag_ui|P02|gui_python"
    "script_golden_ui|F11|gui_python"
    "script_golden_ui_actual|F11|gui_class_slang_icarus"
    "auxiliary_ledger|P09,P10|gui"
    "auxiliary_studio|P09,P10|gui_python"
    "auxiliary_form_ui|P09,P10|gui"
    "burst_form_ui|S12|gui"
    "s12_studio_ui|S12|gui"
    "multiclock_ui|P07|gui_class_slang_icarus"
    "dpi_model_panel_ui|F09|gui_class_slang_icarus_linux"
    "p06_form_ui|P06|gui"
    "p08_studio_untagged|P08|gui"
    "p08_studio_tagged|P08|gui"
    "event_values_ui|D03|gui"
    "action_routes|UX01,U01|gui"
    "ux01_action_contract|UX01,U01|gui_linux"
    "ux02_navigation_contract|UX02,U01|gui_linux"
    "ux03_overview_contract|UX03,U04|gui_linux_icarus"
    "hot_diagnostic_cap|UX03,E08|gui_unix_icarus"
    "ux04_bulk_contract|UX04,U03|gui"
    "ux04_keyboard_matrix|UX04,U02|gui_unix_python_icarus"
    "on01_import_ui|ON01,I01,I02,I03|gui"
    "on01_import_readonly_ui|ON01,I01|gui_unix"
    "on01_missing_tools_contract|ON01,E04|gui_unix_icarus"
    "on01_import_inspector|ON01,E06|python"
    "on01_backend_preflight|ON01,E04|python_icarus"
    "formal_authority_provider_unit|ON03,E01,E04|linux"
    "formal_authority_provider_namespace|ON03,E01,E04|python_linux"
    "commercial_version_probe|ON03,E04|unix"
    "formal_authority_physical|ON03,E01,E04|python_unix_icarus"
    "triage_diagnostic_physical|D08,E01|python_unix_icarus"
    "regress_policy|ON03,E01|python_unix_icarus"
    "regress_bound_smoke|ON03,E01,E04|python_unix_icarus"
    "regress_policy_mapped_authority|ON03,E01,E04|python_linux_icarus"
    "regress_policy_ledger|ON03,E01|gui"
    "on03_gui_policy_contract|ON03,E01,E04|gui_unix_python_icarus"
    "regress_policy_mixed_ui|ON03,E01,E04|gui"
    "on02_negative_ui_contract|ON02,F01,F02|gui_unix_python_icarus"
    "on02_table_tool_repair|ON02,E04|gui_unix_python_icarus"
    "run_primary_budget|UX03,U04|gui_unix"
    "task_workspace_zones|UX02,U01|gui"
    "task_workspace_ui|U01|gui"
    "bitfield_ui|D09|gui"
    "e01_entry_parity|E01|gui_unix_python"
    "run_summary|D01|gui"
    "run_history|D02|gui"
    "draft_trial_ui|I06|gui_unix"
    "scenario_editor|S08|gui"
    "generic_scenario_editor|S13|gui"
    "hot_reverify|E08|gui_unix_icarus"
    "blueprint_early_ui|U05|gui_icarus"
    "validation_tools_ui|S05,F08|gui_icarus"
    "validation_tools_ui_actual_s05|S05|gui_class_slang_icarus"
    "validation_tools_ui_actual_f08|F08|gui_class_slang_icarus"
    "table_check_contract|ON02|python_icarus"
    "table_check_ui|ON02|gui_python_icarus"
    "on05_table_ui|ON05,ON04,ON02,E08|gui_python_icarus"
    "on04_receipt|ON04,ON02|gui_python_icarus"
    "on04_f2_ui_contract|ON04,ON02,U04|gui_python_icarus"
    "on04_example_error|ON04,U05|gui_unix_python_icarus"
    "on04_runtime_error|ON04,U05,E04|gui_unix_python_icarus"
    "on04_link_replacement|ON04,U04,E04|gui_unix_python_icarus"
    "on04_table_error|ON04,ON02,U04|gui_unix_python_icarus"
    "backend_quick_ui|E04|gui_python_icarus"
    "backend_quick_studio_parity|E04|gui_python_icarus"
    "editor_replay|S08|gui_python_icarus"
    "project_ir_studio|E06|gui_python"
    "project_ir_formal_ui|E06|gui_python_slang"
    "timing_preview|P01|gui"
    "triage_studio_sparse|D08|gui_unix"
    "triage_studio_large|D08|gui_unix"
    "triage_studio_tamper|D08|gui_unix"
    "evidence_bundle_panel|E05|gui_unix_python"
    "code_coverage_ui|C05|gui"
    "u02_matrix_actual|U02|gui_class_slang_icarus_unix"
    "ai_draft_actual|M03|gui_pyslang_dir"
    "ai_draft_panel|M03|gui_pyslang_dir"
    "ai_diagnosis_panel|M02|gui_class_slang_icarus"
    "ai_coverage_suggestions_ui|M04|gui_class_slang_icarus_vcov"
    "coverage_gap_panel|C03|gui_class_slang_icarus"
    "coverage_merge_ui|C04|gui_class_slang_icarus"
    "scenario_coverage_panel|C02|gui_class_slang_icarus"
    "coverage_workspace_navigation|C01,C02,C03,C04,C05|gui_class_slang_icarus_unix"
    "run_history_ui|R03|gui"
    "run_output|D01|gui"
    "review|I05|gui"
    "qt_warnings_acceptance|B01|gui"
    "gui_launch|B01|gui"
    "gui_invalid_project|B01|gui"
    "desktop|U01|gui"
    "trust_hud|U04|gui_unix"
    "simulation_gui|R03|gui_unix"
    "simulation_launch|R03|gui_unix"
    "simulation_replay|R03|gui_unix"
    "failure_diagnosis|D01,D02|gui_unix"
    "simulation_reuse|E02|gui_unix"
    "rm_identity|I05|gui"
    # Non-GUI conditional tests
    "script_golden_process|F11|python_linux"
    "timing_drag_contract|P02|python"
    "scenario_event_audit|S05|python"
    "auxiliary_protection|P09,P10|python"
    "auxiliary_ir_integration|P09,P10|python"
    "auxiliary_audit|P09,P10|python"
    "cache_explain_contract|E02|python_unix"
    "wave_jump_tcl|D05|python_tclsh"
    "project_ir_contract|E06|python"
    "parameter_variant_contract|E07|python"
    "protocol_dialog_ui|E06|gui"
    "protocol_import_ui|E06|gui"
    "protocol_filelist_ui|E06|gui"
    "protocol_replay_ui|C05,E06|gui_open_class_vcov_icarus"
    "protocol_composition_ui|C05,E06|gui_open_class_vcov_icarus"
    "offline_packaging|E04|python"
    "delivery_edition|E04|python"
    "offline_analysis|M01|python"
    "offline_analysis_ui|M01|gui"
    "protocol_contract|E06|python"
    "protocol_lint|E06|class"
    "protocol_actual|C05|class_vcov"
    "code_coverage_actual|C05|class_vcov"
    "coverage_gap_code_actual|C03,C05|class_vcov"
    "field_class|F01,F02,F03,F04,F05|class"
    "p08_class|P08|class"
    "project_ir_formal|E06|python_slang"
    "generic_scenario_contract|S13|python"
    "generic_scenario_build_proof|S13|python_unix"
    "generic_scenario_formal|S13|python_slang"
    "generic_scenario_elastic_boundaries|S13,P08|class_slang"
    "generic_scenario_tagged_replay|S13,P08|class_slang"
    "delivery_index|B02|python"
    "delivery_status_contract|B02|python"
    "p08_contract|P08|python"
    "native_regress_defaults|E01|python"
    "audit_contract|A01,A02,A03,A04|python"
    "events_identity|E03|python_unix"
    "e01_contract|E01|python_unix"
    "embedded_template_chunks|B01|python"
    "manifest_contract|I01,R01,R02|python"
    "triage_contract|D06,D07|python"
    "triage_history|D08|python_unix"
    "field_contract|F01,F02,F03,F04,F05|python"
    "impact_contract|I04|python"
    "import_integration|I01,I02,I03,I04|python"
    "bind_contract|I02,I03|python"
    "vectors_contract|S06,S09|python"
    "scenario_vectors|S01,S02,S03|python"
    "golden_vectors_contract|F08|python"
    "sva_receipt_audit|F10|python"
    "icarus_cache_contract|E02|python_e07"
    "parameter_sweep_contract|E07|python_e07"
    "csr_control_pure_actual|P09|python_icarus"
    "csr_behavior_pure_actual|S11|python_icarus"
    "p06_id_order_actual|P06|class_slang_icarus"
    "s12_burst_actual|S12|class_slang_icarus"
    "p07_multiclock_actual|P07|class_slang_icarus"
    "csr_behavior_classes_actual|S11|class_slang_icarus"
    "dpi_model_actual|F09|class_slang_icarus_linux"
    "dpi_model_proof|F09|class_slang_icarus_linux"
    "scenario_events_actual|S05|class_slang_icarus"
    "coverage_funnel_actual|C01,C02|class_slang_icarus"
    "coverage_funnel_extensions_actual|C01,C02,S07|class_slang_icarus"
    "coverage_gap_actual|C03|class_slang_icarus"
    "ai_diagnosis_actual|M02|class_slang_icarus"
    "ai_coverage_suggestions_actual|M04|class_slang_icarus_vcov"
    "coverage_merge_actual|C04|class_slang_icarus"
    "coverage_merge_adapters|C04|class_slang_icarus_e07"
    "coverage_funnel_fixed_actual|C01|class_slang_icarus"
    "evidence_bundle_actual|E05|class_slang_icarus"
    "scenario_shrink_actual|R04|class_slang_icarus"
    "scenario_parallel_actual|S07|class_slang_icarus"
    "timing_drag_runtime|P02|class_slang_icarus"
    "script_golden_actual|F11|class_slang_icarus"
    "csr_control_classes_actual|P09|class_slang_icarus"
    "peripheral_responders_actual|P10|class_slang_icarus"
    "peripheral_responders_pure|P10|pure_responder_fallback"
    "mini_wave_actual_vcd|D10|python_icarus"
    "backend_quick_contract|E04|python_icarus"
    "blueprint_early_contract|U05|python_icarus"
    "blueprint_full_contract|U05|python_icarus_slang"
    "fixed_point_contract|F07|python_icarus"
    "fixed_point_golden_binding|F07|python_icarus"
    "sva_rules_contract|F10|class_slang_icarus"
    "golden_vectors_actual|F08|class_slang_icarus"
    "golden_vectors_fixed_actual|F08|class_slang_icarus"
    "golden_vectors_multibeat_actual|F08|class_slang_icarus"
    "p08_fourstate|P08|python_icarus"
    "obligation_contract|F06|python_icarus"
    "observer_contract|O01,O02,O03,O04|python_icarus_slang"
    "flow_contract|P03,P04,P05,S10|python_icarus"
    "scenario_replay|S04|python_icarus"
    "fault_lab|T01,T02,T03|python_icarus"
    "grouped_workbench|I05|python"
    "simulation_parity|B02|python"
    "workbench_parity|B02|python"
    "update_parity|B02|python"
    "cutover|B02|python"
    "generation_parity|B02|python"
    "parser_edges|I01|python"
    "parser_parity|B02|python"
    "model_parity|B02|python"
    "legacy_freeze|B02|python"
    "test_inventory_contract|B02|python"
    "legacy_field_parity|B02,F01|python"
    "legacy_observer_parity|B02,O01|python"
    "legacy_obligation_parity|B02,F06|python"
)

foreach(entry IN LISTS svut_conditional_catalog)
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 cname)
    list(GET parts 1 creq)
    list(GET parts 2 cgate)
    if(cname IN_LIST svut_registered)
        continue()
    endif()
    set(creason "")
    if(cgate STREQUAL "pure_responder_fallback")
        if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND svut_slang_ok AND SVUT_IVERILOG AND SVUT_VVP)
            set(creason "superseded by peripheral_responders_actual when SVUT_CLASS_BENCH=ON")
        else()
            set(creason "Python >= 3.12 and Icarus iverilog/vvp needed")
        endif()
    elseif(NOT SVUT_GUI AND cgate MATCHES "^gui")
        set(creason "SVUT_GUI=OFF")
    elseif(SVUT_EDITION STREQUAL "UVS" AND (cgate MATCHES "gui_open" OR cname STREQUAL "protocol_actual"))
        set(creason "OPEN simulator execution test, UVS requires separate onsite validation")
    elseif(NOT Python3_Interpreter_FOUND AND cgate MATCHES "python|class|e07|pyslang")
        set(creason "Python >= 3.12 test runner missing")
    elseif(cgate MATCHES "not_win32" AND WIN32)
        set(creason "not registered on Windows")
    elseif(cgate MATCHES "linux" AND (NOT UNIX OR APPLE))
        set(creason "Linux host required")
    elseif(cgate MATCHES "unix" AND NOT UNIX)
        set(creason "UNIX host required")
    elseif(cgate MATCHES "e07" AND NOT (SVUT_E07_IVERILOG_NATIVE AND SVUT_E07_IVL_BASE AND SVUT_E07_VVP_NATIVE))
        set(creason "SVUT_E07_IVERILOG_NATIVE / SVUT_E07_IVL_BASE / SVUT_E07_VVP_NATIVE not configured")
    elseif(cgate MATCHES "pyslang_dir" AND NOT (SVUT_IVERILOG AND SVUT_VVP AND EXISTS "${SVUT_TEST_PYSLANG_DIR}/pyslang"))
        set(creason "SVUT_TEST_PYSLANG_DIR/pyslang and Icarus iverilog/vvp required")
    elseif(cgate STREQUAL "python_tclsh" AND NOT SVUT_TCLSH)
        set(creason "tclsh missing")
    elseif(cgate MATCHES "class" AND NOT SVUT_CLASS_BENCH)
        set(creason "SVUT_CLASS_BENCH=OFF; requires class-capable Verilator")
    elseif(cgate MATCHES "vcov" AND NOT SVUT_VERILATOR_COVERAGE)
        set(creason "verilator_coverage missing")
    elseif(cgate MATCHES "slang" AND NOT svut_slang_ok)
        set(creason "pyslang unavailable")
    elseif(cgate MATCHES "icarus" AND NOT (SVUT_IVERILOG AND SVUT_VVP))
        set(creason "Icarus iverilog and vvp missing")
    else()
        set(creason "capability gate '${cgate}' not satisfied")
    endif()
    svut_note_omitted("${creason} [req=${creq}]" "${cname}")
endforeach()

# Explicit coverage-mode declarations for tests whose depth varies by option (B02).
if("project_ir_formal" IN_LIST svut_registered)
    if(SVUT_CLASS_BENCH)
        string(APPEND svut_inventory "COVERAGE_MODE project_ir_formal: static+dynamic (pyslang + Verilator class bench) [req=E06]\n")
    else()
        string(APPEND svut_inventory "COVERAGE_MODE project_ir_formal: static-only (SVUT_CLASS_BENCH=OFF; no Verilator dynamic replay) [req=E06]\n")
    endif()
endif()
if("generic_scenario_formal" IN_LIST svut_registered)
    if(SVUT_CLASS_BENCH)
        string(APPEND svut_inventory "COVERAGE_MODE generic_scenario_formal: static+dynamic (pyslang + Verilator replay) [req=S13]\n")
    else()
        string(APPEND svut_inventory "COVERAGE_MODE generic_scenario_formal: static-only (SVUT_CLASS_BENCH=OFF; no dynamic replay) [req=S13]\n")
    endif()
endif()
if("obligation_contract" IN_LIST svut_registered)
    if(SVUT_CLASS_BENCH)
        string(APPEND svut_inventory "COVERAGE_MODE obligation_contract: four-state+class (Icarus + Verilator class bench) [req=F06]\n")
    else()
        string(APPEND svut_inventory "COVERAGE_MODE obligation_contract: four-state-only (SVUT_CLASS_BENCH=OFF; class bench disabled) [req=F06]\n")
    endif()
endif()
if("field_contract" IN_LIST svut_registered)
    if(SVUT_IVERILOG AND SVUT_VVP)
        string(APPEND svut_inventory "COVERAGE_MODE field_contract: audit+four-state (Icarus enabled) [req=F01,F02,F03,F04,F05]\n")
    else()
        string(APPEND svut_inventory "COVERAGE_MODE field_contract: audit-only (Icarus missing; four-state disabled) [req=F01,F02,F03,F04,F05]\n")
    endif()
endif()
if("installed_native" IN_LIST svut_registered)
    if(SVUT_GUI)
        string(APPEND svut_inventory "COVERAGE_MODE installed_native: cli+studio (SVUT_GUI=ON) [req=B02]\n")
    else()
        string(APPEND svut_inventory "COVERAGE_MODE installed_native: cli-only (SVUT_GUI=OFF) [req=B02]\n")
    endif()
endif()
if(NOT svut_slang_ok)
    string(APPEND svut_inventory "OPTIONAL_COVERAGE pyslang static checks: unavailable (field, obligation, generation, workbench) [req=F06,E06,S13]\n")
endif()
if(NOT UNIX AND "simulation_parity" IN_LIST svut_registered)
    string(APPEND svut_inventory "OPTIONAL_COVERAGE simulation_parity POSIX make/cache/dispatch: not applicable [req=B02]\n")
endif()
string(APPEND svut_inventory "MANUAL_ONLY visual_fixture v21_workflows (not registered CTest)\n")
string(APPEND svut_inventory "ONSITE_ONLY V01: commercial UVS/UVD authorization and actual execution environment needed\n")
string(APPEND svut_inventory "ONSITE_ONLY V02: designer task pilot; automated CI is not a substitute\n")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/svut-test-inventory.txt" "${svut_inventory}")
