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

# ---- server ----
add_library(mdmp_server_core STATIC server/server.cpp server/scripting/lua_host.cpp server/scripting/sandbox.cpp
            server/scripting/resources.cpp server/scripting/values.cpp server/scripting/api.cpp)
target_link_libraries(mdmp_server_core PUBLIC mdmp_enet mdmp_lua)
add_executable(mdmp_server server/main.cpp)
target_link_libraries(mdmp_server PRIVATE mdmp_server_core)

# ---- client ----
add_library(mdmp_client_core STATIC client/core/client.cpp)
target_link_libraries(mdmp_client_core PUBLIC mdmp_enet)
add_executable(mdmp_bot tools/bot.cpp)
target_link_libraries(mdmp_bot PRIVATE mdmp_client_core)

if(WIN32)
  add_library(mdmp_client SHARED client/dll/dllmain.cpp client/game/unreal.cpp client/game/avatars.cpp client/game/game_thread.cpp
              client/game/bp_hooks.cpp client/game/game_rules.cpp)
  target_link_libraries(mdmp_client PRIVATE mdmp_client_core user32)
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
add_executable(test_platform tests/test_platform.cpp)
target_link_libraries(test_platform PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME platform COMMAND test_platform)
add_executable(test_lua tests/test_lua.cpp)
target_link_libraries(test_lua PRIVATE mdmp_server_core mdmp_client_core)
add_test(NAME lua COMMAND test_lua)

# ---- packages: cmake --install build --prefix dist ----
install(TARGETS mdmp_server RUNTIME DESTINATION server)
install(FILES server/server.cfg DESTINATION server)
install(DIRECTORY server/resources DESTINATION server)
install(FILES third_party/enet/LICENSE DESTINATION server RENAME enet-LICENSE.txt)
if(WIN32)
  install(TARGETS mdmp_launcher RUNTIME DESTINATION client)
  install(TARGETS mdmp_client RUNTIME DESTINATION client)
  install(FILES third_party/enet/LICENSE DESTINATION client RENAME enet-LICENSE.txt)
endif()
