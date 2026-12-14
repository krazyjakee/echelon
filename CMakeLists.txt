cmake_minimum_required(VERSION 3.20)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SCCONLINE_VERSION_LINE LIMIT_COUNT 1)
string(STRIP "${SCCONLINE_VERSION_LINE}" SCCONLINE_VERSION_STR)
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" SCCONLINE_PROJECT_VERSION "${SCCONLINE_VERSION_STR}")

project(scc-online VERSION ${SCCONLINE_PROJECT_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "SCCOnline requires a 32-bit Windows toolchain")
endif()

# MinHook v1.3.4, x86 sources only, statically linked for offline builds.
add_library(minhook STATIC
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde32.c
)
target_include_directories(minhook PUBLIC third_party/minhook/include)

add_library(SCCOnline SHARED
    src/dllmain.cpp
    src/core/config.cpp
    src/core/log.cpp
    src/platform/instances.cpp
    src/menu/native.cpp
    src/net/raw_ws2.cpp
    src/net/lines.cpp
    src/net/noray.cpp
    src/net/nohub.cpp
    src/net/matchmaking.cpp
    src/net/winsock_hook.cpp
    src/net/session.cpp
)

set_target_properties(SCCOnline PROPERTIES
    PREFIX ""
    OUTPUT_NAME "SCCOnline"
    SUFFIX ".asi"
)

target_include_directories(SCCOnline PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(SCCOnline PRIVATE
    SCCONLINE_VERSION="${SCCONLINE_VERSION_STR}"
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0601
)

target_link_libraries(SCCOnline PRIVATE
    ws2_32 bcrypt user32 minhook
)

if(MINGW)
    target_compile_options(SCCOnline PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
    )
    target_link_options(SCCOnline PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -Wl,--enable-stdcall-fixup
    )
endif()

option(SCCONLINE_TESTS "Build the Windows integration driver" OFF)
if(SCCONLINE_TESTS)
    add_executable(game_test tests/game.cpp)
    target_include_directories(game_test PRIVATE src)
    target_compile_definitions(game_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
    if(MINGW)
        target_sources(game_test PRIVATE tests/flash.cpp)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a
            COMMAND ${CMAKE_DLLTOOL} -d ${CMAKE_CURRENT_SOURCE_DIR}/tests/ws2.def
                    -l ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a
            DEPENDS tests/ws2.def VERBATIM)
        target_sources(game_test PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a)
        target_link_libraries(game_test PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a)
    endif()
    target_link_libraries(game_test PRIVATE ws2_32 user32)
    if(MINGW)
        target_link_options(game_test PRIVATE -static)
    endif()

    add_executable(online_test tests/online_test.cpp)
    target_include_directories(online_test PRIVATE src)
    target_compile_definitions(online_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
    target_link_libraries(online_test PRIVATE ws2_32 user32)
    if(MINGW)
        target_link_options(online_test PRIVATE -static)
    endif()
endif()
