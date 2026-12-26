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

# The fuzzing build (tools/fuzz.bat), in a folder of its own: everything, the third-party code too, with AddressSanitizer
# and libFuzzer's coverage. Only the programs of tests/fuzz are built from it.
option(MDMP_FUZZ "Build the fuzz programs of tests/fuzz (MSVC)" OFF)
if(MDMP_FUZZ)
  if(NOT MSVC)
    message(FATAL_ERROR "The fuzzing build is set up for MSVC")
  endif()
  add_compile_options(/fsanitize=address /fsanitize-coverage=inline-8bit-counters /fsanitize-coverage=edge
                      /fsanitize-coverage=trace-cmp /fsanitize-coverage=trace-div)
  add_link_options(/INCREMENTAL:NO)
endif()

# Mbed TLS 4.1.2 LTS (third_party/mbedtls): DTLS for the connections. Only its libraries; added before our warning level.
foreach(option ENABLE_PROGRAMS ENABLE_TESTING MBEDTLS_FATAL_WARNINGS TF_PSA_CRYPTO_FATAL_WARNINGS GEN_FILES)
  set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/mbedtls EXCLUDE_FROM_ALL)

# FreeType 2.14.3 (third_party/freetype): fonts of the interface. Built by its own files, without any other library.
if(WIN32)  # the interface is the game's: a Linux build is the server alone
  foreach(option FT_DISABLE_ZLIB FT_DISABLE_BZIP2 FT_DISABLE_PNG FT_DISABLE_HARFBUZZ FT_DISABLE_BROTLI SKIP_INSTALL_ALL)
    set(${option} ON CACHE BOOL "" FORCE)
  endforeach()
  add_subdirectory(third_party/freetype EXCLUDE_FROM_ALL)
endif()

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
# the public server list: what servers, launchers and the list itself say to each other (shared/server_list.h)
add_library(mdmp_listing STATIC shared/server_list.cpp)
target_link_libraries(mdmp_listing PUBLIC mdmp_secure)

# MariaDB Connector/C (LGPL 2.1), for a database on a MariaDB or MySQL server (docs/database.md). It is not kept here:
# it is taken from an installation of MariaDB or of the connector. Without one the server has SQLite only.
set(MDMP_MARIADB_DIR "C:/Program Files/MariaDB 13.0" CACHE PATH "Where MariaDB or MariaDB Connector/C is installed")
find_path(MDMP_MARIADB_INCLUDE mysql.h PATHS "${MDMP_MARIADB_DIR}/include/mysql" "${MDMP_MARIADB_DIR}/include" NO_DEFAULT_PATH)
find_library(MDMP_MARIADB_LIBRARY libmariadb PATHS "${MDMP_MARIADB_DIR}/lib" NO_DEFAULT_PATH)
find_file(MDMP_MARIADB_DLL libmariadb.dll PATHS "${MDMP_MARIADB_DIR}/lib" "${MDMP_MARIADB_DIR}/bin" NO_DEFAULT_PATH)
if(MDMP_MARIADB_INCLUDE AND MDMP_MARIADB_LIBRARY AND MDMP_MARIADB_DLL)
  set(MDMP_MARIADB_FOUND TRUE)
  message(STATUS "MariaDB Connector/C: ${MDMP_MARIADB_DLL}")
elseif(NOT WIN32)
  # Linux: only the headers are needed to build; the program loads the system's libmariadb.so.3 when a server asks for
  # MariaDB (server/db/mariadb_library.h), so nothing of the connector is handed out. When built on Windows for Linux
  # (cmake/zig-linux.cmake) the headers of the Windows installation do.
  if(CMAKE_HOST_WIN32)
    set(MDMP_MARIADB_HEADERS_DEFAULT "C:/Program Files/MariaDB 13.0/include/mysql")
  else()
    set(MDMP_MARIADB_HEADERS_DEFAULT "/usr/include/mariadb")
  endif()
  set(MDMP_MARIADB_HEADERS "${MDMP_MARIADB_HEADERS_DEFAULT}" CACHE PATH "Where mysql.h of MariaDB Connector/C is, for Linux")
  if(EXISTS "${MDMP_MARIADB_HEADERS}/mysql.h")
    set(MDMP_MARIADB_LINUX TRUE)
    message(STATUS "MariaDB Connector/C headers: ${MDMP_MARIADB_HEADERS} (the library is loaded when it is used)")
  else()
    message(STATUS "No mysql.h in ${MDMP_MARIADB_HEADERS}: the server is built with SQLite only")
  endif()
