# The fuzz programs (tools/fuzz.bat). Every place where what somebody else sends comes in has one.

# AddressSanitizer's library, beside the programs: they then start without the compiler's own PATH
get_filename_component(compiler_folder "${CMAKE_CXX_COMPILER}" DIRECTORY)
file(COPY "${compiler_folder}/clang_rt.asan_dynamic-x86_64.dll" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")

function(mdmp_fuzz name)
  add_executable(fuzz_${name} fuzz_${name}.cpp)
  target_compile_options(fuzz_${name} PRIVATE /fsanitize=fuzzer)  # brings libFuzzer and its main
endfunction()

mdmp_fuzz(datagram)  # DTLS and what is in front of it, before anybody has logged in
target_link_libraries(fuzz_datagram PRIVATE mdmp_enet mbedtls bcrypt)

mdmp_fuzz(enet)  # ENet's reading of datagrams, both ways
target_link_libraries(fuzz_enet PRIVATE mdmp_enet)

mdmp_fuzz(server)  # a client's messages into a server that runs the Roleplay gamemode
target_compile_definitions(fuzz_server PRIVATE MDMP_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(fuzz_server PRIVATE mdmp_server_core mdmp_client_core)

mdmp_fuzz(client)  # a server's messages into the client, and on to what the game does with them
target_link_libraries(fuzz_client PRIVATE mdmp_client_core mdmp_ui)

mdmp_fuzz(ui)  # a server's window: its document, style and data
target_link_libraries(fuzz_ui PRIVATE mdmp_ui)

mdmp_fuzz(sql)  # a script's SQL on its way to MariaDB
target_sources(fuzz_sql PRIVATE ${CMAKE_SOURCE_DIR}/server/db/dialect.cpp)

add_custom_target(fuzzers DEPENDS fuzz_datagram fuzz_enet fuzz_server fuzz_client fuzz_ui fuzz_sql)
