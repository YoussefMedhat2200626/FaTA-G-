cmake_minimum_required(VERSION 3.16)
project(fata_g_qt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

set(FATAG_ENGINE_SRCS
    src/cli.cpp
    src/circuit.cpp
    src/parser.cpp
    src/simulator.cpp
    src/fault.cpp
    src/fault_sim.cpp
    src/fault_sim_pfs.cpp
    src/atpg.cpp
    src/reporter.cpp
)

set(FATAG_QT_SRCS
    qt/main.cpp
    qt/main_window.cpp
    qt/main_window.hpp
    qt/code_editor.cpp
    qt/code_editor.hpp
    qt/schematic_view.cpp
    qt/schematic_view.hpp
    qt/charts_widget.cpp
    qt/charts_widget.hpp
)

if(MINGW)
    option(FATAG_STATIC_CLI "Link MinGW runtime statically into fata-g CLI" ON)
else()
    option(FATAG_STATIC_CLI "Link MinGW runtime statically into fata-g CLI" OFF)
endif()

add_executable(fata-g ${FATAG_ENGINE_SRCS} src/main.cpp)

target_include_directories(fata-g PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(MSVC)
    target_compile_options(fata-g PRIVATE /W4)
else()
    target_compile_options(fata-g PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MINGW AND FATAG_STATIC_CLI)
    target_link_options(fata-g PRIVATE -static -static-libgcc -static-libstdc++)
endif()

if(WIN32)
    add_executable(fata-g-qt WIN32 ${FATAG_ENGINE_SRCS} ${FATAG_QT_SRCS})
else()
    add_executable(fata-g-qt ${FATAG_ENGINE_SRCS} ${FATAG_QT_SRCS})
endif()

target_include_directories(fata-g-qt PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/qt
)

target_compile_definitions(fata-g-qt PRIVATE
    FATAG_BENCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/iscas85"
    FATAG_VEC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors"
)

if(MSVC)
    target_compile_options(fata-g-qt PRIVATE /W4)
else()
    target_compile_options(fata-g-qt PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_link_libraries(fata-g-qt PRIVATE Qt6::Widgets)
