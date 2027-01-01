cmake_minimum_required(VERSION 3.23)
project(gen_sv_ut VERSION 0.1.0 LANGUAGES CXX)
set(SVUT_EDITION "OPEN" CACHE STRING "Protocol simulator edition: OPEN or UVS")
set_property(CACHE SVUT_EDITION PROPERTY STRINGS OPEN UVS)
if(NOT SVUT_EDITION MATCHES "^(OPEN|UVS)$")
    message(FATAL_ERROR "SVUT_EDITION must be OPEN or UVS")
endif()
if(SVUT_EDITION STREQUAL "UVS")
    set_property(SOURCE native/sim/edition.cpp APPEND PROPERTY COMPILE_DEFINITIONS SVUT_EDITION_UVS=1)
endif()
message(STATUS "SVUT protocol edition: ${SVUT_EDITION}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/edition.txt" "${SVUT_EDITION}\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/edition.txt" DESTINATION share/svut)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/utf-8 /permissive- /W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

include(cmake/embed.cmake)
include(cmake/protocol.cmake)
add_library(svut_core STATIC
    native/core/filelist.cpp
    native/core/project_ir.cpp
    native/sim/table_check.cpp  # pure table validation shared with atomic project evolution
    native/core/project_ir_editor.cpp
    native/core/project_ir_patch.cpp
    native/core/project_ir_sources.cpp
    native/core/scenario.cpp
    native/core/generic_scenario.cpp
    native/core/scenario_events.cpp
    native/core/scenario_wave.cpp
    native/core/scenario_shrink.cpp
    native/core/output_beats.cpp
    native/core/golden_binding.cpp
    native/core/golden_codegen.cpp
    native/core/fixed_point.cpp
    native/core/rule_templates.cpp
    native/core/sva_rules.cpp
    native/core/scenario_codegen.cpp
    native/core/scenario_coverage.cpp
    native/core/coverage_gap.cpp
    native/core/coverage_generator.cpp
    native/core/vectors.cpp
    native/core/bind.cpp
    native/core/impact.cpp
    native/core/trial.cpp
    native/core/model.cpp
    native/core/sv_text.cpp
    native/core/preprocessor.cpp
    native/core/declarations.cpp
    native/core/elastic_protocol.cpp
    native/core/elastic_generator.cpp
    native/core/csr_protocol.cpp
    native/core/multiclock.cpp
    native/core/dpi_model.cpp
    native/core/burst_protocol.cpp
    native/core/burst_generator.cpp
    native/core/csr_generator.cpp
    native/core/peripheral_responder.cpp
    native/core/parser.cpp
    native/core/generator.cpp
    native/core/template.cpp
    native/core/project.cpp
    native/core/transaction.cpp
    native/core/diff.cpp
    native/core/update.cpp
    native/core/migrate.cpp
    native/core/digest.cpp
    native/core/workbench/code.cpp
    native/core/workbench/defaults.cpp
    native/core/workbench/protocol.cpp
    native/core/workbench/stim.cpp
    native/core/workbench/resolve.cpp
    native/core/workbench/patch.cpp
    native/core/workbench/schema.cpp
    native/core/workbench/graph.cpp
    native/core/workbench/layout_migration.cpp
    native/core/workbench/sync.cpp
)
target_include_directories(svut_core PUBLIC native PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
option(SVUT_NO_RENAMEAT2 "Exercise the fallback for older Linux kernels" OFF)
if(SVUT_NO_RENAMEAT2)
    target_compile_definitions(svut_core PRIVATE SVUT_NO_RENAMEAT2)
endif()
option(SVUT_PORTABLE_SHA "Disable runtime selection of hardware SHA-256" OFF)
if(SVUT_PORTABLE_SHA)
    target_compile_definitions(svut_core PRIVATE SVUT_PORTABLE_SHA)
endif()
find_package(Threads REQUIRED)
add_library(svut_sim STATIC
    native/sim/edition.cpp
    native/sim/inputs.cpp native/sim/trust_identity.cpp native/sim/audit.cpp native/sim/judge.cpp native/sim/formal_authority.cpp native/sim/events.cpp
    native/sim/event_timeline.cpp
    native/sim/id_order_evidence.cpp
    native/sim/csr_behavior_evidence.cpp
    native/sim/multiclock.cpp
    native/sim/dpi_model_evidence.cpp
    native/sim/burst_evidence.cpp
    native/sim/ai_diagnosis.cpp native/sim/coverage_suggestions.cpp native/sim/ai_draft.cpp
    native/sim/mini_wave.cpp native/sim/mini_wave_vcd.cpp native/sim/wave_jump.cpp native/sim/source_linkage.cpp
    native/sim/process.cpp native/sim/cache.cpp native/sim/regress.cpp
    native/sim/scenario_run.cpp native/sim/sequence_shrink.cpp native/sim/regression_preserve.cpp native/sim/parameter_sweep.cpp
    native/sim/evidence_bundle.cpp native/sim/evidence_archive.cpp
    native/sim/code_coverage.cpp native/sim/protocol.cpp
    native/sim/coverage_capture.cpp
    native/sim/coverage_merge.cpp
    native/sim/coverage_gap.cpp
    native/sim/unverified_behaviors.cpp
    native/sim/scenario_event_receipt.cpp
    native/sim/golden_vectors.cpp
    native/sim/golden_process.cpp
    native/sim/script_process.cpp
    native/sim/script_golden.cpp
    native/sim/fixed_point_cli.cpp
    native/sim/event_values.cpp native/sim/backend.cpp native/sim/blueprint.cpp native/sim/blueprint_profiles.cpp
    native/sim/bitfield.cpp
    native/sim/report.cpp native/sim/manifest.cpp native/sim/triage.cpp)
set_source_files_properties(native/sim/protocol.cpp PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(svut_sim PUBLIC svut_core Threads::Threads ${CMAKE_DL_LIBS})
add_executable(svut native/cli/main.cpp)
target_compile_definitions(svut PRIVATE SVUT_VERSION="${PROJECT_VERSION}-dev")
target_link_libraries(svut PRIVATE svut_sim)
if(MINGW)
    target_link_options(svut PRIVATE -municode)
endif()
install(TARGETS svut RUNTIME DESTINATION bin)
install(FILES native/third_party/PicoSHA2-LICENSE.txt native/third_party/JSON-LICENSE.txt DESTINATION licenses)

option(SVUT_QT_PROBE "Build a standalone Qt Widgets compatibility probe" OFF)
if(SVUT_QT_PROBE)
    find_package(Qt6 REQUIRED COMPONENTS Widgets)
    add_executable(qt_probe tools/probes/qt.cpp)
    target_link_libraries(qt_probe PRIVATE Qt6::Widgets)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(embedded_template_bytes_test native/tests/embedded_template_bytes.cpp)
    target_include_directories(embedded_template_bytes_test PRIVATE native "${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME embedded_template_bytes COMMAND embedded_template_bytes_test "${PROJECT_SOURCE_DIR}/native/templates")
    set_tests_properties(embedded_template_bytes PROPERTIES TIMEOUT 90)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(formal_authority_provider_test native/tests/formal_authority_provider.cpp)
        target_link_libraries(formal_authority_provider_test PRIVATE svut_core)
        add_test(NAME formal_authority_provider_unit COMMAND formal_authority_provider_test)
        set_tests_properties(formal_authority_provider_unit PROPERTIES TIMEOUT 90)
    endif()
    if(UNIX)
        add_executable(commercial_version_probe_test native/tests/commercial_version_probe.cpp)
        target_link_libraries(commercial_version_probe_test PRIVATE svut_sim)
        add_test(NAME commercial_version_probe COMMAND commercial_version_probe_test)
        set_tests_properties(commercial_version_probe PROPERTIES TIMEOUT 90)
    endif()
    add_executable(auxiliary_scope_persistence_test native/tests/auxiliary_scope_persistence.cpp)
    target_link_libraries(auxiliary_scope_persistence_test PRIVATE svut_sim)
    add_test(NAME auxiliary_scope_persistence COMMAND auxiliary_scope_persistence_test "${CMAKE_CURRENT_BINARY_DIR}/aux-scope-fixtures")
    add_executable(auxiliary_judgment_test native/tests/auxiliary_judgment.cpp)
    target_link_libraries(auxiliary_judgment_test PRIVATE svut_sim)
    add_test(NAME auxiliary_judgment COMMAND auxiliary_judgment_test)
    add_executable(auxiliary_ownership_test native/tests/auxiliary_ownership.cpp)
    target_link_libraries(auxiliary_ownership_test PRIVATE svut_core)
    add_test(NAME auxiliary_ownership COMMAND auxiliary_ownership_test)
    add_executable(events_contract_test native/tests/events_contract.cpp)
    target_link_libraries(events_contract_test PRIVATE svut_sim)
    add_test(NAME events_contract COMMAND events_contract_test "${CMAKE_CURRENT_BINARY_DIR}/e03-events-test")
    set_tests_properties(events_contract PROPERTIES TIMEOUT 240)
    add_executable(event_values_test native/tests/event_values.cpp)
    target_link_libraries(event_values_test PRIVATE svut_sim)
    add_test(NAME event_values_contract COMMAND event_values_test
        "${PROJECT_SOURCE_DIR}/native/tests/fixtures/event_v2/tagged_replay.txt")
    set_tests_properties(event_values_contract PROPERTIES TIMEOUT 30)
    add_executable(coverage_raw_scan_contract_test native/tests/coverage_raw_scan_contract.cpp)
    target_link_libraries(coverage_raw_scan_contract_test PRIVATE svut_sim)
    add_test(NAME coverage_raw_scan_contract COMMAND coverage_raw_scan_contract_test)
    set_tests_properties(coverage_raw_scan_contract PROPERTIES TIMEOUT 30)
    add_executable(bitfield_test native/tests/bitfield.cpp)
    target_link_libraries(bitfield_test PRIVATE svut_sim)
    add_test(NAME bitfield_contract COMMAND bitfield_test
        "${PROJECT_SOURCE_DIR}/native/tests/fixtures/event_v2/tagged_replay.txt")
    set_tests_properties(bitfield_contract PROPERTIES TIMEOUT 30)
    add_executable(event_timeline_contract_test native/tests/event_timeline_contract.cpp)
    target_link_libraries(event_timeline_contract_test PRIVATE svut_sim)
    add_test(NAME event_timeline_contract COMMAND event_timeline_contract_test "${CMAKE_CURRENT_BINARY_DIR}/d04-timeline-test")
    set_tests_properties(event_timeline_contract PROPERTIES TIMEOUT 120)
    add_executable(mini_wave_contract_test native/tests/mini_wave_contract.cpp)
    target_link_libraries(mini_wave_contract_test PRIVATE svut_sim)
    add_test(NAME mini_wave_contract COMMAND mini_wave_contract_test "${CMAKE_CURRENT_BINARY_DIR}/d10-wave-test")
    set_tests_properties(mini_wave_contract PROPERTIES TIMEOUT 180)
    add_executable(wave_jump_contract_test native/tests/wave_jump_contract.cpp)
    target_link_libraries(wave_jump_contract_test PRIVATE svut_sim)
    add_test(NAME wave_jump_contract COMMAND wave_jump_contract_test "${CMAKE_CURRENT_BINARY_DIR}/d05-jump-test")
    set_tests_properties(wave_jump_contract PROPERTIES TIMEOUT 120)


    add_executable(portable_rule_test native/tests/portable_rule.cpp native/core/rule_templates.cpp)
    target_include_directories(portable_rule_test PRIVATE native)
    target_compile_definitions(portable_rule_test PRIVATE SVUT_PORTABLE_RULES=1)
    add_test(NAME portable_rule_arithmetic COMMAND portable_rule_test)
    add_test(NAME cli_help COMMAND svut --help)
    add_test(NAME cli_version COMMAND svut --version)
    add_test(NAME cli_reject COMMAND svut -f nonexistent.sv)
    set_tests_properties(cli_reject PROPERTIES WILL_FAIL TRUE)
    add_executable(trial_test native/tests/trial.cpp)
    target_link_libraries(trial_test PRIVATE svut_sim)
    add_dependencies(trial_test svut)
    add_test(NAME draft_trial COMMAND trial_test $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv")
    set_tests_properties(draft_trial PROPERTIES TIMEOUT 45)
    add_executable(project_ir_rollback_test native/tests/project_ir_rollback.cpp)
    target_link_libraries(project_ir_rollback_test PRIVATE svut_core)
    add_test(NAME project_ir_rollback COMMAND project_ir_rollback_test "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv")
    add_executable(transaction_test native/tests/transactions.cpp)
    target_link_libraries(transaction_test PRIVATE svut_core)
    add_test(NAME transactions COMMAND transaction_test)
    add_executable(model_probe native/tests/model_probe.cpp)
    target_link_libraries(model_probe PRIVATE svut_core)
    add_executable(group_graph_probe native/tests/group_graph_probe.cpp)
    target_link_libraries(group_graph_probe PRIVATE svut_core)
    add_executable(parser_probe native/tests/parser_probe.cpp)
    target_link_libraries(parser_probe PRIVATE svut_core)
    if(MINGW)
        target_link_options(parser_probe PRIVATE -municode)
        target_link_options(group_graph_probe PRIVATE -municode)
    endif()
    list(APPEND SVUT_OPTIONAL_PYTHON_TESTS triage_history mini_wave_actual_vcd table_check_contract backend_quick_contract backend_quick_studio_parity)
    list(APPEND SVUT_OPTIONAL_UNIX_TESTS triage_history triage_studio_sparse triage_studio_large triage_studio_tamper)
    list(APPEND SVUT_OPTIONAL_GUI_TESTS triage_studio_sparse triage_studio_large triage_studio_tamper trust_hud)
    list(APPEND SVUT_OPTIONAL_UNIX_TESTS trust_hud)
    list(APPEND SVUT_OPTIONAL_PYTHON_TESTS project_ir_contract project_ir_studio project_ir_formal project_ir_formal_ui)
    list(APPEND SVUT_OPTIONAL_PYTHON_TESTS generic_scenario_contract generic_scenario_formal generic_scenario_editor generic_scenario_build_proof generic_scenario_elastic_boundaries generic_scenario_tagged_replay)
    list(APPEND SVUT_OPTIONAL_GUI_TESTS generic_scenario_editor)
    list(APPEND SVUT_OPTIONAL_GUI_TESTS project_ir_studio project_ir_formal_ui project_tools_canonical)
    list(APPEND SVUT_OPTIONAL_PYTHON_TESTS e01_contract e01_entry_parity delivery_status_contract native_regress_defaults events_identity)
    list(APPEND SVUT_OPTIONAL_UNIX_TESTS e01_contract e01_entry_parity events_identity)
    list(APPEND SVUT_OPTIONAL_GUI_TESTS e01_entry_parity)
    add_executable(e01_stream_probe native/tests/e01/stream_probe.cpp)
    target_link_libraries(e01_stream_probe PRIVATE svut_sim)
    find_package(Python3 3.12 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME embedded_template_chunks COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/embedded_template_chunks.py"
            "${CMAKE_CURRENT_BINARY_DIR}/templates.inc" "${PROJECT_SOURCE_DIR}/native/templates")
        set_tests_properties(embedded_template_chunks PROPERTIES TIMEOUT 90)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Python3_Interpreter_FOUND)
        add_test(NAME formal_authority_provider_namespace COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/formal_authority_provider.py" $<TARGET_FILE:formal_authority_provider_test>)
        set_tests_properties(formal_authority_provider_namespace PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
    endif()
    if(Python3_Interpreter_FOUND)
        add_test(NAME offline_packaging COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/offline_packaging.py")
        add_test(NAME delivery_edition COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/edition_contract.py" $<TARGET_FILE:svut> "${SVUT_EDITION}")
        add_test(NAME offline_analysis COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/offline_analysis.py" $<TARGET_FILE:svut>)
        add_test(NAME protocol_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/protocol_contract.py" $<TARGET_FILE:svut>)
        set_tests_properties(protocol_contract PROPERTIES TIMEOUT 90)
        add_test(NAME on01_import_inspector COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/import_inspector.py" $<TARGET_FILE:svut>)
        set_tests_properties(on01_import_inspector PROPERTIES TIMEOUT 180)
    endif()
    if(Python3_Interpreter_FOUND)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(NAME script_golden_process COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/script_golden_process.py" $<TARGET_FILE:svut>)
            set_tests_properties(script_golden_process PROPERTIES TIMEOUT 240)
        endif()
        add_test(NAME timing_drag_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/timing_drag.py" $<TARGET_FILE:svut>)
        set_tests_properties(timing_drag_contract PROPERTIES TIMEOUT 120)
        add_test(NAME scenario_event_audit COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/scenario_event_audit.py" $<TARGET_FILE:svut>)
        set_tests_properties(scenario_event_audit PROPERTIES TIMEOUT 60)
        add_test(NAME auxiliary_protection COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/auxiliary_protection.py" $<TARGET_FILE:svut>)
        set_tests_properties(auxiliary_protection PROPERTIES TIMEOUT 90)
        add_test(NAME auxiliary_ir_integration COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/auxiliary_ir_integration.py" $<TARGET_FILE:svut>)
        set_tests_properties(auxiliary_ir_integration PROPERTIES TIMEOUT 90)
        add_test(NAME auxiliary_audit COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/auxiliary_audit.py" $<TARGET_FILE:svut>)
        set_tests_properties(auxiliary_audit PROPERTIES TIMEOUT 60)
        if(UNIX)
            add_test(NAME cache_explain_contract COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/native/tests/cache_explain.py" $<TARGET_FILE:svut>)
            set_tests_properties(cache_explain_contract PROPERTIES TIMEOUT 180)
        endif()
        find_program(SVUT_TCLSH tclsh)
        if(SVUT_TCLSH)
            add_test(NAME wave_jump_tcl COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/native/tests/wave_jump_tcl.py" $<TARGET_FILE:wave_jump_contract_test> "${SVUT_TCLSH}")
            set_tests_properties(wave_jump_tcl PROPERTIES TIMEOUT 60)
        endif()
        add_test(NAME project_ir_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/project_ir.py" $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv" --group-probe $<TARGET_FILE:group_graph_probe>)
        set_tests_properties(project_ir_contract PROPERTIES TIMEOUT 60)
        add_executable(parameter_variant_probe native/tests/parameter_variant_probe.cpp)
        target_link_libraries(parameter_variant_probe PRIVATE svut_core)
        add_dependencies(parameter_variant_probe svut)
        add_test(NAME parameter_variant_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/parameter_variant_contract.py" $<TARGET_FILE:svut> $<TARGET_FILE:parameter_variant_probe>)
        set_tests_properties(parameter_variant_contract PROPERTIES TIMEOUT 120)

        option(SVUT_CLASS_BENCH "Run the generated class bench with a class-capable Verilator" OFF)
        if(SVUT_CLASS_BENCH)
            find_program(SVUT_VERILATOR verilator REQUIRED)
            find_program(SVUT_VERILATOR_COVERAGE verilator_coverage)
            add_test(NAME protocol_lint COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/protocol_contract.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}")
            set_tests_properties(protocol_lint PROPERTIES TIMEOUT 180)
            if(SVUT_VERILATOR_COVERAGE)
                if(SVUT_EDITION STREQUAL "OPEN")
                    add_test(NAME protocol_actual COMMAND "${Python3_EXECUTABLE}" -B
                        "${PROJECT_SOURCE_DIR}/native/tests/protocol_contract.py" $<TARGET_FILE:svut>
                        "${SVUT_VERILATOR}" "${SVUT_VERILATOR_COVERAGE}")
                    set_tests_properties(protocol_actual PROPERTIES TIMEOUT 1200)
                endif()
                add_test(NAME code_coverage_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/code_coverage_contract.py" $<TARGET_FILE:svut>
                    "${SVUT_VERILATOR}" "${SVUT_VERILATOR_COVERAGE}")
                set_tests_properties(code_coverage_actual PROPERTIES TIMEOUT 360)
                add_test(NAME coverage_gap_code_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/coverage_gap_code_actual.py" $<TARGET_FILE:svut>
                    "${SVUT_VERILATOR}" "${SVUT_VERILATOR_COVERAGE}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w43-code-gap-evidence")
                set_tests_properties(coverage_gap_code_actual PROPERTIES TIMEOUT 1200)

            endif()

            add_test(NAME field_class COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/field_class_build.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}")
            set_tests_properties(field_class PROPERTIES TIMEOUT 300)
            add_test(NAME p08_class COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/p08_class.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                --evidence "${CMAKE_CURRENT_BINARY_DIR}/p08-class-evidence")
            set_tests_properties(p08_class PROPERTIES TIMEOUT 900)

        endif()
        execute_process(COMMAND "${Python3_EXECUTABLE}" -B -c "import pyslang"
            RESULT_VARIABLE SVUT_PROJECT_IR_SLANG_RESULT OUTPUT_QUIET ERROR_QUIET)
        if(SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
            set(project_ir_formal_args)
            if(SVUT_CLASS_BENCH)
                list(APPEND project_ir_formal_args --verilator "${SVUT_VERILATOR}")
            endif()
            add_test(NAME project_ir_formal COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/project_ir_formal.py" $<TARGET_FILE:svut>
                ${project_ir_formal_args} --evidence "${CMAKE_CURRENT_BINARY_DIR}/e06-formal.json")
            set_tests_properties(project_ir_formal PROPERTIES TIMEOUT 540)
        endif()
        add_test(NAME generic_scenario_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/generic_scenario_test.py" $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}")
        set_tests_properties(generic_scenario_contract PROPERTIES TIMEOUT 120)
        if(UNIX)
            add_test(NAME generic_scenario_build_proof COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/generic_scenario_build_proof.py" $<TARGET_FILE:svut>)
            set_tests_properties(generic_scenario_build_proof PROPERTIES TIMEOUT 180)
        endif()
        if(SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
            set(generic_scenario_args --static)
            if(SVUT_CLASS_BENCH)
                list(APPEND generic_scenario_args --verilator "${SVUT_VERILATOR}")
            endif()
            add_test(NAME generic_scenario_formal COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/generic_scenario_test.py" $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}"
                ${generic_scenario_args} --evidence "${CMAKE_CURRENT_BINARY_DIR}/s13-formal.json")
            set_tests_properties(generic_scenario_formal PROPERTIES TIMEOUT 1800)
            if(SVUT_CLASS_BENCH AND EXISTS "${PROJECT_SOURCE_DIR}/native/core/elastic_protocol.cpp")
                add_test(NAME generic_scenario_elastic_boundaries COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/generic_scenario_test.py" $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}"
                    --elastic-boundaries-only --verilator "${SVUT_VERILATOR}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/s13-elastic-boundaries.json")
                set_tests_properties(generic_scenario_elastic_boundaries PROPERTIES TIMEOUT 540)
                add_test(NAME generic_scenario_tagged_replay COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/generic_scenario_tagged.py" $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/s13-tagged-replay")
                set_tests_properties(generic_scenario_tagged_replay PROPERTIES TIMEOUT 540)
            endif()
        endif()
        add_test(NAME delivery_index COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/docs/delivery/status.py" --check)
        add_test(NAME delivery_status_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/roadmap_contract/status_contract.py")
        add_test(NAME gp03_registry_gate COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/tools/check_gp03_registry.py" --self-test-mutations)
        set_tests_properties(gp03_registry_gate PROPERTIES TIMEOUT 30)
        add_test(NAME p08_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/p08_protocol.py" $<TARGET_FILE:svut>)
        set_tests_properties(p08_contract PROPERTIES TIMEOUT 120)
        add_test(NAME native_regress_defaults COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/native_regress_defaults.py" $<TARGET_FILE:svut>)
        add_test(NAME audit_contract COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/audit_contract.py" $<TARGET_FILE:svut>)
        if(UNIX)
            add_test(NAME events_identity COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/events_identity.py" $<TARGET_FILE:svut>)
            set_tests_properties(events_identity PROPERTIES TIMEOUT 90)
            add_test(NAME e01_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/e01/contract.py" $<TARGET_FILE:svut> $<TARGET_FILE:e01_stream_probe>)
            set_tests_properties(e01_contract PROPERTIES TIMEOUT 180)
        endif()
        add_test(NAME manifest_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/manifest_contract.py" $<TARGET_FILE:svut>)
        add_test(NAME triage_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/triage_contract.py" $<TARGET_FILE:svut>)
        if(UNIX)
            add_test(NAME triage_history COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/triage_history.py" $<TARGET_FILE:svut>)
            set_tests_properties(triage_history PROPERTIES TIMEOUT 120)
        endif()
        add_test(NAME field_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/field_regression.py" $<TARGET_FILE:svut> --audit)
        add_test(NAME impact_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/impact_test.py" $<TARGET_FILE:svut>)
        add_test(NAME import_integration COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/import_integration.py" $<TARGET_FILE:svut>)
        add_test(NAME bind_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/bind_test.py" $<TARGET_FILE:svut>)
        add_test(NAME vectors_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/vectors_test.py" $<TARGET_FILE:svut>)
        add_test(NAME scenario_vectors COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/scenario_test.py" $<TARGET_FILE:svut> S01 S02 S03)
        add_test(NAME golden_vectors_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/golden_vectors_contract.py" $<TARGET_FILE:svut>)
        set_tests_properties(golden_vectors_contract PROPERTIES TIMEOUT 120)
        add_test(NAME sva_receipt_audit COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/sva_receipt_audit.py" $<TARGET_FILE:svut>)
        set_tests_properties(sva_receipt_audit PROPERTIES TIMEOUT 120)
        find_program(SVUT_IVERILOG iverilog)
        find_program(SVUT_VVP vvp)
        set(SVUT_E07_IVERILOG_NATIVE "" CACHE FILEPATH "Physical Icarus compiler, not wrapper (optional E07 tests)")
        set(SVUT_E07_IVL_BASE "" CACHE PATH "Explicit Icarus compiler component directory (optional E07 tests)")
        set(SVUT_E07_VVP_NATIVE "" CACHE FILEPATH "Physical Icarus runtime, not wrapper (optional E07 tests)")
        if(SVUT_E07_IVERILOG_NATIVE AND SVUT_E07_IVL_BASE AND SVUT_E07_VVP_NATIVE)
            add_test(NAME icarus_cache_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/icarus_cache_contract.py" $<TARGET_FILE:svut>
                "${SVUT_E07_IVERILOG_NATIVE}" "${SVUT_E07_IVL_BASE}" "${SVUT_E07_VVP_NATIVE}")
            set_tests_properties(icarus_cache_contract PROPERTIES TIMEOUT 120)
            add_test(NAME parameter_sweep_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/parameter_sweep_contract.py" $<TARGET_FILE:svut>
                "${SVUT_E07_IVERILOG_NATIVE}" "${SVUT_E07_VVP_NATIVE}" "${SVUT_E07_IVL_BASE}")
            set_tests_properties(parameter_sweep_contract PROPERTIES TIMEOUT 600)
        endif()

        if(SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME csr_control_pure_actual COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/csr_control_contract.py" $<TARGET_FILE:svut> "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(csr_control_pure_actual PROPERTIES TIMEOUT 240)
            add_executable(csr_behavior_evidence_actual_test native/tests/csr_behavior_evidence_actual.cpp)
            target_link_libraries(csr_behavior_evidence_actual_test PRIVATE svut_sim)
            add_test(NAME csr_behavior_pure_actual COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/csr_behavior_actual.py" $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w51-s11-pure"
                --proof-tool $<TARGET_FILE:csr_behavior_evidence_actual_test>)
            set_tests_properties(csr_behavior_pure_actual PROPERTIES TIMEOUT 600)

            if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
                add_test(NAME p06_id_order_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/p06_actual.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --iverilog "${SVUT_IVERILOG}" --vvp "${SVUT_VVP}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w51-p06")
                set_tests_properties(p06_id_order_actual PROPERTIES TIMEOUT 1800)
                add_test(NAME s12_burst_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/s12_actual.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/w51-s12")
                set_tests_properties(s12_burst_actual PROPERTIES TIMEOUT 1800)
                add_test(NAME p07_multiclock_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/p07_multiclock_contract.py" $<TARGET_FILE:svut>
                    --verilator "${SVUT_VERILATOR}" --iverilog "${SVUT_IVERILOG}" --vvp "${SVUT_VVP}"
                    --work "${CMAKE_CURRENT_BINARY_DIR}/w51-p07-actual")
                set_tests_properties(p07_multiclock_actual PROPERTIES TIMEOUT 1800 FIXTURES_SETUP W51P07Actual)
                add_test(NAME csr_behavior_classes_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/csr_behavior_actual.py" $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" --verilator "${SVUT_VERILATOR}" --classes-only
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/w51-s11-class")
                set_tests_properties(csr_behavior_classes_actual PROPERTIES TIMEOUT 1800)
                if(UNIX AND NOT APPLE)
                    add_test(NAME dpi_model_actual COMMAND "${Python3_EXECUTABLE}" -B
                        "${PROJECT_SOURCE_DIR}/native/tests/dpi_model_actual.py" $<TARGET_FILE:svut>
                        "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w51-f09" --ui-fixture "${CMAKE_CURRENT_BINARY_DIR}/f09-ui-fixture.json")
                    set_tests_properties(dpi_model_actual PROPERTIES TIMEOUT 1800 FIXTURES_SETUP W51F09Actual)
                    add_executable(dpi_model_proof_test native/tests/dpi_model_proof.cpp)
                    target_link_libraries(dpi_model_proof_test PRIVATE svut_sim)
                    add_test(NAME dpi_model_proof COMMAND dpi_model_proof_test "${CMAKE_CURRENT_BINARY_DIR}/f09-ui-fixture.json")
                    set_tests_properties(dpi_model_proof PROPERTIES TIMEOUT 120 FIXTURES_REQUIRED W51F09Actual)
                endif()
                add_test(NAME scenario_events_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/scenario_events_test.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/s05-actual-evidence" --ui-fixture "${CMAKE_CURRENT_BINARY_DIR}/s05-ui-fixture.json")
                set_tests_properties(scenario_events_actual PROPERTIES TIMEOUT 1200 FIXTURES_SETUP W33S05Actual)
                add_test(NAME coverage_funnel_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/coverage_funnel_actual.py" $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-evidence" --ui-fixture "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json")
                set_tests_properties(coverage_funnel_actual PROPERTIES TIMEOUT 1200 FIXTURES_SETUP W42CoverageActual)
                add_test(NAME coverage_funnel_extensions_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/coverage_funnel_extensions_actual.py" $<TARGET_FILE:svut>
                    "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-extension-evidence")
                set_tests_properties(coverage_funnel_extensions_actual PROPERTIES TIMEOUT 180 FIXTURES_REQUIRED W42CoverageActual)
                add_test(NAME coverage_gap_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/coverage_gap_actual.py" $<TARGET_FILE:svut>
                    "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w43-gap-evidence"
                    --fixture-index "${CMAKE_CURRENT_BINARY_DIR}/w43-gap-fixture.json")
                set_tests_properties(coverage_gap_actual PROPERTIES TIMEOUT 1200 FIXTURES_REQUIRED W42CoverageActual FIXTURES_SETUP W43GapActual)
                add_test(NAME ai_diagnosis_actual COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/ai_diagnosis_actual.py" $<TARGET_FILE:svut>
                    "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w52-m02")
                set_tests_properties(ai_diagnosis_actual PROPERTIES TIMEOUT 300 FIXTURES_REQUIRED W42CoverageActual)
                if(SVUT_VERILATOR_COVERAGE)
                    add_test(NAME ai_coverage_suggestions_actual COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/ai_coverage_suggestions_actual.py" $<TARGET_FILE:svut>
                        --functional-index "${CMAKE_CURRENT_BINARY_DIR}/w43-gap-fixture.json" --work "${CMAKE_CURRENT_BINARY_DIR}/w52-m04"
                        --verilator "${SVUT_VERILATOR}" --coverage-tool "${SVUT_VERILATOR_COVERAGE}" --ui-fixture "${CMAKE_CURRENT_BINARY_DIR}/w52-m04-ui-fixture.json")
                    set_tests_properties(ai_coverage_suggestions_actual PROPERTIES TIMEOUT 1800 FIXTURES_REQUIRED W43GapActual FIXTURES_SETUP W52M04Actual)
                endif()
                add_test(NAME coverage_merge_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/coverage_merge_actual.py" $<TARGET_FILE:svut>
                    "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w43-merge-evidence"
                    --full --verilator "${SVUT_VERILATOR}" --ui-fixture "${CMAKE_CURRENT_BINARY_DIR}/w43-merge-ui-fixture.json")
                set_tests_properties(coverage_merge_actual PROPERTIES TIMEOUT 1200 FIXTURES_REQUIRED W42CoverageActual FIXTURES_SETUP W43MergeActual)
                if(SVUT_E07_IVERILOG_NATIVE AND SVUT_E07_IVL_BASE AND SVUT_E07_VVP_NATIVE)
                    add_test(NAME coverage_merge_adapters COMMAND "${Python3_EXECUTABLE}" -B
                        "${PROJECT_SOURCE_DIR}/native/tests/coverage_merge_adapters.py" $<TARGET_FILE:svut>
                        "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json" "${SVUT_E07_IVERILOG_NATIVE}"
                        "${SVUT_E07_VVP_NATIVE}" "${SVUT_E07_IVL_BASE}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/w43-merge-adapters"
                        --fixed-evidence-root "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-fixed-evidence")
                    set_tests_properties(coverage_merge_adapters PROPERTIES TIMEOUT 1200 FIXTURES_REQUIRED "W42CoverageActual;W42FixedCoverageActual")
                endif()



                add_test(NAME coverage_funnel_fixed_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/coverage_funnel_fixed_actual.py" $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-fixed-evidence")
                set_tests_properties(coverage_funnel_fixed_actual PROPERTIES TIMEOUT 1200 FIXTURES_SETUP W42FixedCoverageActual)

                add_test(NAME evidence_bundle_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/evidence_bundle_actual.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/e05-actual-evidence")
                set_tests_properties(evidence_bundle_actual PROPERTIES TIMEOUT 1200)
                add_test(NAME scenario_shrink_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/scenario_shrink_actual.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/r04-actual-evidence")
                set_tests_properties(scenario_shrink_actual PROPERTIES TIMEOUT 1200 FIXTURES_SETUP W41R04Actual)
                add_test(NAME scenario_parallel_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/scenario_parallel_test.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/s07-actual-evidence")
                set_tests_properties(scenario_parallel_actual PROPERTIES TIMEOUT 1200)
                add_test(NAME timing_drag_runtime COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/timing_drag_runtime.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/p02-runtime-evidence")
                set_tests_properties(timing_drag_runtime PROPERTIES TIMEOUT 500)
                add_test(NAME script_golden_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/script_golden_actual.py" $<TARGET_FILE:svut>
                    "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/f11-actual-evidence"
                    --retain-fixture "${CMAKE_CURRENT_BINARY_DIR}/f11-ui-fixture.json")
                set_tests_properties(script_golden_actual PROPERTIES TIMEOUT 1200 FIXTURES_SETUP W32F11Actual)
                add_test(NAME csr_control_classes_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/csr_control_classes.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/p09-classes-evidence")
                set_tests_properties(csr_control_classes_actual PROPERTIES TIMEOUT 1000)
                add_test(NAME peripheral_responders_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/p10_responders.py" $<TARGET_FILE:svut>
                    --iverilog "${SVUT_IVERILOG}" --vvp "${SVUT_VVP}" --verilator "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/p10-actual.json")
                set_tests_properties(peripheral_responders_actual PROPERTIES TIMEOUT 1000)
            else()
                add_test(NAME peripheral_responders_pure COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/p10_responders.py" $<TARGET_FILE:svut>
                    --iverilog "${SVUT_IVERILOG}" --vvp "${SVUT_VVP}")
                set_tests_properties(peripheral_responders_pure PROPERTIES TIMEOUT 240)
            endif()
            add_test(NAME mini_wave_actual_vcd COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/mini_wave_actual_vcd.py" $<TARGET_FILE:mini_wave_contract_test>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${CMAKE_CURRENT_BINARY_DIR}/d10-actual-vcd")
            set_tests_properties(mini_wave_actual_vcd PROPERTIES TIMEOUT 180)
            add_test(NAME table_check_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/table_check.py" $<TARGET_FILE:svut> "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(table_check_contract PROPERTIES TIMEOUT 180)
            add_test(NAME backend_quick_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/backend_quick.py" $<TARGET_FILE:svut> "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(backend_quick_contract PROPERTIES TIMEOUT 180)
            add_test(NAME on01_backend_preflight COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/on01_backend_preflight.py" $<TARGET_FILE:svut> "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(on01_backend_preflight PROPERTIES TIMEOUT 90)
            if(UNIX)
                add_test(NAME formal_authority_physical COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/formal_authority_physical.py" $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" "${CMAKE_CURRENT_BINARY_DIR}/formal-authority-physical-evidence")
                set_tests_properties(formal_authority_physical PROPERTIES TIMEOUT 180)
                add_test(NAME triage_diagnostic_physical COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/triage_diagnostic_physical.py" $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/triage-diagnostic-physical-evidence")
                set_tests_properties(triage_diagnostic_physical PROPERTIES TIMEOUT 180)
                add_test(NAME regress_policy COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/regress_policy.py" $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}")
                set_tests_properties(regress_policy PROPERTIES TIMEOUT 180)
                add_test(NAME regress_bound_smoke COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/regress_bound_smoke.py" $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/regress-bound-smoke-evidence")
                set_tests_properties(regress_bound_smoke PROPERTIES TIMEOUT 180)
                if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
                    add_test(NAME regress_policy_mapped_authority COMMAND "${Python3_EXECUTABLE}" -B
                        "${PROJECT_SOURCE_DIR}/native/tests/private_authority_namespace.py" "${Python3_EXECUTABLE}" -B
                        "${PROJECT_SOURCE_DIR}/native/tests/regress_policy_authorized.py" $<TARGET_FILE:svut>
                        "${SVUT_IVERILOG}" "${SVUT_VVP}")
                    set_tests_properties(regress_policy_mapped_authority PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
                endif()
            endif()
            add_test(NAME blueprint_early_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/blueprint_contract.py" $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(blueprint_early_contract PROPERTIES TIMEOUT 240)
            if(SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
                add_test(NAME blueprint_full_contract COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/blueprint_full_contract.py" $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}")
                set_tests_properties(blueprint_full_contract PROPERTIES TIMEOUT 300)
            endif()
            add_test(NAME fixed_point_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/fixed_point_contract.py" $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(fixed_point_contract PROPERTIES TIMEOUT 300)
            add_test(NAME fixed_point_golden_binding COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/fixed_point_golden_binding.py" $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(fixed_point_golden_binding PROPERTIES TIMEOUT 180)
            if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
                add_test(NAME sva_rules_contract COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/sva_rules_contract.py" $<TARGET_FILE:svut>
                    --verilator "${SVUT_VERILATOR}" --iverilog "${SVUT_IVERILOG}" --vvp "${SVUT_VVP}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/f10-sva-contract.json")
                set_tests_properties(sva_rules_contract PROPERTIES TIMEOUT 600)
                add_test(NAME golden_vectors_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/golden_vectors_actual.py" $<TARGET_FILE:svut>
                    "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/f08-actual-evidence"
                    --key-drift-probe --retain-fixture "${CMAKE_CURRENT_BINARY_DIR}/f08-ui-fixture.json")
                set_tests_properties(golden_vectors_actual PROPERTIES TIMEOUT 1000 FIXTURES_SETUP W31F08Actual)
                add_test(NAME golden_vectors_fixed_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/golden_vectors_fixed_actual.py" $<TARGET_FILE:svut>
                    "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/f08-fixed-evidence")
                set_tests_properties(golden_vectors_fixed_actual PROPERTIES TIMEOUT 600)
                add_test(NAME golden_vectors_multibeat_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/golden_vectors_multibeat_actual.py" $<TARGET_FILE:svut>
                    "${PROJECT_SOURCE_DIR}" "${SVUT_VERILATOR}" --evidence "${CMAKE_CURRENT_BINARY_DIR}/f08-multi-evidence")
                set_tests_properties(golden_vectors_multibeat_actual PROPERTIES TIMEOUT 600)
            endif()

            add_test(NAME p08_fourstate COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/p08_fourstate.py" $<TARGET_FILE:svut>)
            set_tests_properties(p08_fourstate PROPERTIES TIMEOUT 120)
            set(obligation_args)
            if(SVUT_CLASS_BENCH)
                list(APPEND obligation_args --verilator "${SVUT_VERILATOR}")
            endif()
            add_test(NAME obligation_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/obligation_regression.py" $<TARGET_FILE:svut> ${obligation_args})
            set_tests_properties(obligation_contract PROPERTIES TIMEOUT 300)
            execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import pyslang"
                RESULT_VARIABLE SVUT_SLANG_RESULT OUTPUT_QUIET ERROR_QUIET)
            if(SVUT_SLANG_RESULT EQUAL 0)
                add_test(NAME observer_contract COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/observer_regression.py" $<TARGET_FILE:svut> --audit)
            endif()
            add_test(NAME flow_contract COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/flow_regression.py")
            add_test(NAME scenario_replay COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/scenario_test.py" $<TARGET_FILE:svut> S04)
            add_test(NAME fault_lab COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/fault_tests.py" -v)
        endif()
        add_test(NAME grouped_workbench COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/grouped_workbench.py" $<TARGET_FILE:svut> $<TARGET_FILE:group_graph_probe>)
        add_test(NAME simulation_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/simulation.py" $<TARGET_FILE:svut>)
        add_test(NAME workbench_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/workbench.py" $<TARGET_FILE:svut> $<TARGET_FILE:group_graph_probe>)
        add_test(NAME update_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/update.py" $<TARGET_FILE:svut>)
        add_test(NAME cutover COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/cutover.py" $<TARGET_FILE:svut>)
        add_test(NAME generation_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/generation.py" $<TARGET_FILE:svut>)
        add_test(NAME parser_edges COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/parser_edges.py" $<TARGET_FILE:parser_probe>)
        add_test(NAME parser_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/parser_parity.py" $<TARGET_FILE:parser_probe>)
        add_test(NAME model_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/parity.py" $<TARGET_FILE:model_probe>)
    endif()
endif()

option(SVUT_GUI "Build the Qt desktop workbench" OFF)
if(SVUT_GUI)
    find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Concurrent)
    add_library(svut_desktop STATIC
        native/gui/projects.cpp
        native/gui/group_review.cpp
        native/gui/workspace.cpp
        native/gui/task_workspace.cpp
        native/gui/hot_reverify.cpp
        native/gui/blueprint_panel.cpp
        native/gui/protocol_dialog.cpp
        native/gui/protocol_runs.cpp
        native/gui/quick_archive.cpp
        native/gui/table_receipt.cpp
        native/gui/result_summary.cpp
        native/gui/table_first_error.cpp
        native/gui/table_retest.cpp
        native/gui/validation_tools_panel.cpp
        native/gui/pages/conditions.cpp
        native/gui/pages/stimulus.cpp
        native/gui/studio.cpp
        native/gui/window.cpp
        native/gui/editor.cpp
        native/gui/case_form.cpp
        native/gui/rm_completion.cpp
        native/gui/project_io.cpp
        native/gui/review.cpp
        native/gui/diagnostics.cpp
        native/gui/event_evidence.cpp
        native/gui/evidence_bundle_panel.cpp
        native/gui/evidence_verify_dialog.cpp
        native/gui/ev01_evolution_dialog.cpp
        native/gui/ev02_rules_panel.cpp
        native/gui/ev03_regression_panel.cpp
        native/gui/ev04_behaviors_panel.cpp
        native/gui/ev05_source_panel.cpp
        native/gui/env_check_dialog.cpp
        native/gui/external_audit_dialog.cpp
        native/gui/scenario_coverage_panel.cpp
        native/gui/coverage_gap_panel.cpp
        native/gui/coverage_merge_panel.cpp
        native/gui/multiclock_panel.cpp
        native/gui/dpi_model_panel.cpp
        native/gui/ai_assist_panel.cpp
        native/gui/ai_diagnosis_panel.cpp native/gui/coverage_suggestions_panel.cpp native/gui/ai_draft_panel.cpp
        native/gui/code_coverage_panel.cpp
        native/gui/event_values.cpp
        native/gui/bitfield.cpp
        native/gui/event_timeline.cpp
        native/gui/mini_wave.cpp native/gui/wave_jump.cpp
        native/gui/run_summary.cpp
        native/gui/run_history.cpp
        native/gui/trust_hud.cpp
        native/gui/wave_context.cpp
        native/gui/backend_quick.cpp
        native/gui/table_check.cpp
        native/gui/reproduction.cpp
        native/gui/scenario_editor.cpp
        native/gui/scenario_wave.cpp native/gui/parameter_sweep.cpp native/gui/sequence_shrink.cpp
        native/gui/bulk_table.cpp
        native/gui/draft_trial_dialog.cpp
        native/gui/simulation.cpp)
    qt_add_resources(svut_desktop studio_icons
        PREFIX "/studio" BASE native/gui FILES native/gui/chevron.xpm native/gui/check.xpm)
    target_link_libraries(svut_desktop PUBLIC svut_sim Qt6::Widgets PRIVATE Qt6::Concurrent)
    qt_add_executable(svut_studio WIN32 native/gui/main.cpp)
    set_target_properties(svut_studio PROPERTIES OUTPUT_NAME "svut-studio")
    target_link_libraries(svut_studio PRIVATE svut_desktop)
    add_dependencies(svut_studio svut)
    install(TARGETS svut_studio RUNTIME DESTINATION bin)
    if(BUILD_TESTING)
        find_package(Qt6 REQUIRED COMPONENTS Test)
        add_executable(offline_analysis_ui_test native/tests/offline_analysis_ui.cpp)
        target_link_libraries(offline_analysis_ui_test PRIVATE svut_desktop)
        add_dependencies(offline_analysis_ui_test svut)
        add_test(NAME offline_analysis_ui COMMAND offline_analysis_ui_test)
        set_tests_properties(offline_analysis_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(protocol_workflow_ui_test native/tests/protocol_workflow_ui.cpp)
        target_link_libraries(protocol_workflow_ui_test PRIVATE svut_desktop)
        add_dependencies(protocol_workflow_ui_test svut)
        add_test(NAME protocol_import_ui COMMAND protocol_workflow_ui_test
            "${PROJECT_SOURCE_DIR}/examples/own_dut/rtl/rv2.v"
            "${PROJECT_SOURCE_DIR}/examples/own_dut/rm/rv2.sv" --temporary generate)
        set_tests_properties(protocol_import_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        add_test(NAME protocol_filelist_ui COMMAND protocol_workflow_ui_test
            "${PROJECT_SOURCE_DIR}/examples/own_dut/projects/apb.f"
            "${PROJECT_SOURCE_DIR}/examples/own_dut/projects/apb_checker.sv" --temporary generate)
        set_tests_properties(protocol_filelist_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        if(SVUT_EDITION STREQUAL "OPEN" AND Python3_Interpreter_FOUND AND SVUT_VERILATOR_COVERAGE AND SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME protocol_replay_ui COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/examples/own_dut/project_acceptance.py" --ui $<TARGET_FILE:protocol_workflow_ui_test>
                --only versions apb first_only both_x partial --jobs 1)
            set_tests_properties(protocol_replay_ui PROPERTIES TIMEOUT 1200)
            add_test(NAME protocol_composition_ui COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/examples/own_dut/ip_acceptance.py" --ui $<TARGET_FILE:protocol_workflow_ui_test>
                --only compose config_fill switchrm apb_swap axis_reset alias --jobs 1)
            set_tests_properties(protocol_composition_ui PROPERTIES TIMEOUT 1200)
        endif()
        add_executable(protocol_dialog_ui_test native/tests/protocol_dialog_ui.cpp)
        target_link_libraries(protocol_dialog_ui_test PRIVATE svut_desktop)
        add_dependencies(protocol_dialog_ui_test svut)
        add_test(NAME protocol_dialog_ui COMMAND protocol_dialog_ui_test "${PROJECT_SOURCE_DIR}/examples/own_dut")
        set_tests_properties(protocol_dialog_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        add_executable(gp02_audit_ui_test native/tests/gp02_audit_ui.cpp)
        target_link_libraries(gp02_audit_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(gp02_audit_ui_test svut)
        add_test(NAME gp02_audit_ui COMMAND gp02_audit_ui_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/gp02-evidence")
        set_tests_properties(gp02_audit_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        add_executable(event_timeline_ui_test native/tests/event_timeline_ui.cpp)
        target_link_libraries(event_timeline_ui_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME event_timeline_ui COMMAND event_timeline_ui_test)
        set_tests_properties(event_timeline_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_executable(event_timeline_paths_test native/tests/event_timeline_paths.cpp)
        target_link_libraries(event_timeline_paths_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(event_timeline_paths_test svut)
        add_test(NAME event_timeline_paths COMMAND event_timeline_paths_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(event_timeline_paths PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(wave_jump_ui_test native/tests/wave_jump_ui.cpp)
        target_link_libraries(wave_jump_ui_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME wave_jump_ui COMMAND wave_jump_ui_test)
        set_tests_properties(wave_jump_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(w22_paths_test native/tests/w22_paths.cpp)
        target_link_libraries(w22_paths_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(w22_paths_test svut)
        add_test(NAME w22_paths COMMAND w22_paths_test $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(w22_paths PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        add_executable(mini_wave_ui_test native/tests/mini_wave_ui.cpp)
        target_link_libraries(mini_wave_ui_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME mini_wave_ui COMMAND mini_wave_ui_test)
        set_tests_properties(mini_wave_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)



        add_executable(case_form_test native/tests/case_form.cpp)
        target_link_libraries(case_form_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(case_form_test svut)
        add_test(NAME case_form COMMAND case_form_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(case_form PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 35)
        add_executable(rm_completion_test native/tests/rm_completion.cpp)
        target_link_libraries(rm_completion_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME rm_completion COMMAND rm_completion_test)
        set_tests_properties(rm_completion PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 25)
        add_executable(condition_isolation_test native/tests/condition_isolation.cpp)
        target_link_libraries(condition_isolation_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME condition_isolation COMMAND condition_isolation_test)
        set_tests_properties(condition_isolation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
        add_executable(quick_config_test native/tests/quick_config.cpp)
        target_link_libraries(quick_config_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(quick_config_test svut)
        add_test(NAME quick_config COMMAND quick_config_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(quick_config PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 35)
        # Manual pixel-review fixture; not a production executable or a golden test.
        add_executable(visual_fixture EXCLUDE_FROM_ALL native/tests/visual_fixture.cpp)
        target_link_libraries(visual_fixture PRIVATE svut_desktop Qt6::Test)
        add_dependencies(visual_fixture svut)
        # Strict V2.1 baseline repros run explicitly until each stage is green.
        add_executable(v21_workflows EXCLUDE_FROM_ALL native/tests/v21_workflows.cpp)
        target_link_libraries(v21_workflows PRIVATE svut_desktop Qt6::Test)
        add_dependencies(v21_workflows svut)
        add_executable(stimulus_draft_test native/tests/stimulus_draft.cpp)
        target_link_libraries(stimulus_draft_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(stimulus_draft_test svut)
        if(NOT WIN32)
            add_test(NAME stimulus_draft COMMAND stimulus_draft_test $<TARGET_FILE:svut>
                "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv" "${CMAKE_BINARY_DIR}/stimulus-draft")
            set_tests_properties(stimulus_draft PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1" TIMEOUT 40)
        endif()
        add_executable(config_visual_test native/tests/config_visual.cpp)
        target_link_libraries(config_visual_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(config_visual_test svut)
        if(NOT WIN32)
            add_test(NAME config_visual COMMAND config_visual_test $<TARGET_FILE:svut>
                "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv" "${CMAKE_BINARY_DIR}/config-visual")
            set_tests_properties(config_visual PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1" TIMEOUT 35)
            foreach(stim_rows IN ITEMS 2 50)
                add_test(NAME stimulus_layout_${stim_rows} COMMAND config_visual_test $<TARGET_FILE:svut>
                    "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv" "${CMAKE_BINARY_DIR}/stimulus-layout-${stim_rows}")
                set_tests_properties(stimulus_layout_${stim_rows} PROPERTIES
                    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1;SVUT_S5_STIM_ROWS=${stim_rows}" TIMEOUT 35)
            endforeach()
        endif()
        add_executable(layout_test native/tests/layout.cpp)
        target_link_libraries(layout_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(layout_test svut)
        add_test(NAME studio_layout COMMAND layout_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(studio_layout PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_test(NAME timing_focus COMMAND layout_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv" --focus)
        set_tests_properties(timing_focus PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1" TIMEOUT 30)
        add_executable(layout_responsive_test native/tests/layout_responsive.cpp)
        target_link_libraries(layout_responsive_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(layout_responsive_test svut)
        add_test(NAME layout_responsive COMMAND layout_responsive_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv")
        set_tests_properties(layout_responsive PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1" TIMEOUT 45)
        add_executable(view_state_test native/tests/view_state.cpp)
        target_link_libraries(view_state_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(view_state_test svut)
        add_test(NAME view_state COMMAND view_state_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(view_state PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 40)
        add_executable(direct_file_conflict_ui_test native/tests/direct_file_conflict_ui.cpp)
        target_link_libraries(direct_file_conflict_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(direct_file_conflict_ui_test svut)
        add_test(NAME direct_file_conflict_ui COMMAND direct_file_conflict_ui_test "$<TARGET_FILE:svut>"
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(direct_file_conflict_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        add_executable(project_tools_test native/tests/project_tools.cpp)
        target_link_libraries(project_tools_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(project_tools_test svut)
        add_test(NAME project_tools COMMAND project_tools_test "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(project_tools PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(project_tools_canonical_test native/tests/project_tools_canonical.cpp)
        target_link_libraries(project_tools_canonical_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(project_tools_canonical_test svut)
        add_test(NAME project_tools_canonical COMMAND project_tools_canonical_test)
        set_tests_properties(project_tools_canonical PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        if(Python3_Interpreter_FOUND)
            if(SVUT_E07_IVERILOG_NATIVE AND SVUT_E07_IVL_BASE AND SVUT_E07_VVP_NATIVE)
                add_executable(parameter_sweep_ui_test native/tests/parameter_sweep_ui.cpp)
                target_link_libraries(parameter_sweep_ui_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(parameter_sweep_ui_test svut)
                add_test(NAME parameter_sweep_ui COMMAND parameter_sweep_ui_test
                    "${SVUT_E07_IVERILOG_NATIVE}" "${SVUT_E07_VVP_NATIVE}" "${SVUT_E07_IVL_BASE}")
                set_tests_properties(parameter_sweep_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
            endif()
            if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
                add_executable(sequence_shrink_ui_test native/tests/sequence_shrink_ui.cpp)
                target_link_libraries(sequence_shrink_ui_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(sequence_shrink_ui_test svut)
                add_test(NAME sequence_shrink_ui COMMAND sequence_shrink_ui_test $<TARGET_FILE:svut>
                    "${CMAKE_CURRENT_BINARY_DIR}/r04-actual-evidence/current.json")
                set_tests_properties(sequence_shrink_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240 FIXTURES_REQUIRED W41R04Actual)
            endif()
            add_executable(scenario_wave_ui_test native/tests/scenario_wave_ui.cpp)
            target_link_libraries(scenario_wave_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(scenario_wave_ui_test svut)
            add_test(NAME scenario_wave_ui COMMAND scenario_wave_ui_test $<TARGET_FILE:svut>)
            set_tests_properties(scenario_wave_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SVUT_S14_SHOTS=${CMAKE_CURRENT_BINARY_DIR}/s14-shots" TIMEOUT 180)
            add_executable(scenario_wave_contract_test native/tests/scenario_wave_contract.cpp)
            target_link_libraries(scenario_wave_contract_test PRIVATE svut_core)
            if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
                add_test(NAME scenario_wave_actual COMMAND "${Python3_EXECUTABLE}" -B
                    "${PROJECT_SOURCE_DIR}/native/tests/scenario_wave_actual.py" $<TARGET_FILE:svut>
                    $<TARGET_FILE:scenario_wave_contract_test> $<TARGET_FILE:scenario_wave_ui_test> "${SVUT_VERILATOR}"
                    --evidence "${CMAKE_CURRENT_BINARY_DIR}/s14-actual-evidence")
                set_tests_properties(scenario_wave_actual PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 600)
            endif()
            add_executable(bulk_table_ui_test native/tests/bulk_table_ui.cpp)
            target_link_libraries(bulk_table_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(bulk_table_ui_test svut)
            add_test(NAME bulk_table_ui COMMAND bulk_table_ui_test $<TARGET_FILE:svut> "${CMAKE_CURRENT_BINARY_DIR}/u03-shots")
            set_tests_properties(bulk_table_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            add_executable(scenario_events_ui_test native/tests/scenario_events_ui.cpp)
            target_link_libraries(scenario_events_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(scenario_events_ui_test svut)
            add_test(NAME scenario_events_ui COMMAND scenario_events_ui_test $<TARGET_FILE:svut>)
            set_tests_properties(scenario_events_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
            add_executable(timing_drag_ui_test native/tests/timing_drag_ui.cpp)
            target_link_libraries(timing_drag_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(timing_drag_ui_test svut)
            add_test(NAME timing_drag_ui COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/timing_drag.py" $<TARGET_FILE:svut>
                --ui $<TARGET_FILE:timing_drag_ui_test> --shots "${CMAKE_CURRENT_BINARY_DIR}/p02-shots")
            set_tests_properties(timing_drag_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            add_executable(script_golden_ui_test native/tests/script_golden_ui.cpp)
            target_link_libraries(script_golden_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(script_golden_ui_test svut)
            add_test(NAME script_golden_ui COMMAND script_golden_ui_test $<TARGET_FILE:svut> "${Python3_EXECUTABLE}")
            set_tests_properties(script_golden_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
            if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0 AND SVUT_IVERILOG AND SVUT_VVP)
                add_test(NAME script_golden_ui_actual COMMAND script_golden_ui_test $<TARGET_FILE:svut> "${Python3_EXECUTABLE}"
                    --f11-fixture "${CMAKE_CURRENT_BINARY_DIR}/f11-ui-fixture.json")
                set_tests_properties(script_golden_ui_actual PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240 FIXTURES_REQUIRED W32F11Actual)
            endif()
        endif()
        add_executable(auxiliary_ledger_test native/tests/auxiliary_ledger.cpp)
        target_link_libraries(auxiliary_ledger_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME auxiliary_ledger COMMAND auxiliary_ledger_test)
        set_tests_properties(auxiliary_ledger PROPERTIES TIMEOUT 60)
        add_executable(auxiliary_studio_test native/tests/auxiliary_studio.cpp)
        target_link_libraries(auxiliary_studio_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(auxiliary_studio_test svut)
        if(Python3_Interpreter_FOUND)
            add_test(NAME auxiliary_studio COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/auxiliary_ir_integration.py" $<TARGET_FILE:svut> $<TARGET_FILE:auxiliary_studio_test> "${CMAKE_CURRENT_BINARY_DIR}/auxiliary-studio-evidence")
            set_tests_properties(auxiliary_studio PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        endif()
        add_executable(auxiliary_form_ui_test native/tests/auxiliary_form_ui.cpp)
        target_include_directories(auxiliary_form_ui_test PRIVATE native)
        target_link_libraries(auxiliary_form_ui_test PRIVATE Qt6::Widgets Qt6::Test)
        add_test(NAME auxiliary_form_ui COMMAND auxiliary_form_ui_test)
        add_executable(burst_form_ui_test native/tests/burst_form_ui.cpp)
        target_include_directories(burst_form_ui_test PRIVATE native)
        target_link_libraries(burst_form_ui_test PRIVATE Qt6::Widgets Qt6::Test)
        add_test(NAME burst_form_ui COMMAND burst_form_ui_test)
        set_tests_properties(burst_form_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        add_executable(s12_studio_ui_test native/tests/s12_studio_ui.cpp)
        target_link_libraries(s12_studio_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(s12_studio_ui_test svut)
        add_test(NAME s12_studio_ui COMMAND s12_studio_ui_test)
        set_tests_properties(s12_studio_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        set_tests_properties(auxiliary_form_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_executable(multiclock_ui_test native/tests/multiclock_ui.cpp)
        target_link_libraries(multiclock_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(multiclock_ui_test svut)
        add_executable(dpi_model_panel_ui_test native/tests/dpi_model_panel_ui.cpp)
        target_link_libraries(dpi_model_panel_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(dpi_model_panel_ui_test svut)
        if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0 AND SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME multiclock_ui COMMAND multiclock_ui_test "${CMAKE_CURRENT_BINARY_DIR}/w51-p07-actual")
            set_tests_properties(multiclock_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W51P07Actual)
            if(UNIX AND NOT APPLE)
                add_test(NAME dpi_model_panel_ui COMMAND dpi_model_panel_ui_test $<TARGET_FILE:svut> "${CMAKE_CURRENT_BINARY_DIR}/f09-ui-fixture.json")
                set_tests_properties(dpi_model_panel_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W51F09Actual)
            endif()
        endif()
        add_executable(p06_form_ui_test native/tests/p06_form_ui.cpp)
        target_link_libraries(p06_form_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(p06_form_ui_test svut)
        add_test(NAME p06_form_ui COMMAND p06_form_ui_test $<TARGET_FILE:svut>)
        set_tests_properties(p06_form_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        add_executable(p08_studio_test native/tests/p08_studio.cpp)
        target_link_libraries(p08_studio_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(p08_studio_test svut)
        add_test(NAME p08_studio_untagged COMMAND p08_studio_test ordered_untagged)
        add_test(NAME p08_studio_tagged COMMAND p08_studio_test ordered_tagged)
        set_tests_properties(p08_studio_untagged p08_studio_tagged PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(event_values_ui_test native/tests/event_values_ui.cpp)
        target_link_libraries(event_values_ui_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME event_values_ui COMMAND event_values_ui_test
            "${PROJECT_SOURCE_DIR}/native/tests/fixtures/event_v2/tagged_replay.txt")
        set_tests_properties(event_values_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_executable(action_routes_test native/tests/action_routes.cpp)
        target_include_directories(action_routes_test PRIVATE native)
        target_link_libraries(action_routes_test PRIVATE Qt6::Core)
        add_test(NAME action_routes COMMAND action_routes_test "${PROJECT_SOURCE_DIR}/docs/delivery/v3/routes.psv")
        set_tests_properties(action_routes PROPERTIES TIMEOUT 30)
        add_executable(gp03_gui_gate_test native/tests/gp03_gui_gate.cpp)
        target_link_libraries(gp03_gui_gate_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(gp03_gui_gate_test svut)
        add_test(NAME gp03_gui_gate COMMAND gp03_gui_gate_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv"
            --dump-inventory "${CMAKE_CURRENT_BINARY_DIR}/gp03-live-inventory.json")
        set_tests_properties(gp03_gui_gate PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 FIXTURES_SETUP GP03LiveInventory)
        if(Python3_Interpreter_FOUND)
            add_test(NAME gp03_live_registry_parity COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/tools/check_gp03_registry.py"
                --live-inventory "${CMAKE_CURRENT_BINARY_DIR}/gp03-live-inventory.json"
                --self-test-mutations)
            set_tests_properties(gp03_live_registry_parity PROPERTIES TIMEOUT 30 FIXTURES_REQUIRED GP03LiveInventory)
        endif()
        add_executable(ev01_evolution_ui_test native/tests/ev01_evolution_ui.cpp)
        target_link_libraries(ev01_evolution_ui_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME ev01_evolution_ui COMMAND ev01_evolution_ui_test)
        set_tests_properties(ev01_evolution_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        if(SVUT_IVERILOG AND SVUT_VVP)
            add_executable(ev02_rules_ui_test native/tests/ev02_rules_ui.cpp)
            target_link_libraries(ev02_rules_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(ev02_rules_ui_test svut)
            add_test(NAME ev02_rules_ui COMMAND ev02_rules_ui_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
            set_tests_properties(ev02_rules_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            add_executable(ev03_shrink_selective_ui_test native/tests/ev03_shrink_selective_ui.cpp)
            target_link_libraries(ev03_shrink_selective_ui_test PRIVATE svut_desktop Qt6::Test)
            add_test(NAME ev03_shrink_selective_ui COMMAND ev03_shrink_selective_ui_test
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
            set_tests_properties(ev03_shrink_selective_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            add_executable(ev04_behaviors_ui_test native/tests/ev04_behaviors_ui.cpp)
            target_link_libraries(ev04_behaviors_ui_test PRIVATE svut_desktop Qt6::Test)
            add_test(NAME ev04_behaviors_ui COMMAND ev04_behaviors_ui_test
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
            set_tests_properties(ev04_behaviors_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        endif()
        if(UNIX)
            add_executable(ev05_wave_source_ui_test native/tests/ev05_wave_source_ui.cpp)
            target_link_libraries(ev05_wave_source_ui_test PRIVATE svut_desktop Qt6::Test)
            add_test(NAME ev05_wave_source_ui COMMAND ev05_wave_source_ui_test
                "${CMAKE_CURRENT_BINARY_DIR}/ev05-wave-bench.json")
            set_tests_properties(ev05_wave_source_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            if(SVUT_IVERILOG AND SVUT_VVP)
                add_executable(ev06_env_stability_ui_test native/tests/ev06_env_stability_ui.cpp)
                target_link_libraries(ev06_env_stability_ui_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(ev06_env_stability_ui_test svut svut_studio)
                add_test(NAME ev06_env_stability_ui COMMAND ev06_env_stability_ui_test
                    "${CMAKE_CURRENT_BINARY_DIR}"
                    "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv"
                    "${CMAKE_CURRENT_BINARY_DIR}/ev06-packaging-report.json")
                set_tests_properties(ev06_env_stability_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
            endif()
        endif()
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            add_executable(ux01_action_contract_test native/tests/ux01_action_contract.cpp)
            target_link_libraries(ux01_action_contract_test PRIVATE svut_desktop Qt6::Test)
            target_compile_definitions(ux01_action_contract_test PRIVATE SVUT_UX01_PROCESS_WRAP=1)
            target_link_options(ux01_action_contract_test PRIVATE
                -Wl,--wrap=_ZN8QProcess5startE6QFlagsIN13QIODeviceBase12OpenModeFlagEE
                -Wl,--wrap=_ZN8QProcess5startERK7QStringRK5QListIS0_E6QFlagsIN13QIODeviceBase12OpenModeFlagEE
                -Wl,--wrap=_ZN8QProcess13startDetachedEPx
                -Wl,--wrap=_ZN8QProcess13startDetachedERK7QStringRK5QListIS0_ES2_Px
                -Wl,--wrap=fork -Wl,--wrap=execv -Wl,--wrap=execve
                -Wl,--wrap=posix_spawn -Wl,--wrap=posix_spawnp)
            add_dependencies(ux01_action_contract_test svut)
            add_test(NAME ux01_action_contract COMMAND ux01_action_contract_test "$<TARGET_FILE:svut>"
                "${PROJECT_SOURCE_DIR}/examples/increment.sv" "${PROJECT_SOURCE_DIR}/docs/delivery/v3/routes.psv")
            set_tests_properties(ux01_action_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
            add_executable(ux02_navigation_contract_test native/tests/ux02_navigation_contract.cpp)
            target_link_libraries(ux02_navigation_contract_test PRIVATE svut_desktop Qt6::Test)
            target_compile_definitions(ux02_navigation_contract_test PRIVATE SVUT_UX02_OBSERVERS=1)
            target_link_options(ux02_navigation_contract_test PRIVATE
                -Wl,--wrap=_ZN8QProcess5startE6QFlagsIN13QIODeviceBase12OpenModeFlagEE
                -Wl,--wrap=_ZN8QProcess5startERK7QStringRK5QListIS0_E6QFlagsIN13QIODeviceBase12OpenModeFlagEE
                -Wl,--wrap=_ZN8QProcess13startDetachedEPx
                -Wl,--wrap=_ZN8QProcess13startDetachedERK7QStringRK5QListIS0_ES2_Px
                -Wl,--wrap=fork -Wl,--wrap=execv -Wl,--wrap=execve
                -Wl,--wrap=posix_spawn -Wl,--wrap=posix_spawnp
                -Wl,--wrap=_ZN11QThreadPool5startEP9QRunnablei)
            add_dependencies(ux02_navigation_contract_test svut)
            add_test(NAME ux02_navigation_contract COMMAND ux02_navigation_contract_test "$<TARGET_FILE:svut>"
                "${PROJECT_SOURCE_DIR}/examples/increment.sv")
            set_tests_properties(ux02_navigation_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
            if(SVUT_IVERILOG AND SVUT_VVP)
                add_executable(ux03_overview_contract_test native/tests/ux03_overview_contract.cpp)
                target_link_libraries(ux03_overview_contract_test PRIVATE svut_desktop Qt6::Test)
                target_compile_definitions(ux03_overview_contract_test PRIVATE SVUT_UX03_OBSERVERS=1)
                target_link_options(ux03_overview_contract_test PRIVATE
                    -Wl,--wrap=_ZN8QProcess5startE6QFlagsIN13QIODeviceBase12OpenModeFlagEE
                    -Wl,--wrap=_ZN8QProcess5startERK7QStringRK5QListIS0_E6QFlagsIN13QIODeviceBase12OpenModeFlagEE
                    -Wl,--wrap=_ZN8QProcess13startDetachedEPx
                    -Wl,--wrap=_ZN8QProcess13startDetachedERK7QStringRK5QListIS0_ES2_Px
                    -Wl,--wrap=fork -Wl,--wrap=execv -Wl,--wrap=execve
                    -Wl,--wrap=posix_spawn -Wl,--wrap=posix_spawnp
                    -Wl,--wrap=_ZN11QThreadPool5startEP9QRunnablei)
                add_dependencies(ux03_overview_contract_test svut)
                add_test(NAME ux03_overview_contract COMMAND ux03_overview_contract_test "$<TARGET_FILE:svut>"
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/examples/increment.sv"
                    "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
                set_tests_properties(ux03_overview_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 600)
            endif()
        endif()
        if(UNIX)
            add_executable(run_primary_budget_test native/tests/run_primary_budget.cpp)
            target_link_libraries(run_primary_budget_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(run_primary_budget_test svut)
            add_test(NAME run_primary_budget COMMAND run_primary_budget_test "$<TARGET_FILE:svut>"
                "${PROJECT_SOURCE_DIR}/examples/increment.sv")
            set_tests_properties(run_primary_budget PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
        endif()
        add_executable(task_workspace_zones_test native/tests/task_workspace_zones.cpp)
        target_link_libraries(task_workspace_zones_test PRIVATE svut_desktop Qt6::Widgets)
        add_test(NAME task_workspace_zones COMMAND task_workspace_zones_test)
        set_tests_properties(task_workspace_zones PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_executable(task_workspace_ui_test native/tests/task_workspace_ui.cpp)
        target_link_libraries(task_workspace_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(task_workspace_ui_test svut)
        add_test(NAME task_workspace_ui COMMAND task_workspace_ui_test "$<TARGET_FILE:svut>"
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(task_workspace_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 80)
        add_executable(bitfield_ui_test native/tests/bitfield_ui.cpp)
        target_link_libraries(bitfield_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(bitfield_ui_test svut)
        add_test(NAME bitfield_ui COMMAND bitfield_ui_test "$<TARGET_FILE:svut>"
            "${PROJECT_SOURCE_DIR}/native/tests/fixtures/event_v2/tagged_replay.txt")
        set_tests_properties(bitfield_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        if(UNIX AND Python3_Interpreter_FOUND)
            add_executable(e01_ledger_probe native/tests/e01/ledger_probe.cpp)
            target_compile_definitions(e01_ledger_probe PRIVATE SVUT_QA_RESULT=1)
            target_link_libraries(e01_ledger_probe PRIVATE svut_desktop)
            add_executable(e01_contradiction_probe native/tests/e01/contradiction_probe.cpp)
            target_link_libraries(e01_contradiction_probe PRIVATE svut_desktop)
            add_test(NAME e01_entry_parity COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/e01/entry.py" $<TARGET_FILE:svut>
                $<TARGET_FILE:e01_ledger_probe> $<TARGET_FILE:e01_contradiction_probe>)
            set_tests_properties(e01_entry_parity PROPERTIES TIMEOUT 180)
        endif()
        add_executable(regress_policy_ledger_test native/tests/regress_policy_ledger.cpp)
        target_link_libraries(regress_policy_ledger_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME regress_policy_ledger COMMAND regress_policy_ledger_test)
        set_tests_properties(regress_policy_ledger PROPERTIES TIMEOUT 90)
        add_executable(regress_policy_mixed_ui_test native/tests/regress_policy_mixed_ui.cpp)
        target_link_libraries(regress_policy_mixed_ui_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME regress_policy_mixed_ui COMMAND regress_policy_mixed_ui_test)
        set_tests_properties(regress_policy_mixed_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SVUT_ON03_MIXED_UI_SHOTS=${CMAKE_CURRENT_BINARY_DIR}/on03-mixed-ui-evidence" TIMEOUT 90)
        add_executable(run_summary_test native/tests/run_summary.cpp)
        target_link_libraries(run_summary_test PRIVATE svut_desktop)
        add_test(NAME run_summary COMMAND run_summary_test)
        set_tests_properties(run_summary PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_executable(run_history_test native/tests/run_history.cpp)
        target_link_libraries(run_history_test PRIVATE svut_desktop)
        add_test(NAME run_history COMMAND run_history_test)
        if(UNIX)
            add_executable(draft_trial_ui_test native/tests/draft_trial_ui.cpp)
            target_link_libraries(draft_trial_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(draft_trial_ui_test svut)
            add_test(NAME draft_trial_ui COMMAND draft_trial_ui_test $<TARGET_FILE:svut>
                "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv")
            set_tests_properties(draft_trial_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        endif()
        add_executable(scenario_editor_test native/tests/scenario_editor.cpp)
        target_link_libraries(scenario_editor_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(scenario_editor_test svut)
        add_test(NAME scenario_editor COMMAND scenario_editor_test $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}")
        set_tests_properties(scenario_editor PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(generic_scenario_editor_test native/tests/generic_scenario_editor.cpp)
        target_link_libraries(generic_scenario_editor_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(generic_scenario_editor_test svut)
        add_test(NAME generic_scenario_editor COMMAND generic_scenario_editor_test $<TARGET_FILE:svut>)
        set_tests_properties(generic_scenario_editor PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
        if(UNIX AND SVUT_IVERILOG AND SVUT_VVP)
            add_executable(hot_reverify_test native/tests/hot_reverify.cpp)
            target_link_libraries(hot_reverify_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(hot_reverify_test svut)
            add_test(NAME hot_reverify COMMAND hot_reverify_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(hot_reverify PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            add_executable(hot_diagnostic_cap_test native/tests/hot_diagnostic_cap.cpp)
            target_link_libraries(hot_diagnostic_cap_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(hot_diagnostic_cap_test svut)
            add_test(NAME hot_diagnostic_cap COMMAND hot_diagnostic_cap_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(hot_diagnostic_cap PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        endif()
        if(SVUT_IVERILOG AND SVUT_VVP)
            add_executable(blueprint_early_ui_test native/tests/blueprint_ui.cpp)
            target_link_libraries(blueprint_early_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(blueprint_early_ui_test svut)
            add_test(NAME blueprint_early_ui COMMAND blueprint_early_ui_test "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(blueprint_early_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
            add_executable(validation_tools_ui_test native/tests/validation_tools_ui.cpp)
            target_link_libraries(validation_tools_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(validation_tools_ui_test svut)
            add_test(NAME validation_tools_ui COMMAND validation_tools_ui_test $<TARGET_FILE:svut>)
            set_tests_properties(validation_tools_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
                add_test(NAME validation_tools_ui_actual_s05 COMMAND validation_tools_ui_test $<TARGET_FILE:svut>
                    --s05-fixture "${CMAKE_CURRENT_BINARY_DIR}/s05-ui-fixture.json")
                set_tests_properties(validation_tools_ui_actual_s05 PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
                    TIMEOUT 120 FIXTURES_REQUIRED W33S05Actual)
                add_test(NAME validation_tools_ui_actual_f08 COMMAND validation_tools_ui_test $<TARGET_FILE:svut>
                    --f08-fixture "${CMAKE_CURRENT_BINARY_DIR}/f08-ui-fixture.json")
                set_tests_properties(validation_tools_ui_actual_f08 PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
                    TIMEOUT 120 FIXTURES_REQUIRED W31F08Actual)
            endif()
        endif()
        if(Python3_Interpreter_FOUND AND SVUT_IVERILOG AND SVUT_VVP)
            add_executable(table_check_ui_test native/tests/table_check_ui.cpp)
            target_link_libraries(table_check_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(table_check_ui_test svut)
            add_test(NAME table_check_ui COMMAND table_check_ui_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
            set_tests_properties(table_check_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            add_executable(on05_table_ui_test native/tests/on05_table_ui.cpp)
            target_link_libraries(on05_table_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(on05_table_ui_test svut)
            add_test(NAME on05_table_ui COMMAND on05_table_ui_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
            set_tests_properties(on05_table_ui PROPERTIES ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;SVUT_ON05_TABLE_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/on05-table-evidence" TIMEOUT 240)
            foreach(on04_target IN ITEMS on04_receipt on04_f2_ui_contract)
                add_executable(${on04_target}_test native/tests/${on04_target}.cpp)
                target_link_libraries(${on04_target}_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(${on04_target}_test svut)
            endforeach()
            add_test(NAME on04_receipt COMMAND on04_receipt_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
            add_test(NAME on04_f2_ui_contract COMMAND on04_f2_ui_contract_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
            set_tests_properties(on04_receipt PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
            set_tests_properties(on04_f2_ui_contract PROPERTIES ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;SVUT_ON04_F2_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/on04-f2-evidence" TIMEOUT 300)
            if(UNIX)
                foreach(target IN ITEMS gp01_verify_ui on05_f4_ui)
                    add_executable(${target}_test native/tests/${target}.cpp)
                    target_link_libraries(${target}_test PRIVATE svut_desktop Qt6::Test)
                    add_dependencies(${target}_test svut)
                endforeach()
                add_test(NAME gp01_verify_ui COMMAND gp01_verify_ui_test $<TARGET_FILE:svut>
                    "${Python3_EXECUTABLE}" "${SVUT_IVERILOG}" "${SVUT_VVP}"
                    "${PROJECT_SOURCE_DIR}/docs/delivery/v3/evidence/UX00/UX00-02/f4_fixture.py")
                set_tests_properties(gp01_verify_ui PROPERTIES ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;SVUT_GP01_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/gp01-evidence" TIMEOUT 240)
                add_test(NAME on05_f4_ui COMMAND on05_f4_ui_test $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on05")
                set_tests_properties(on05_f4_ui PROPERTIES ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;SVUT_ON05_F4_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/on05-f4-evidence" TIMEOUT 240)
                add_executable(on04_example_error_test native/tests/on04_example_error.cpp)
                target_link_libraries(on04_example_error_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(on04_example_error_test svut)
                add_test(NAME on04_example_error COMMAND on04_example_error_test $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}")
                set_tests_properties(on04_example_error PROPERTIES ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;SVUT_ON04_EXAMPLE_ERROR_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/on04-example-error-evidence" TIMEOUT 120)
                add_executable(on04_runtime_error_test native/tests/on04_runtime_error.cpp)
                target_link_libraries(on04_runtime_error_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(on04_runtime_error_test svut)
                add_test(NAME on04_runtime_error COMMAND on04_runtime_error_test $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}")
                set_tests_properties(on04_runtime_error PROPERTIES ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;SVUT_ON04_RUNTIME_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/on04-runtime-evidence" TIMEOUT 180)
                add_executable(on04_link_replacement_test native/tests/on04_link_replacement.cpp)
                target_link_libraries(on04_link_replacement_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(on04_link_replacement_test svut)
                add_test(NAME on04_link_replacement COMMAND on04_link_replacement_test $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}")
                set_tests_properties(on04_link_replacement PROPERTIES ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;SVUT_ON04_LINK_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/on04-link-evidence" TIMEOUT 90)
                add_executable(on04_table_error_test native/tests/on04_table_error.cpp)
                target_link_libraries(on04_table_error_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(on04_table_error_test svut)
                add_test(NAME on04_table_error COMMAND on04_table_error_test $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
                set_tests_properties(on04_table_error PROPERTIES ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;SVUT_ON04_TABLE_ERROR_EVIDENCE=${CMAKE_CURRENT_BINARY_DIR}/on04-table-error-evidence" TIMEOUT 150)
                add_executable(on02_negative_ui_contract_test native/tests/on02_negative_ui_contract.cpp)
                target_link_libraries(on02_negative_ui_contract_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(on02_negative_ui_contract_test svut)
                add_test(NAME on02_negative_ui_contract COMMAND on02_negative_ui_contract_test $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
                set_tests_properties(on02_negative_ui_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SVUT_ON02_NEGATIVE_SHOTS=${CMAKE_CURRENT_BINARY_DIR}/on02-negative-evidence" TIMEOUT 180)
                add_executable(on02_table_tool_repair_test native/tests/on02_table_tool_repair.cpp)
                target_link_libraries(on02_table_tool_repair_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(on02_table_tool_repair_test svut)
                add_test(NAME on02_table_tool_repair COMMAND on02_table_tool_repair_test $<TARGET_FILE:svut>
                    "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02")
                set_tests_properties(on02_table_tool_repair PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
                add_executable(on03_gui_policy_contract_test native/tests/on03_gui_policy_contract.cpp)
                target_link_libraries(on03_gui_policy_contract_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(on03_gui_policy_contract_test svut)
                add_test(NAME on03_gui_policy_contract COMMAND on03_gui_policy_contract_test $<TARGET_FILE:svut>
                    "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv" "${SVUT_IVERILOG}" "${SVUT_VVP}")
                set_tests_properties(on03_gui_policy_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SVUT_ON03_QA_SHOTS=${CMAKE_CURRENT_BINARY_DIR}/on03-gui-policy-evidence" TIMEOUT 600)
            endif()
            add_executable(backend_quick_ui_test native/tests/backend_quick_ui.cpp)
            target_link_libraries(backend_quick_ui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(backend_quick_ui_test svut)
            add_test(NAME backend_quick_ui COMMAND backend_quick_ui_test $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv")
            set_tests_properties(backend_quick_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
            add_test(NAME backend_quick_studio_parity COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/backend_quick.py" $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" $<TARGET_FILE:svut_studio>)
            set_tests_properties(backend_quick_studio_parity PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
            add_test(NAME editor_replay COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/editor_replay.py" $<TARGET_FILE:scenario_editor_test>
                $<TARGET_FILE:svut> "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(editor_replay PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        endif()
        if(Python3_Interpreter_FOUND)
            add_test(NAME project_ir_studio COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/project_ir.py" $<TARGET_FILE:svut>
                "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv" --studio $<TARGET_FILE:svut_studio>
                --group-probe $<TARGET_FILE:group_graph_probe>)
            set_tests_properties(project_ir_studio PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
        endif()
        add_executable(project_ir_timing_ui_test native/tests/project_ir_timing_ui.cpp)
        target_link_libraries(project_ir_timing_ui_test PRIVATE svut_desktop Qt6::Test)
        if(Python3_Interpreter_FOUND AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0)
            add_test(NAME project_ir_formal_ui COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/project_ir_formal.py" $<TARGET_FILE:svut>
                --studio $<TARGET_FILE:svut_studio> --timing-probe $<TARGET_FILE:project_ir_timing_ui_test>
                --evidence "${CMAKE_CURRENT_BINARY_DIR}/e06-formal-ui.json"
                --screenshot "${CMAKE_CURRENT_BINARY_DIR}/e06-timing.png")
            set_tests_properties(project_ir_formal_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        endif()
        add_executable(timing_preview_test native/tests/timing_preview.cpp)
        target_link_libraries(timing_preview_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME timing_preview COMMAND timing_preview_test)
        set_tests_properties(timing_preview PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
        if(UNIX)
            add_executable(triage_studio_test native/tests/triage_ui.cpp)
            target_link_libraries(triage_studio_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(triage_studio_test svut)
            foreach(scene sparse large tamper)
                add_test(NAME triage_studio_${scene} COMMAND triage_studio_test $<TARGET_FILE:svut>
                    "${PROJECT_SOURCE_DIR}/examples/increment.sv" ${scene})
                set_tests_properties(triage_studio_${scene} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 1000)
            endforeach()
        endif()
        if(UNIX AND Python3_Interpreter_FOUND)
            add_executable(evidence_bundle_panel_test native/tests/evidence_bundle_panel.cpp)
            target_link_libraries(evidence_bundle_panel_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(evidence_bundle_panel_test svut)
            add_test(NAME evidence_bundle_panel COMMAND evidence_bundle_panel_test $<TARGET_FILE:svut> "${Python3_EXECUTABLE}")
            set_tests_properties(evidence_bundle_panel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        endif()
        add_executable(code_coverage_ui_test native/tests/code_coverage_ui.cpp)
        target_link_libraries(code_coverage_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(code_coverage_ui_test svut)
        add_test(NAME code_coverage_ui COMMAND code_coverage_ui_test)
        set_tests_properties(code_coverage_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
        add_executable(ux04_bulk_contract_test native/tests/ux04_bulk_contract.cpp)
        target_link_libraries(ux04_bulk_contract_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(ux04_bulk_contract_test svut)
        add_test(NAME ux04_bulk_contract COMMAND ux04_bulk_contract_test $<TARGET_FILE:svut>)
        set_tests_properties(ux04_bulk_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        add_executable(on01_import_ui_test native/tests/on01_import_ui.cpp)
        target_link_libraries(on01_import_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(on01_import_ui_test svut)
        add_test(NAME on01_import_ui COMMAND on01_import_ui_test "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02"
            "${CMAKE_CURRENT_BINARY_DIR}/on01-import-evidence")
        set_tests_properties(on01_import_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
        if(UNIX)
            add_test(NAME on01_import_readonly_ui COMMAND on01_import_ui_test "${PROJECT_SOURCE_DIR}/native/tests/fixtures/on02"
                "${CMAKE_CURRENT_BINARY_DIR}/on01-import-readonly-evidence" --readonly)
            set_tests_properties(on01_import_readonly_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 SKIP_RETURN_CODE 77)
        endif()
        if(UNIX AND SVUT_IVERILOG AND SVUT_VVP)
            add_executable(on01_missing_tools_contract_test native/tests/on01_missing_tools_contract.cpp)
            target_link_libraries(on01_missing_tools_contract_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(on01_missing_tools_contract_test svut)
            add_test(NAME on01_missing_tools_contract COMMAND on01_missing_tools_contract_test "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(on01_missing_tools_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SVUT_ON01_TOOLS_SHOTS=${CMAKE_CURRENT_BINARY_DIR}/on01-missing-tools-evidence" TIMEOUT 180)
        endif()
        add_executable(u02_screen_probe native/tests/u02_screen_probe.cpp)
        target_link_libraries(u02_screen_probe PRIVATE Qt6::Widgets Qt6::Test)
        if(UNIX AND Python3_Interpreter_FOUND AND SVUT_IVERILOG AND SVUT_VVP)
            add_executable(ux04_keyboard_contract_test native/tests/ux04_keyboard_contract.cpp)
            target_link_libraries(ux04_keyboard_contract_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(ux04_keyboard_contract_test svut)
            add_test(NAME ux04_keyboard_matrix COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/u02_matrix.py" --probe $<TARGET_FILE:u02_screen_probe>
                --studio-test $<TARGET_FILE:ux04_keyboard_contract_test> --cli $<TARGET_FILE:svut>
                --fixture "${PROJECT_SOURCE_DIR}/native/tests/fixtures/ux04/wide_increment.sv"
                --evidence "${CMAKE_CURRENT_BINARY_DIR}/ux04-keyboard-evidence")
            set_tests_properties(ux04_keyboard_matrix PROPERTIES ENVIRONMENT "SVUT_UX04_IV=${SVUT_IVERILOG};SVUT_UX04_VVP=${SVUT_VVP}" TIMEOUT 1800)
        endif()
        add_executable(u02_responsive_actual_test native/tests/u02_responsive_actual.cpp)
        target_link_libraries(u02_responsive_actual_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(u02_responsive_actual_test svut)
        if(UNIX AND SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0 AND SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME u02_matrix_actual COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/u02_matrix.py" --probe $<TARGET_FILE:u02_screen_probe>
                --studio-test $<TARGET_FILE:u02_responsive_actual_test> --cli $<TARGET_FILE:svut>
                --fixture "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json"
                --evidence "${CMAKE_CURRENT_BINARY_DIR}/u02-matrix-evidence")
            set_tests_properties(u02_matrix_actual PROPERTIES TIMEOUT 1800 FIXTURES_REQUIRED W42CoverageActual)
        endif()

        add_executable(scenario_coverage_panel_test native/tests/scenario_coverage_panel.cpp)
        target_link_libraries(scenario_coverage_panel_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(scenario_coverage_panel_test svut)
        add_executable(ai_draft_panel_test native/tests/ai_draft_panel.cpp)
        target_link_libraries(ai_draft_panel_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(ai_draft_panel_test svut)
        set(SVUT_TEST_PYSLANG_DIR "" CACHE PATH "Explicit trusted host pyslang package root for M03 tests")
        if(Python3_Interpreter_FOUND AND SVUT_IVERILOG AND SVUT_VVP AND EXISTS "${SVUT_TEST_PYSLANG_DIR}/pyslang")
            add_test(NAME ai_draft_actual COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/ai_draft_actual.py" $<TARGET_FILE:svut>
                "${SVUT_IVERILOG}" "${SVUT_VVP}" --python "${Python3_EXECUTABLE}" --pyslang-dir "${SVUT_TEST_PYSLANG_DIR}"
                --evidence "${CMAKE_CURRENT_BINARY_DIR}/w52-m03" --ui-fixture "${CMAKE_CURRENT_BINARY_DIR}/w52-m03-ui-fixture.json")
            set_tests_properties(ai_draft_actual PROPERTIES TIMEOUT 600 FIXTURES_SETUP W52M03Actual)
            add_test(NAME ai_draft_panel COMMAND ai_draft_panel_test $<TARGET_FILE:svut> "${CMAKE_CURRENT_BINARY_DIR}/w52-m03-ui-fixture.json")
            set_tests_properties(ai_draft_panel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300 FIXTURES_REQUIRED W52M03Actual)
        endif()
        add_executable(ai_diagnosis_panel_test native/tests/ai_diagnosis_panel.cpp)
        target_link_libraries(ai_diagnosis_panel_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(ai_diagnosis_panel_test svut)
        add_executable(ai_coverage_suggestions_ui_test native/tests/ai_coverage_suggestions_ui.cpp)
        target_link_libraries(ai_coverage_suggestions_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(ai_coverage_suggestions_ui_test svut)
        if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0 AND SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME ai_diagnosis_panel COMMAND ai_diagnosis_panel_test $<TARGET_FILE:svut> "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json")
            set_tests_properties(ai_diagnosis_panel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W42CoverageActual)
            if(SVUT_VERILATOR_COVERAGE)
                add_test(NAME ai_coverage_suggestions_ui COMMAND ai_coverage_suggestions_ui_test "${CMAKE_CURRENT_BINARY_DIR}/w52-m04-ui-fixture.json")
                set_tests_properties(ai_coverage_suggestions_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W52M04Actual)
            endif()
        endif()
        add_executable(coverage_gap_panel_test native/tests/coverage_gap_panel_ui.cpp)
        target_link_libraries(coverage_gap_panel_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(coverage_gap_panel_test svut)
        add_executable(coverage_merge_ui_test native/tests/coverage_merge_ui.cpp)
        target_link_libraries(coverage_merge_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(coverage_merge_ui_test svut)

        if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0 AND SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME coverage_gap_panel COMMAND coverage_gap_panel_test $<TARGET_FILE:svut>
                "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json")
            set_tests_properties(coverage_gap_panel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W42CoverageActual)
            add_test(NAME coverage_merge_ui COMMAND coverage_merge_ui_test $<TARGET_FILE:svut>
                "${CMAKE_CURRENT_BINARY_DIR}/w43-merge-ui-fixture.json")
            set_tests_properties(coverage_merge_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W43MergeActual)

        endif()

        if(SVUT_CLASS_BENCH AND SVUT_VERILATOR AND SVUT_PROJECT_IR_SLANG_RESULT EQUAL 0 AND SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME scenario_coverage_panel COMMAND scenario_coverage_panel_test $<TARGET_FILE:svut>
                "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json")
            set_tests_properties(scenario_coverage_panel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W42CoverageActual)
            if(UNIX)
                add_executable(coverage_workspace_navigation_test native/tests/coverage_workspace_navigation.cpp)
                target_link_libraries(coverage_workspace_navigation_test PRIVATE svut_desktop Qt6::Test)
                add_dependencies(coverage_workspace_navigation_test svut)
                add_test(NAME coverage_workspace_navigation COMMAND coverage_workspace_navigation_test $<TARGET_FILE:svut>
                    "${CMAKE_CURRENT_BINARY_DIR}/w42-coverage-ui-fixture.json")
                set_tests_properties(coverage_workspace_navigation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 FIXTURES_REQUIRED W42CoverageActual)
            endif()

        endif()

        add_executable(run_history_ui_test native/tests/run_history_ui.cpp)
        target_link_libraries(run_history_ui_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(run_history_ui_test svut)
        add_test(NAME run_history_ui COMMAND run_history_ui_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv")
        set_tests_properties(run_history_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 50)
        add_executable(run_output_test native/tests/run_output.cpp)
        target_link_libraries(run_output_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME run_output COMMAND run_output_test)
        set_tests_properties(run_output PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(review_test native/tests/review.cpp)
        target_link_libraries(review_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(review_test svut)
        add_test(NAME review COMMAND review_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(review PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(desktop_test native/tests/desktop.cpp)
        target_link_libraries(desktop_test PRIVATE svut_desktop Qt6::Test)
        add_executable(qt_warnings_test native/tests/qt_warnings.cpp)
        target_link_libraries(qt_warnings_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(qt_warnings_test svut)
        add_test(NAME qt_warnings_acceptance COMMAND qt_warnings_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(qt_warnings_acceptance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;LC_ALL=C" TIMEOUT 40)
        add_test(NAME gui_launch COMMAND svut --gui --check-gui)
        add_test(NAME gui_invalid_project COMMAND svut --gui --check-gui -o
            "${CMAKE_CURRENT_BINARY_DIR}/nonexistent project")
        set_tests_properties(gui_launch gui_invalid_project PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 40)
        set_tests_properties(gui_invalid_project PROPERTIES WILL_FAIL TRUE)
        add_test(NAME desktop COMMAND desktop_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        if(UNIX)
            add_executable(trust_hud_test native/tests/trust_hud.cpp)
            target_link_libraries(trust_hud_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(trust_hud_test svut)
            add_test(NAME trust_hud COMMAND trust_hud_test $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}/examples/increment.sv")
            set_tests_properties(trust_hud PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180)
            add_executable(simulation_gui_test native/tests/simulation_gui.cpp)
            target_link_libraries(simulation_gui_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(simulation_gui_test svut)
            add_test(NAME simulation_gui COMMAND simulation_gui_test "${PROJECT_SOURCE_DIR}/examples/increment.sv")
            set_tests_properties(simulation_gui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
            add_executable(simulation_launch_test native/tests/simulation_launch.cpp)
            target_link_libraries(simulation_launch_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(simulation_launch_test svut)
            add_test(NAME simulation_launch COMMAND simulation_launch_test $<TARGET_FILE:svut>
                "${PROJECT_SOURCE_DIR}/examples/increment.sv")
            set_tests_properties(simulation_launch PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
            add_executable(simulation_replay_test native/tests/simulation_replay.cpp)
            target_link_libraries(simulation_replay_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(simulation_replay_test svut)
            add_test(NAME simulation_replay COMMAND simulation_replay_test "${PROJECT_SOURCE_DIR}/examples/increment.sv")
            add_test(NAME failure_diagnosis COMMAND simulation_replay_test --diagnosis)
            set_tests_properties(simulation_replay failure_diagnosis PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
            add_executable(simulation_reuse_test native/tests/simulation_reuse.cpp)
            target_link_libraries(simulation_reuse_test PRIVATE svut_desktop Qt6::Test)
            add_dependencies(simulation_reuse_test svut)
            add_test(NAME simulation_reuse COMMAND simulation_reuse_test "${PROJECT_SOURCE_DIR}/examples/increment.sv")
            set_tests_properties(simulation_reuse PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 75)
        endif()
        add_test(NAME rm_identity COMMAND desktop_test $<TARGET_FILE:svut>
            "${PROJECT_SOURCE_DIR}/examples/increment.sv" --rm-identity)
        set_tests_properties(desktop rm_identity PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
    endif()
endif()

if(BUILD_TESTING)
    include(cmake/TestLayers.cmake)
endif()
