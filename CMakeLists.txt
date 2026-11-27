cmake_minimum_required(VERSION 3.20)
project(mdmp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Medieval Dynasty is a 64-bit game: use an x64 toolchain")
endif()
if(MSVC)
  # static runtime: server, launcher and DLL run without installing anything
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Mbed TLS 4.1.2 LTS (third_party/mbedtls): DTLS for the connections. Only its libraries; added before our warning level.
foreach(option ENABLE_PROGRAMS ENABLE_TESTING MBEDTLS_FATAL_WARNINGS TF_PSA_CRYPTO_FATAL_WARNINGS GEN_FILES)
  set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/mbedtls EXCLUDE_FROM_ALL)

# FreeType 2.14.3 (third_party/freetype): fonts of the interface. Built by its own files, without any other library.
foreach(option FT_DISABLE_ZLIB FT_DISABLE_BZIP2 FT_DISABLE_PNG FT_DISABLE_HARFBUZZ FT_DISABLE_BROTLI SKIP_INSTALL_ALL)
  set(${option} ON CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(third_party/freetype EXCLUDE_FROM_ALL)

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
endif()
if(WIN32)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

# Lua 5.5.1, server only. Compiled as C++: a Lua error is then an exception, so destructors in API functions run.
file(GLOB MDMP_LUA_SOURCES third_party/lua/*.c)
set_source_files_properties(${MDMP_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_library(mdmp_lua STATIC ${MDMP_LUA_SOURCES})

add_library(mdmp_enet STATIC shared/enet_impl.cpp)
if(WIN32)
  target_link_libraries(mdmp_enet PUBLIC ws2_32 winmm)
endif()
if(MSVC)
  target_compile_options(mdmp_lua PRIVATE /W0)
  target_compile_options(mdmp_enet PRIVATE /W0)
endif()

# SQLite 3.54.1 and the Argon2 reference code (20190702), server only (third_party/*/MDMP.md)
add_library(mdmp_sqlite STATIC third_party/sqlite/sqlite3.c)
# one connection per thread; no extensions; strings in double quotes are an error, not a literal; schemas are not trusted
target_compile_definitions(mdmp_sqlite PRIVATE SQLITE_THREADSAFE=2 SQLITE_OMIT_LOAD_EXTENSION SQLITE_OMIT_DEPRECATED SQLITE_DQS=0
                           SQLITE_DEFAULT_FOREIGN_KEYS=1 SQLITE_TRUSTED_SCHEMA=0)
add_library(mdmp_argon2 STATIC third_party/argon2/src/argon2.c third_party/argon2/src/core.c third_party/argon2/src/encoding.c
            third_party/argon2/src/ref.c third_party/argon2/src/blake2/blake2b.c)
target_include_directories(mdmp_argon2 PRIVATE third_party/argon2/include)
target_compile_definitions(mdmp_argon2 PRIVATE ARGON2_NO_THREADS)  # one lane: our hashing has a thread of its own
if(MSVC)
  target_compile_options(mdmp_sqlite PRIVATE /W0)
  target_compile_options(mdmp_argon2 PRIVATE /W0)
endif()

# DTLS under ENet, for both sides
add_library(mdmp_secure STATIC shared/secure_transport.cpp)
target_link_libraries(mdmp_secure PUBLIC mdmp_enet PRIVATE mbedtls)
if(WIN32)
  target_link_libraries(mdmp_secure PRIVATE bcrypt)  # the system's random numbers
endif()

# ---- server ----
add_library(mdmp_server_core STATIC server/server.cpp server/scripting/lua_host.cpp server/scripting/sandbox.cpp
            server/scripting/resources.cpp server/scripting/values.cpp server/scripting/api.cpp server/scripting/data_api.cpp
            server/scripting/items_api.cpp server/db/database.cpp server/core/accounts.cpp server/core/passwords.cpp
            server/core/items.cpp)
target_link_libraries(mdmp_server_core PUBLIC mdmp_secure mdmp_lua PRIVATE mdmp_sqlite mdmp_argon2)
add_executable(mdmp_server server/main.cpp)
target_link_libraries(mdmp_server PRIVATE mdmp_server_core)

# ---- client ----
add_library(mdmp_client_core STATIC client/core/client.cpp)
target_link_libraries(mdmp_client_core PUBLIC mdmp_secure)
add_executable(mdmp_bot tools/bot.cpp)
target_link_libraries(mdmp_bot PRIVATE mdmp_client_core)

# The interface, client only: RmlUi 6.3 (third_party/rmlui/MDMP.md) and the server's windows on top of it (client/ui).
file(GLOB_RECURSE MDMP_RMLUI_SOURCES third_party/rmlui/Source/Core/*.cpp)
add_library(mdmp_rmlui STATIC ${MDMP_RMLUI_SOURCES})
target_include_directories(mdmp_rmlui PUBLIC third_party/rmlui/Include)
target_compile_definitions(mdmp_rmlui PUBLIC RMLUI_STATIC_LIB PRIVATE RMLUI_FONT_ENGINE_FREETYPE RMLUI_VERSION="6.3")
target_link_libraries(mdmp_rmlui PRIVATE freetype)
if(MSVC)
  target_compile_options(mdmp_rmlui PRIVATE /W0 /bigobj)
  target_compile_options(freetype PRIVATE /W0)
endif()
add_library(mdmp_ui STATIC client/ui/ui_runtime.cpp client/ui/json.cpp)
target_include_directories(mdmp_ui PUBLIC client/ui)
target_link_libraries(mdmp_ui PUBLIC mdmp_rmlui)

if(WIN32)
  # RmlUi's DirectX 12 renderer and Win32 input, with pictures loaded by Windows (client/ui/ui_dx12.cpp)
  add_library(mdmp_rmlui_dx12 STATIC third_party/rmlui/Backends/RmlUi_Renderer_DX12.cpp
              third_party/rmlui/Backends/RmlUi_Platform_Win32.cpp)
  target_include_directories(mdmp_rmlui_dx12 PUBLIC third_party/rmlui/Backends)
  target_compile_definitions(mdmp_rmlui_dx12 PUBLIC _WIN32_WINNT=0x0A00)  # its header would pick Windows 7 otherwise
  target_link_libraries(mdmp_rmlui_dx12 PUBLIC mdmp_rmlui d3d12 dxgi dxguid d3dcompiler imm32)
  if(MSVC)
    target_compile_options(mdmp_rmlui_dx12 PRIVATE /W0 /bigobj)
  endif()
  add_library(mdmp_ui_dx12 STATIC client/ui/ui_dx12.cpp)
  target_link_libraries(mdmp_ui_dx12 PUBLIC mdmp_ui mdmp_rmlui_dx12 PRIVATE ole32 windowscodecs)
  add_executable(mdmp_ui_preview tools/ui_preview.cpp)
  target_link_libraries(mdmp_ui_preview PRIVATE mdmp_ui_dx12 mdmp_client_core ole32 windowscodecs user32 gdi32 shell32)
  # drawing on the frames of the game's DirectX 12: the way in, and the server's windows
  add_library(mdmp_game_display STATIC client/game/present_hook.cpp client/game/overlay.cpp client/game/game_ui.cpp)
  target_link_libraries(mdmp_game_display PUBLIC mdmp_ui_dx12 PRIVATE d3d12 dxgi d3dcompiler user32)
endif()

if(WIN32)
  add_library(mdmp_client SHARED client/dll/dllmain.cpp client/game/adapter.cpp client/game/entry.cpp client/game/unreal.cpp
              client/game/avatars.cpp client/game/game_thread.cpp client/game/bp_hooks.cpp client/game/game_rules.cpp
              client/game/player_control.cpp)
  target_link_libraries(mdmp_client PRIVATE mdmp_client_core mdmp_game_display user32)
  # research only: the DLL reads hooks.cfg, which can call functions of the game
  option(MDMP_RESEARCH "The client reads hooks.cfg (never for a build that players get)" OFF)
  if(MDMP_RESEARCH)
    target_compile_definitions(mdmp_client PRIVATE MDMP_RESEARCH)
  endif()
  add_executable(mdmp_launcher launcher/launcher.cpp)
  target_link_libraries(mdmp_launcher PRIVATE mdmp_client_core shell32 user32)
  if(MSVC)
    target_link_options(mdmp_launcher PRIVATE /MANIFESTUAC:level='asInvoker')
  endif()
  add_executable(mdmp_dummy_host tests/dummy_host.cpp)
endif()

enable_testing()
add_executable(test_client_game tests/test_client_game.cpp client/game/entry.cpp)
add_test(NAME client_game COMMAND test_client_game)
add_executable(test_platform tests/test_platform.cpp)
target_link_libraries(test_platform PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME platform COMMAND test_platform)
add_executable(test_lua tests/test_lua.cpp)
target_link_libraries(test_lua PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME lua COMMAND test_lua)
add_executable(test_secure tests/test_secure.cpp)
target_link_libraries(test_secure PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME secure COMMAND test_secure)
add_executable(test_accounts tests/test_accounts.cpp)
target_link_libraries(test_accounts PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME accounts COMMAND test_accounts)
add_executable(test_movement tests/test_movement.cpp)
target_link_libraries(test_movement PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME movement COMMAND test_movement)
if(WIN32)  # kills a server of its own in the middle of its work
  add_executable(test_items tests/test_items.cpp)
  target_link_libraries(test_items PRIVATE mdmp_server_core mdmp_client_core)
  add_test(NAME items COMMAND test_items)
endif()
add_executable(test_world tests/test_world.cpp)
target_link_libraries(test_world PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME world COMMAND test_world)
add_executable(test_rp tests/test_rp.cpp)
target_compile_definitions(test_rp PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_rp PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME rp COMMAND test_rp)
if(WIN32)  # runs the bot as a program of its own
  add_executable(test_join tests/test_join.cpp)
  target_compile_definitions(test_join PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}" MDMP_BOT="$<TARGET_FILE:mdmp_bot>")
  target_link_libraries(test_join PRIVATE mdmp_server_core mdmp_client_core)
  add_dependencies(test_join mdmp_bot)
  add_test(NAME join COMMAND test_join)
endif()
if(WIN32)  # the windows are drawn with Windows' font
  add_executable(test_ui tests/test_ui.cpp)
  target_compile_definitions(test_ui PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}" MDMP_TEST_DX12)
  target_link_libraries(test_ui PRIVATE mdmp_ui_dx12)
  add_test(NAME ui COMMAND test_ui)
  add_executable(test_present_hook tests/test_present_hook.cpp)
  target_link_libraries(test_present_hook PRIVATE mdmp_game_display d3d12 dxgi user32)
  add_test(NAME present_hook COMMAND test_present_hook)
  add_executable(test_game_ui tests/test_game_ui.cpp)
  target_compile_definitions(test_game_ui PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(test_game_ui PRIVATE mdmp_game_display)
  add_test(NAME game_ui COMMAND test_game_ui)
endif()

# ---- packages: cmake --install build --prefix dist ----
install(TARGETS mdmp_server RUNTIME DESTINATION server)
install(FILES server/server.cfg DESTINATION server)
install(DIRECTORY server/resources DESTINATION server)
install(FILES third_party/enet/LICENSE DESTINATION server RENAME enet-LICENSE.txt)
install(FILES third_party/mbedtls/LICENSE DESTINATION server RENAME mbedtls-LICENSE.txt)
install(FILES third_party/argon2/LICENSE DESTINATION server RENAME argon2-LICENSE.txt)
if(WIN32)
  install(TARGETS mdmp_launcher RUNTIME DESTINATION client)
  install(TARGETS mdmp_client RUNTIME DESTINATION client)
  install(FILES third_party/enet/LICENSE DESTINATION client RENAME enet-LICENSE.txt)
  install(FILES third_party/mbedtls/LICENSE DESTINATION client RENAME mbedtls-LICENSE.txt)
  # for makers of servers: look at windows without the game (docs/ui.md)
  install(TARGETS mdmp_ui_preview RUNTIME DESTINATION tools)
  install(FILES third_party/enet/LICENSE DESTINATION tools RENAME enet-LICENSE.txt)
  install(FILES third_party/mbedtls/LICENSE DESTINATION tools RENAME mbedtls-LICENSE.txt)
  # the client and the preview both carry RmlUi and FreeType
  foreach(package client tools)
    install(FILES third_party/rmlui/LICENSE.txt DESTINATION ${package} RENAME rmlui-LICENSE.txt)
    install(FILES third_party/rmlui/Include/RmlUi/Core/Containers/LICENSE.txt DESTINATION ${package} RENAME rmlui-containers-LICENSE.txt)
    install(FILES third_party/rmlui/Backends/RmlUi_DirectX/LICENSE.txt DESTINATION ${package} RENAME rmlui-directx-LICENSE.txt)
    install(FILES third_party/freetype/LICENSE.TXT DESTINATION ${package} RENAME freetype-LICENSE.txt)
    install(FILES third_party/freetype/docs/FTL.TXT DESTINATION ${package} RENAME freetype-FTL.txt)
    install(FILES third_party/freetype-NOTICE.txt DESTINATION ${package})
  endforeach()
endif()
