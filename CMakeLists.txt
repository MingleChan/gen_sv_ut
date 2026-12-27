cmake_minimum_required(VERSION 3.23)
project(gen_sv_ut VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/utf-8 /permissive- /W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

include(cmake/embed.cmake)
add_library(svut_core STATIC
    native/sim/inputs.cpp
    native/sim/audit.cpp
    native/core/scenario.cpp
    native/core/vectors.cpp
    native/core/bind.cpp
    native/core/impact.cpp
    native/core/trial.cpp
    native/core/model.cpp
    native/core/sv_text.cpp
    native/core/preprocessor.cpp
    native/core/declarations.cpp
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
add_executable(svut native/cli/main.cpp native/sim/process.cpp native/sim/cache.cpp
    native/sim/regress.cpp native/sim/report.cpp native/sim/manifest.cpp native/sim/triage.cpp)
target_compile_definitions(svut PRIVATE SVUT_VERSION="${PROJECT_VERSION}-dev")
target_link_libraries(svut PRIVATE svut_core Threads::Threads)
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
    add_test(NAME cli_help COMMAND svut --help)
    add_test(NAME cli_version COMMAND svut --version)
    add_test(NAME cli_reject COMMAND svut -f nonexistent.sv)
    set_tests_properties(cli_reject PROPERTIES WILL_FAIL TRUE)
    add_executable(trial_test native/tests/trial.cpp)
    target_link_libraries(trial_test PRIVATE svut_core)
    add_dependencies(trial_test svut)
    add_test(NAME draft_trial COMMAND trial_test $<TARGET_FILE:svut> "${PROJECT_SOURCE_DIR}/examples/demo_alu.sv")
    set_tests_properties(draft_trial PROPERTIES TIMEOUT 45)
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
    find_package(Python3 3.12 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        option(SVUT_CLASS_BENCH "Run the generated class bench with a class-capable Verilator" OFF)
        if(SVUT_CLASS_BENCH)
            find_program(SVUT_VERILATOR verilator REQUIRED)
            add_test(NAME field_class COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/field_class_build.py" $<TARGET_FILE:svut> "${SVUT_VERILATOR}")
            set_tests_properties(field_class PROPERTIES TIMEOUT 300)
        endif()
        add_test(NAME delivery_index COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/docs/delivery/status.py" --check)
        add_test(NAME audit_contract COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/audit_contract.py" $<TARGET_FILE:svut>)
        add_test(NAME manifest_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/manifest_contract.py" $<TARGET_FILE:svut>)
        add_test(NAME triage_contract COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/native/tests/triage_contract.py" $<TARGET_FILE:svut>)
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
        find_program(SVUT_IVERILOG iverilog)
        find_program(SVUT_VVP vvp)
        if(SVUT_IVERILOG AND SVUT_VVP)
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
        native/gui/run_summary.cpp
        native/gui/run_history.cpp
        native/gui/reproduction.cpp
        native/gui/scenario_editor.cpp
        native/gui/draft_trial_dialog.cpp
        native/gui/simulation.cpp)
    qt_add_resources(svut_desktop studio_icons
        PREFIX "/studio" BASE native/gui FILES native/gui/chevron.xpm native/gui/check.xpm)
    target_link_libraries(svut_desktop PUBLIC svut_core Qt6::Widgets PRIVATE Qt6::Concurrent)
    qt_add_executable(svut_studio WIN32 native/gui/main.cpp)
    set_target_properties(svut_studio PROPERTIES OUTPUT_NAME "svut-studio")
    target_link_libraries(svut_studio PRIVATE svut_desktop)
    install(TARGETS svut_studio RUNTIME DESTINATION bin)
    if(BUILD_TESTING)
        find_package(Qt6 REQUIRED COMPONENTS Test)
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
        add_executable(project_tools_test native/tests/project_tools.cpp)
        target_link_libraries(project_tools_test PRIVATE svut_desktop Qt6::Test)
        add_dependencies(project_tools_test svut)
        add_test(NAME project_tools COMMAND project_tools_test "${PROJECT_SOURCE_DIR}/examples/increment.sv")
        set_tests_properties(project_tools PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_executable(run_summary_test native/tests/run_summary.cpp)
        target_link_libraries(run_summary_test PRIVATE svut_desktop)
        add_test(NAME run_summary COMMAND run_summary_test)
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
        if(Python3_Interpreter_FOUND AND SVUT_IVERILOG AND SVUT_VVP)
            add_test(NAME editor_replay COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/native/tests/editor_replay.py" $<TARGET_FILE:scenario_editor_test>
                $<TARGET_FILE:svut> "${SVUT_IVERILOG}" "${SVUT_VVP}")
            set_tests_properties(editor_replay PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
        endif()
        add_executable(timing_preview_test native/tests/timing_preview.cpp)
        target_link_libraries(timing_preview_test PRIVATE svut_desktop Qt6::Test)
        add_test(NAME timing_preview COMMAND timing_preview_test)
        set_tests_properties(timing_preview PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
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
