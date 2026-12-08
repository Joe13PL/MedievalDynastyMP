// MariaDB Connector/C on Linux: the system's libmariadb.so.3 (Debian and Ubuntu: the package libmariadb3), loaded only
// when a server is asked to use MariaDB. The program does not need it to start, so a server with SQLite runs where it is
// not installed. Only for server/db/mariadb.cpp, after <mysql.h>: the functions it uses are taken from the library.
#pragma once
#ifndef _WIN32
#include <mysql.h>

#include <string>

// every function of the connector that mariadb.cpp calls
#define MDMP_MARIADB_FUNCTIONS(F) \
    F(mysql_server_init)          \
    F(mysql_thread_init)          \
    F(mysql_thread_end)           \
    F(mysql_init)                 \
    F(mysql_optionsv)             \
    F(mysql_real_connect)         \
    F(mysql_close)                \
    F(mysql_errno)                \
    F(mysql_error)                \
    F(mysql_get_ssl_cipher)       \
    F(mysql_real_query)           \
    F(mysql_store_result)         \
    F(mysql_free_result)          \
    F(mysql_fetch_row)            \
    F(mysql_fetch_fields)         \
    F(mysql_num_fields)           \
    F(mysql_stmt_init)            \
    F(mysql_stmt_prepare)         \
    F(mysql_stmt_param_count)     \
    F(mysql_stmt_bind_param)      \
    F(mysql_stmt_execute)         \
    F(mysql_stmt_result_metadata) \
    F(mysql_stmt_affected_rows)   \
    F(mysql_stmt_insert_id)       \
    F(mysql_stmt_bind_result)     \
    F(mysql_stmt_fetch)           \
    F(mysql_stmt_fetch_column)    \
    F(mysql_stmt_errno)           \
    F(mysql_stmt_error)           \
    F(mysql_stmt_close)

namespace mdmp::db::library {

struct Functions {
#define MDMP_MARIADB_POINTER(name) decltype(&::name) name = nullptr;
    MDMP_MARIADB_FUNCTIONS(MDMP_MARIADB_POINTER)
#undef MDMP_MARIADB_POINTER
};

// False, with why, when the library is not there or lacks a function. Loaded once; safe from any thread.
bool Load(std::string* why);
// what Load filled in; only after Load said true
const Functions& Get();

}  // namespace mdmp::db::library

// from here on the calls go to the library loaded (not in mariadb_library.cpp, which loads it)
#ifndef MDMP_MARIADB_LIBRARY_SELF
#undef mysql_library_init
#define mysql_library_init (::mdmp::db::library::Get().mysql_server_init)
#define MDMP_MARIADB_CALL(name) (::mdmp::db::library::Get().name)
#define mysql_thread_init MDMP_MARIADB_CALL(mysql_thread_init)
#define mysql_thread_end MDMP_MARIADB_CALL(mysql_thread_end)
#define mysql_init MDMP_MARIADB_CALL(mysql_init)
#define mysql_optionsv MDMP_MARIADB_CALL(mysql_optionsv)
#define mysql_real_connect MDMP_MARIADB_CALL(mysql_real_connect)
#define mysql_close MDMP_MARIADB_CALL(mysql_close)
#define mysql_errno MDMP_MARIADB_CALL(mysql_errno)
#define mysql_error MDMP_MARIADB_CALL(mysql_error)
#define mysql_get_ssl_cipher MDMP_MARIADB_CALL(mysql_get_ssl_cipher)
#define mysql_real_query MDMP_MARIADB_CALL(mysql_real_query)
#define mysql_store_result MDMP_MARIADB_CALL(mysql_store_result)
#define mysql_free_result MDMP_MARIADB_CALL(mysql_free_result)
#define mysql_fetch_row MDMP_MARIADB_CALL(mysql_fetch_row)
#define mysql_fetch_fields MDMP_MARIADB_CALL(mysql_fetch_fields)
#define mysql_num_fields MDMP_MARIADB_CALL(mysql_num_fields)
#define mysql_stmt_init MDMP_MARIADB_CALL(mysql_stmt_init)
#define mysql_stmt_prepare MDMP_MARIADB_CALL(mysql_stmt_prepare)
#define mysql_stmt_param_count MDMP_MARIADB_CALL(mysql_stmt_param_count)
#define mysql_stmt_bind_param MDMP_MARIADB_CALL(mysql_stmt_bind_param)
#define mysql_stmt_execute MDMP_MARIADB_CALL(mysql_stmt_execute)
#define mysql_stmt_result_metadata MDMP_MARIADB_CALL(mysql_stmt_result_metadata)
#define mysql_stmt_affected_rows MDMP_MARIADB_CALL(mysql_stmt_affected_rows)
#define mysql_stmt_insert_id MDMP_MARIADB_CALL(mysql_stmt_insert_id)
#define mysql_stmt_bind_result MDMP_MARIADB_CALL(mysql_stmt_bind_result)
#define mysql_stmt_fetch MDMP_MARIADB_CALL(mysql_stmt_fetch)
#define mysql_stmt_fetch_column MDMP_MARIADB_CALL(mysql_stmt_fetch_column)
#define mysql_stmt_errno MDMP_MARIADB_CALL(mysql_stmt_errno)
#define mysql_stmt_error MDMP_MARIADB_CALL(mysql_stmt_error)
#define mysql_stmt_close MDMP_MARIADB_CALL(mysql_stmt_close)
#endif  // !MDMP_MARIADB_LIBRARY_SELF

#endif  // !_WIN32
