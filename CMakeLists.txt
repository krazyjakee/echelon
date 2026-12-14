cmake_minimum_required(VERSION 3.20)
project(echelon VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Echelon requires a 32-bit Windows toolchain")
endif()

# MinHook v1.3.4, x86 sources only, statically linked for offline builds.
add_library(minhook STATIC
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde32.c
)
target_include_directories(minhook PUBLIC third_party/minhook/include)

add_library(systemdetection SHARED
    src/menu/native.cpp
    src/orbit/orbit.cpp
    src/dllmain.cpp
    src/systemdetection.def
    src/core/config.cpp
    src/core/log.cpp
    src/platform/determinism.cpp
    src/platform/performance.cpp
    src/platform/instances.cpp
    src/core/imports.cpp
    src/video/window.cpp
    src/video/defaults.cpp
    src/net/matchmaking.cpp
    src/net/winsock_hook.cpp
    src/net/session.cpp
    src/net/lines.cpp
    src/net/nohub.cpp
    src/net/noray.cpp
)

set_target_properties(systemdetection PROPERTIES
    PREFIX ""
    OUTPUT_NAME "systemdetection"
    SUFFIX ".dll"
)

target_include_directories(systemdetection PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(systemdetection PRIVATE
    ECHELON_VERSION="${PROJECT_VERSION}"
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0601
)

target_link_libraries(systemdetection PRIVATE
    ws2_32 bcrypt d3d9 dxgi shell32 user32 advapi32 minhook
)

if(MINGW)
    target_compile_options(systemdetection PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
    )
    # Statically link MinGW runtimes so the DLL is completely self-contained on Windows & Proton
    target_link_options(systemdetection PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -Wl,--enable-stdcall-fixup
    )
endif()

option(ECHELON_TESTS "Build the Windows integration driver" OFF)
if(ECHELON_TESTS)
    add_executable(game_test tests/game.cpp tests/orbit.cpp tests/video.cpp src/video/defaults.cpp src/core/log.cpp)
    target_include_directories(game_test PRIVATE src)
    target_compile_definitions(game_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
    if(MINGW)
        target_sources(game_test PRIVATE tests/flash.cpp)
        # Conviction mixes ordinal imports and named WSA calls.
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a
            COMMAND ${CMAKE_DLLTOOL} -d ${CMAKE_CURRENT_SOURCE_DIR}/tests/ws2.def
                    -l ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a
            DEPENDS tests/ws2.def VERBATIM)
        target_sources(game_test PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a)
        target_link_libraries(game_test PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/ws2_ordinal.a)
    endif()
    target_link_libraries(game_test PRIVATE ws2_32 d3d9 d3dx10_41 dxgi shell32 user32 advapi32)
    if(MINGW)
        target_link_options(game_test PRIVATE -static)
    endif()
endif()

install(TARGETS systemdetection ARCHIVE DESTINATION lib EXCLUDE_FROM_ALL RUNTIME DESTINATION src/system)
install(FILES dist/echelon.ini dist/dxvk.conf DESTINATION src/system)
install(FILES third_party/minhook/LICENSE.txt DESTINATION licenses RENAME MinHook.txt)
install(FILES LICENSE README.md CHANGELOG.md SECURITY.md CONTRIBUTING.md DESTINATION .)
install(FILES docs/guide.md docs/development.md DESTINATION docs)
set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_FILE_NAME "Echelon-win32")
set(CPACK_PACKAGE_CHECKSUM SHA256)
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
include(CPack)