else()
  message(STATUS "MariaDB Connector/C not found in ${MDMP_MARIADB_DIR}: the server is built with SQLite only")
endif()

# ---- server ----
add_library(mdmp_server_core STATIC server/server.cpp server/scripting/lua_host.cpp server/scripting/sandbox.cpp
            server/scripting/resources.cpp server/scripting/values.cpp server/scripting/api.cpp server/scripting/data_api.cpp
            server/scripting/items_api.cpp server/db/database.cpp server/db/dialect.cpp server/core/accounts.cpp
            server/core/passwords.cpp server/core/items.cpp)
target_link_libraries(mdmp_server_core PUBLIC mdmp_secure mdmp_lua PRIVATE mdmp_sqlite mdmp_argon2)
if(MDMP_MARIADB_FOUND)
  target_sources(mdmp_server_core PRIVATE server/db/mariadb.cpp)
  target_compile_definitions(mdmp_server_core PUBLIC MDMP_WITH_MARIADB)
  target_include_directories(mdmp_server_core SYSTEM PRIVATE "${MDMP_MARIADB_INCLUDE}")
  target_link_libraries(mdmp_server_core PRIVATE "${MDMP_MARIADB_LIBRARY}")
  # beside the programs of the build, for the server and the tests
  file(COPY "${MDMP_MARIADB_DLL}" DESTINATION "${CMAKE_BINARY_DIR}")
  file(GLOB MDMP_MARIADB_PLUGINS "${MDMP_MARIADB_DIR}/lib/plugin/auth_*.dll"
       "${MDMP_MARIADB_DIR}/lib/plugin/caching_sha2_password.dll" "${MDMP_MARIADB_DIR}/lib/plugin/sha256_password.dll"
       "${MDMP_MARIADB_DIR}/lib/plugin/client_ed25519.dll" "${MDMP_MARIADB_DIR}/lib/plugin/parsec.dll")
elseif(MDMP_MARIADB_LINUX)
  target_sources(mdmp_server_core PRIVATE server/db/mariadb.cpp server/db/mariadb_library.cpp)
  target_compile_definitions(mdmp_server_core PUBLIC MDMP_WITH_MARIADB)
  target_include_directories(mdmp_server_core SYSTEM PRIVATE "${MDMP_MARIADB_HEADERS}")
  target_link_libraries(mdmp_server_core PRIVATE ${CMAKE_DL_LIBS})
endif()
add_executable(mdmp_server server/main.cpp server/crash.cpp)
if(WIN32)
  target_sources(mdmp_server PRIVATE launcher/mdmp.rc)  # the platform's icon
  target_link_libraries(mdmp_server PRIVATE dbghelp)  # crash reports
else()
  target_link_options(mdmp_server PRIVATE -rdynamic)  # names in a crash report's stack
endif()
target_link_libraries(mdmp_server PRIVATE mdmp_server_core mdmp_listing)
# the public server list itself, a program of its own (on the publisher's VPS; anybody may run one)
add_executable(mdmp_list server/list_main.cpp server/list_service.cpp)
target_link_libraries(mdmp_list PRIVATE mdmp_listing)

# ---- client ----
add_library(mdmp_client_core STATIC client/core/client.cpp)
target_link_libraries(mdmp_client_core PUBLIC mdmp_secure)
add_executable(mdmp_bot tools/bot.cpp)
target_link_libraries(mdmp_bot PRIVATE mdmp_client_core)
# many players against a server, and what that costs (tools/load_run.py, docs/capacity.md); not part of the packages
add_executable(mdmp_load tools/load.cpp)
target_link_libraries(mdmp_load PRIVATE mdmp_client_core)
if(WIN32)
  target_link_libraries(mdmp_load PRIVATE psapi)
