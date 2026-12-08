# Builds the server for Linux on Windows, with Zig (https://ziglang.org) as the compiler: x86-64, for glibc 2.31 or newer
# (Ubuntu 20.04, Debian 11 and later); the C++ library goes into the program. tools\build_linux.bat uses it.
#   -DMDMP_ZIG=C:/path/to/zig.exe    (or the environment variable MDMP_ZIG)
if(NOT MDMP_ZIG)
  set(MDMP_ZIG "$ENV{MDMP_ZIG}")
endif()
if(NOT EXISTS "${MDMP_ZIG}")
  message(FATAL_ERROR "Zig is not there: give -DMDMP_ZIG=<path to zig.exe> or set the MDMP_ZIG variable")
endif()
file(TO_CMAKE_PATH "${MDMP_ZIG}" MDMP_ZIG)
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES MDMP_ZIG)

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(MDMP_ZIG_TARGET x86_64-linux-gnu.2.31)
set(CMAKE_C_COMPILER "${MDMP_ZIG}" cc)
set(CMAKE_CXX_COMPILER "${MDMP_ZIG}" c++)
set(CMAKE_C_COMPILER_TARGET ${MDMP_ZIG_TARGET})
set(CMAKE_CXX_COMPILER_TARGET ${MDMP_ZIG_TARGET})
set(CMAKE_EXE_LINKER_FLAGS_INIT "-s")  # no symbols in the program that is handed out
# CMake wants the archiver as one program
file(WRITE "${CMAKE_BINARY_DIR}/zig-ar.cmd" "@\"${MDMP_ZIG}\" ar %*\r\n")
file(WRITE "${CMAKE_BINARY_DIR}/zig-ranlib.cmd" "@\"${MDMP_ZIG}\" ranlib %*\r\n")
set(CMAKE_AR "${CMAKE_BINARY_DIR}/zig-ar.cmd" CACHE FILEPATH "" FORCE)
set(CMAKE_RANLIB "${CMAKE_BINARY_DIR}/zig-ranlib.cmd" CACHE FILEPATH "" FORCE)
# nothing of this Windows is to be found for the Linux program
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(MDMP_MARIADB_DIR "none" CACHE PATH "")  # Windows libraries; for Linux only its headers (MDMP_MARIADB_HEADERS)
