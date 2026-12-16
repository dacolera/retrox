cmake_minimum_required(VERSION 3.20)
project(retrox LANGUAGES CXX)

# C++20 obrigatorio (std::span no contrato). Host: GCC 10+ ou Clang 14+, ou Zig:
#   CXX=~/.local/bin/zig-c++ cmake -S . -B build -G Ninja
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RETROX_BUILD_TESTS "Compila os testes de host" ON)
# Cores reais vem do playtendo (github.com/dacolera/playtendo). Vazio: usa
# ../playtendo se existir; sem ele, so o Dummy core e compilado.
set(RETROX_PLAYTENDO_DIR "" CACHE PATH "Checkout do playtendo (cores NES/SNES/N64)")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------- contrato dos cores
add_library(retrox_core_abi STATIC src/core_abi/iretro_core.cpp)
target_include_directories(retrox_core_abi PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

# ---------------------------------------------------------------- cores
add_library(retrox_dummy STATIC src/cores/dummy/dummy_core.cpp)
target_link_libraries(retrox_dummy PUBLIC retrox_core_abi)

# ---------------------------------------------------------------- ponte com o playtendo
if(NOT RETROX_PLAYTENDO_DIR AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../playtendo/src/core_interface/imemory_map.hpp)
  get_filename_component(RETROX_PLAYTENDO_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../playtendo ABSOLUTE)
endif()
if(RETROX_PLAYTENDO_DIR)
  if(NOT EXISTS ${RETROX_PLAYTENDO_DIR}/src/core_interface/imemory_map.hpp)
    message(FATAL_ERROR "RETROX_PLAYTENDO_DIR=${RETROX_PLAYTENDO_DIR} nao tem a extensao IMemoryMap (playtendo desatualizado?)")
  endif()
  message(STATUS "retrox: cores do playtendo em ${RETROX_PLAYTENDO_DIR}")
  set(PLAYTENDO_BUILD_TESTS OFF)
  set(PLAYTENDO_BUILD_TOOLS OFF)
  add_subdirectory(${RETROX_PLAYTENDO_DIR} playtendo EXCLUDE_FROM_ALL)
  add_library(retrox_playtendo STATIC src/cores/playtendo/playtendo_core.cpp)
  target_link_libraries(retrox_playtendo PUBLIC retrox_core_abi PRIVATE playtendo_vega playtendo_database)
  target_compile_definitions(retrox_playtendo PUBLIC RETROX_WITH_PLAYTENDO=1)
else()
  message(STATUS "retrox: playtendo nao encontrado, so o Dummy core (defina RETROX_PLAYTENDO_DIR)")
endif()

# ---------------------------------------------------------------- motor de campanha
add_library(retrox_quest STATIC
  src/quest_engine/rules.cpp
  src/quest_engine/memory_watcher.cpp
  src/quest_engine/campaign.cpp
  src/quest_engine/quest_director.cpp
  src/quest_engine/sha1.cpp
  src/quest_engine/input_script.cpp
  src/quest_engine/rom_library.cpp
)
target_link_libraries(retrox_quest PUBLIC retrox_core_abi)
target_include_directories(retrox_quest SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
# Zip (bibliotecas de ROM como a do LaunchBox). Sem zlib, so ROMs soltas.
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
  target_link_libraries(retrox_quest PRIVATE ZLIB::ZLIB)
  target_compile_definitions(retrox_quest PRIVATE RETROX_HAVE_ZLIB=1)
else()
  message(STATUS "retrox: zlib nao encontrada, biblioteca de ROMs sem suporte a zip")
endif()

# Registro dos cores desta build, comum aos executaveis.
add_library(retrox_app STATIC src/app/cores.cpp)
target_link_libraries(retrox_app PUBLIC retrox_quest retrox_dummy)
if(TARGET retrox_playtendo)
  target_link_libraries(retrox_app PUBLIC retrox_playtendo)
endif()

# ---------------------------------------------------------------- runner headless
add_executable(quest_run src/main.cpp)
target_link_libraries(quest_run PRIVATE retrox_app)

# ---------------------------------------------------------------- reconstrucao de save states
add_executable(quest_baker src/baker_main.cpp)
target_link_libraries(quest_baker PRIVATE retrox_app)

# ---------------------------------------------------------------- testes
if(RETROX_BUILD_TESTS)
  enable_testing()
  foreach(t memory_watcher campaign quest_director rom_library)
    add_executable(test_${t} tests/test_${t}.cpp)
    target_link_libraries(test_${t} PRIVATE retrox_quest retrox_dummy)
    target_compile_definitions(test_${t} PRIVATE RETROX_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME ${t} COMMAND test_${t})
  endforeach()

  if(TARGET retrox_playtendo)
    add_executable(test_playtendo_bridge tests/test_playtendo_bridge.cpp)
    target_link_libraries(test_playtendo_bridge PRIVATE retrox_quest retrox_playtendo)
    add_test(NAME playtendo_bridge COMMAND test_playtendo_bridge)
  endif()

  add_test(NAME quest_baker_verify
           COMMAND quest_baker ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/baker/campaign.json --verify)

  add_test(NAME quest_run_pilot_dummy
           COMMAND quest_run ${CMAKE_CURRENT_SOURCE_DIR}/campaigns/pilot_dummy/campaign.json
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pilot_dummy.inputs)
endif()