endif()

# The interface, client only: RmlUi 6.3 (third_party/rmlui/MDMP.md) and the server's windows on top of it (client/ui).
if(WIN32)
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
              client/game/avatars.cpp client/game/game_data.cpp client/game/game_thread.cpp client/game/bp_hooks.cpp client/game/game_rules.cpp
              client/game/player_control.cpp client/game/creator.cpp client/game/research_foliage.cpp client/game/resources.cpp client/game/buildings.cpp client/game/fields.cpp client/game/research_season.cpp
              client/game/research_building.cpp client/game/research_furniture.cpp
              client/game/research_field.cpp client/game/research_tools.cpp client/game/research_carry.cpp client/game/research_terrain.cpp
              client/game/research_model.cpp client/game/research_skin.cpp client/game/research_outfit.cpp client/game/research_combat.cpp client/game/research_animal.cpp client/game/glb.cpp
              client/game/skin_mesh.cpp client/game/clothing.cpp client/game/riding.cpp client/game/world_hider.cpp
              client/game/map_terrain.cpp)
  target_link_libraries(mdmp_client PRIVATE mdmp_client_core mdmp_game_display user32)
  # research only: the DLL reads hooks.cfg, which can call functions of the game
  option(MDMP_RESEARCH "The client reads hooks.cfg (never for a build that players get)" OFF)
  if(MDMP_RESEARCH)
    target_compile_definitions(mdmp_client PRIVATE MDMP_RESEARCH)
  endif()
  add_executable(mdmp_launcher launcher/launcher.cpp launcher/mdmp.rc)
  target_link_libraries(mdmp_launcher PRIVATE mdmp_client_core shell32 user32)
  # the same with a window, in the look of the player's kit; it starts the game through the one above
  # the launcher's own signed updates, and the owner's tool that signs them (not in any package)
  add_library(mdmp_update STATIC launcher/update.cpp launcher/report.cpp)
  target_link_libraries(mdmp_update PUBLIC bcrypt winhttp)
  add_executable(mdmp_update_tool tools/update_tool.cpp)
  target_link_libraries(mdmp_update_tool PRIVATE mdmp_update)
  add_executable(mdmp_launcher_gui WIN32 launcher/gui.cpp launcher/mdmp.rc)
  target_link_libraries(mdmp_launcher_gui PRIVATE mdmp_update mdmp_ui_dx12 mdmp_client_core mdmp_listing shell32 user32 gdi32 ole32 windowscodecs)
  # its window's files beside it: its own and the kit of the Roleplay theme
  add_custom_command(TARGET mdmp_launcher_gui POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/launcher/ui $<TARGET_FILE_DIR:mdmp_launcher_gui>/launcher_ui/launcher/ui
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/server/resources/rp_theme $<TARGET_FILE_DIR:mdmp_launcher_gui>/launcher_ui/rp_theme
    VERBATIM)
  if(MSVC)
    target_link_options(mdmp_launcher PRIVATE /MANIFESTUAC:level='asInvoker')
    target_link_options(mdmp_launcher_gui PRIVATE /MANIFESTUAC:level='asInvoker')
  endif()
  add_executable(mdmp_dummy_host tests/dummy_host.cpp)
endif()

