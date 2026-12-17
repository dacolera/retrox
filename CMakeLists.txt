cmake_minimum_required(VERSION 3.20)
project(retrox LANGUAGES CXX)

# C++20 obrigatorio (std::span no contrato). Host: GCC 10+ ou Clang 14+, ou Zig:
#   CXX=~/.local/bin/zig-c++ cmake -S . -B build -G Ninja
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RETROX_BUILD_TESTS "Compila os testes de host" ON)
# Studio Mode (janela SDL2). Usa o SDL2 do sistema se houver; senao baixa e
# compila o SDL2 fixado abaixo (precisa de rede na primeira configuracao).
option(RETROX_BUILD_STUDIO "Compila as janelas SDL2: quest_studio e quest_play" OFF)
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

# ---------------------------------------------------------------- Studio Mode
# A sessao (sem janela) sempre compila: e testada headless.
add_library(retrox_studio STATIC src/studio/studio_session.cpp)
target_link_libraries(retrox_studio PUBLIC retrox_app)

# Janela de jogo: texto e apresentacao sem SDL, testados headless.
add_library(retrox_play STATIC src/play/text.cpp src/play/play_presenter.cpp)
target_link_libraries(retrox_play PUBLIC retrox_app)

if(RETROX_BUILD_STUDIO)
  find_package(SDL2 CONFIG QUIET)
  if(TARGET SDL2::SDL2)
    set(RETROX_SDL2_TARGET SDL2::SDL2)
    message(STATUS "retrox: SDL2 do sistema")
  else()
    enable_language(C)
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    set(SDL2_DISABLE_SDL2MAIN ON CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL2
      URL https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
      URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(SDL2)
    set(RETROX_SDL2_TARGET SDL2::SDL2-static)
    message(STATUS "retrox: SDL2 2.32.10 compilado do codigo-fonte")
  endif()
  add_executable(quest_studio src/studio/studio_main.cpp)
  target_link_libraries(quest_studio PRIVATE retrox_studio ${RETROX_SDL2_TARGET})
  add_executable(quest_play src/play/play_main.cpp)
  target_link_libraries(quest_play PRIVATE retrox_play ${RETROX_SDL2_TARGET})
endif()

# ---------------------------------------------------------------- reconstrucao de save states
add_executable(quest_baker src/baker_main.cpp)
target_link_libraries(quest_baker PRIVATE retrox_app)

# ---------------------------------------------------------------- testes
if(RETROX_BUILD_TESTS)
  enable_testing()
  foreach(t memory_watcher campaign quest_director rom_library studio_session play)
    add_executable(test_${t} tests/test_${t}.cpp)
    target_link_libraries(test_${t} PRIVATE retrox_quest retrox_dummy retrox_studio retrox_play)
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
