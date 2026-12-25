cmake_minimum_required(VERSION 3.16)
project(aether_deck LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(SDL2_TTF REQUIRED SDL2_ttf)

add_executable(aether_deck
    src/main.cpp
    src/hw_trimui.cpp
    src/audio.cpp
    src/gfx.cpp
    src/net_client.cpp
    src/voice.cpp
    src/game_breaker.cpp
    src/decks.cpp
)

target_include_directories(aether_deck PRIVATE
    ${SDL2_INCLUDE_DIRS}
    ${SDL2_TTF_INCLUDE_DIRS}
)

target_compile_options(aether_deck PRIVATE
    -O2 -Wall -Wextra -Wno-unused-parameter
    ${SDL2_CFLAGS_OTHER}
    ${SDL2_TTF_CFLAGS_OTHER}
)

target_link_libraries(aether_deck PRIVATE
    ${SDL2_LIBRARIES}
    ${SDL2_TTF_LIBRARIES}
    pthread
    m
)