enable_testing()
add_executable(test_client_game tests/test_client_game.cpp client/game/entry.cpp)
add_test(NAME client_game COMMAND test_client_game)
add_executable(test_glb tests/test_glb.cpp client/game/glb.cpp client/ui/json.cpp)
add_test(NAME glb COMMAND test_glb)
add_executable(test_crash tests/test_crash.cpp)
add_test(NAME crash COMMAND test_crash $<TARGET_FILE:mdmp_server>)
add_executable(test_list tests/test_list.cpp server/list_service.cpp)
target_link_libraries(test_list PRIVATE mdmp_server_core mdmp_listing)
add_test(NAME list COMMAND test_list)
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
add_executable(test_database tests/test_database.cpp)
target_link_libraries(test_database PRIVATE mdmp_server_core)
add_test(NAME database COMMAND test_database)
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
add_executable(test_map tests/test_map.cpp)
target_compile_definitions(test_map PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_map PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME map COMMAND test_map)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  add_test(NAME map_editor COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/tools/map_editor.py" --selftest)
endif()
add_executable(test_economy tests/test_economy.cpp)
target_compile_definitions(test_economy PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_economy PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME economy COMMAND test_economy)
set_tests_properties(economy PROPERTIES TIMEOUT 900)
add_executable(test_coverage tests/test_coverage.cpp)
target_compile_definitions(test_coverage PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_coverage PRIVATE mdmp_server_core)
add_test(NAME coverage COMMAND test_coverage)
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
  add_executable(test_update tests/test_update.cpp)
  target_link_libraries(test_update PRIVATE mdmp_update)
  add_test(NAME update COMMAND test_update)
  # the list of functions for makers of servers is what its definitions say
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(NAME lua_reference COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/tools/lua_reference.py" --check)
  endif()
  add_executable(test_present_hook tests/test_present_hook.cpp)
  target_link_libraries(test_present_hook PRIVATE mdmp_game_display d3d12 dxgi user32)
  add_test(NAME present_hook COMMAND test_present_hook)
  add_executable(test_game_ui tests/test_game_ui.cpp)
  target_compile_definitions(test_game_ui PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(test_game_ui PRIVATE mdmp_game_display)
  add_test(NAME game_ui COMMAND test_game_ui)
endif()

if(MDMP_FUZZ)
  add_subdirectory(tests/fuzz)
endif()

# ---- packages: cmake --install build --prefix dist ----
install(TARGETS mdmp_server mdmp_list RUNTIME DESTINATION server)
install(FILES server/server.cfg DESTINATION server)
if(WIN32)
  install(FILES server/start_server.bat DESTINATION server)
else()
  install(PROGRAMS server/start.sh DESTINATION server)
  install(FILES tools/make_items.py DESTINATION server/tools)  # the Linux package is the server's folder alone
  install(FILES server/linux/mdmp-backup.py server/linux/mdmp-backup.service server/linux/mdmp-backup.timer
          server/linux/mdmp-list.service
          DESTINATION server/linux)
endif()
# the tools that take the item catalog from the owner's copy of the game (docs/gamemode.md)
install(FILES tools/export_data.py tools/export_world.py tools/ue_probe.py tools/make_items.py DESTINATION tools)
# the map editor (docs/mapy.md, docs/mapy-duze.md): it finds the server beside it, in server/ or MDMP-server/;
# edytor_map.bat starts it and says what is missing; its documents go with it (their links to other documents as words)
install(FILES tools/map_editor.py tools/edytor_map.bat DESTINATION tools)
install(DIRECTORY tools/mapedit DESTINATION tools FILES_MATCHING PATTERN "*.py" PATTERN "__pycache__" EXCLUDE)
install(DIRECTORY server/resources DESTINATION server)
install(FILES third_party/enet/LICENSE DESTINATION server RENAME enet-LICENSE.txt)
install(FILES third_party/mbedtls/LICENSE DESTINATION server RENAME mbedtls-LICENSE.txt)
install(FILES third_party/argon2/LICENSE DESTINATION server RENAME argon2-LICENSE.txt)
install(FILES third_party/lua-LICENSE.txt DESTINATION server)
install(FILES LICENSE NOTICE DESTINATION server)
# for makers of servers: the definitions for their editor and the documents (docs/creators.md is where to start)
install(DIRECTORY sdk DESTINATION server)
# a third argument: the only documents the copy may link to (the others' links become plain words)
function(mdmp_install_doc source target)
  install(CODE "set(MDMP_DOC_SOURCE \"${CMAKE_SOURCE_DIR}/${source}\")
set(MDMP_DOC_TARGET \"\${CMAKE_INSTALL_PREFIX}/${target}\")
set(MDMP_DOC_MARIADB \"${MDMP_MARIADB_FOUND}\")
set(MDMP_DOC_KEEP \"${ARGV2}\")
include(\"${CMAKE_SOURCE_DIR}/cmake/package_doc.cmake\")")
endfunction()
foreach(document creators lua lua-reference ui gamemode clothes mapy mapy-duze database security protocol capacity game-versions
                 linux)
  mdmp_install_doc(docs/${document}.md server/docs/${document}.md)
endforeach()
foreach(document mapy mapy-duze)
  mdmp_install_doc(docs/${document}.md tools/docs/${document}.md "mapy.md;mapy-duze.md")
endforeach()
if(MDMP_MARIADB_FOUND)
  if(WIN32)
    # the connector needs Visual C++'s runtime (ours is linked in), which a Windows without Visual Studio may not have:
    # without it the server would not start at all
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    foreach(library IN LISTS CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
      if(library MATCHES "[/\\\\]vcruntime140\\.dll$")
        install(FILES "${library}" DESTINATION server)
      endif()
    endforeach()
  endif()
  install(FILES "${MDMP_MARIADB_DLL}" DESTINATION server)
  install(FILES ${MDMP_MARIADB_PLUGINS} DESTINATION server/mariadb-plugins)
  install(FILES third_party/mariadb-connector-NOTICE.txt DESTINATION server)
  # the LGPL's own text, without which the library is not to be handed out (tools/package.py); it is not kept here
  if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/mariadb-connector-LGPL-2.1.txt")
    install(FILES third_party/mariadb-connector-LGPL-2.1.txt DESTINATION server)
  endif()
endif()
if(WIN32)
  install(TARGETS mdmp_launcher mdmp_launcher_gui RUNTIME DESTINATION client)
  install(DIRECTORY launcher/ui/ DESTINATION client/launcher_ui/launcher/ui)
  install(DIRECTORY server/resources/rp_theme/ DESTINATION client/launcher_ui/rp_theme
          PATTERN "meta.xml" EXCLUDE PATTERN "theme.lua" EXCLUDE)
  install(FILES launcher/servers.txt DESTINATION client)  # the servers the package's launcher shows
  install(TARGETS mdmp_client RUNTIME DESTINATION client)
  mdmp_install_doc(docs/players.md client/CZYTAJ.md)
  # a player without a game, to try a server with (docs/creators.md)
  install(TARGETS mdmp_bot RUNTIME DESTINATION tools)
  install(FILES third_party/enet/LICENSE DESTINATION client RENAME enet-LICENSE.txt)
  install(FILES third_party/mbedtls/LICENSE DESTINATION client RENAME mbedtls-LICENSE.txt)
  # for makers of servers: look at windows without the game (docs/ui.md)
  install(TARGETS mdmp_ui_preview RUNTIME DESTINATION tools)
  install(FILES third_party/enet/LICENSE DESTINATION tools RENAME enet-LICENSE.txt)
  install(FILES third_party/mbedtls/LICENSE DESTINATION tools RENAME mbedtls-LICENSE.txt)
  # the client and the preview both carry RmlUi and FreeType
  foreach(package client tools)
    install(FILES LICENSE NOTICE DESTINATION ${package})
    install(FILES third_party/rmlui/LICENSE.txt DESTINATION ${package} RENAME rmlui-LICENSE.txt)
    install(FILES third_party/rmlui/Include/RmlUi/Core/Containers/LICENSE.txt DESTINATION ${package} RENAME rmlui-containers-LICENSE.txt)
    install(FILES third_party/rmlui/Backends/RmlUi_DirectX/LICENSE.txt DESTINATION ${package} RENAME rmlui-directx-LICENSE.txt)
    install(FILES third_party/freetype/LICENSE.TXT DESTINATION ${package} RENAME freetype-LICENSE.txt)
    install(FILES third_party/freetype/docs/FTL.TXT DESTINATION ${package} RENAME freetype-FTL.txt)
    install(FILES third_party/freetype-NOTICE.txt DESTINATION ${package})
  endforeach()
endif()
