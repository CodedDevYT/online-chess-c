cmake_minimum_required(VERSION 3.31.6) # the chess library needs this version
project(online_chess C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# Chess rules: github.com/TarekSaeed0/chess (MIT), pinned to a known-good commit.
include(FetchContent)
FetchContent_Declare(
  chess
  GIT_REPOSITORY https://github.com/TarekSaeed0/chess.git
  GIT_TAG 15a62239ec607c3af7e140bd36fa1a62ae2be2c6
  EXCLUDE_FROM_ALL # only build the library, not its example cli
)
FetchContent_MakeAvailable(chess)

find_package(Threads REQUIRED)
find_package(SDL2 REQUIRED)

add_compile_options(-Wall -Wextra) # our code only; set after the library is added

add_library(net STATIC src/net/net.c)
target_include_directories(net PUBLIC src/net)
target_link_libraries(net PUBLIC chess)

add_executable(chess_server src/server/server.c)
target_link_libraries(chess_server net Threads::Threads)

add_executable(chess_tui src/tui/tui.c)
target_link_libraries(chess_tui net)

add_executable(chess_gui src/gui/gui.c)
target_link_libraries(chess_gui net SDL2::SDL2 Threads::Threads)
target_compile_definitions(chess_gui PRIVATE ASSET_DIR="${CMAKE_SOURCE_DIR}/assets")

enable_testing()
add_executable(test_net tests/test_net.c)
target_link_libraries(test_net net)
target_compile_options(test_net PRIVATE -UNDEBUG) # keep assert() even in Release builds
add_test(NAME net COMMAND test_net)
add_test(NAME game COMMAND sh ${CMAKE_SOURCE_DIR}/tests/test_game.sh ${CMAKE_BINARY_DIR})
set_tests_properties(game PROPERTIES TIMEOUT 20)
