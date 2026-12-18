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

add_library(svut_core STATIC
    native/core/model.cpp
    native/core/sv_text.cpp
    native/core/preprocessor.cpp
    native/core/declarations.cpp
    native/core/parser.cpp
)
target_include_directories(svut_core PUBLIC native)
add_executable(gen_sv_ut native/cli/main.cpp)
target_compile_definitions(gen_sv_ut PRIVATE SVUT_VERSION="${PROJECT_VERSION}-dev")
target_link_libraries(gen_sv_ut PRIVATE svut_core)
install(TARGETS gen_sv_ut RUNTIME DESTINATION bin)

option(SVUT_QT_PROBE "Build a standalone Qt Widgets compatibility probe" OFF)
if(SVUT_QT_PROBE)
    find_package(Qt6 REQUIRED COMPONENTS Widgets)
    add_executable(qt_probe tools/probes/qt.cpp)
    target_link_libraries(qt_probe PRIVATE Qt6::Widgets)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME cli_help COMMAND gen_sv_ut --help)
    add_test(NAME cli_version COMMAND gen_sv_ut --version)
    add_test(NAME cli_reject COMMAND gen_sv_ut -f nonexistent.sv)
    set_tests_properties(cli_reject PROPERTIES WILL_FAIL TRUE)
    add_executable(model_probe native/tests/model_probe.cpp)
    target_link_libraries(model_probe PRIVATE svut_core)
    add_executable(parser_probe native/tests/parser_probe.cpp)
    target_link_libraries(parser_probe PRIVATE svut_core)
    find_package(Python3 3.12 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME parser_edges COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/parser_edges.py" $<TARGET_FILE:parser_probe>)
        add_test(NAME parser_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/parser_parity.py" $<TARGET_FILE:parser_probe>)
        add_test(NAME model_parity COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/native/tests/parity.py" $<TARGET_FILE:model_probe>)
    endif()
endif()
