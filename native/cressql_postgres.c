/*
 * cressql_postgres: C bridge between creslib.sql (Cres) and PostgreSQL via libpq.
 *
 * Chapter 15 of the Cres specification only knows numbers, bool, string, byte[] and
 * handles. libpq works with PGconn/PGresult handles, output parameters and text or
 * binary values; this file turns that into functions Cres can declare directly:
 *
 *   - a handle CsqPgConn (connection) and a handle CsqPgStmt (statement/result),
 *     each with a release function void f(void*);
 *   - errors are remembered in the connection or statement and queried with
 *     csq_pg_errcode/csq_pg_errmsg;
 *   - parameters are collected with csq_pg_stmt_bind_* and sent in one
 *     PQexecParams call;
 *   - BLOB columns (bytea) are copied into a buffer supplied by Cres.
 *
 * Cres loads all extern libraries before main (chapter 15, R-15.12). The bridge therefore
 * does not link against libpq but loads it on the first connect, so programs that only use
 * another driver need no PostgreSQL installation:
 *
 *   - Windows: libpq.dll (search path, then %ProgramFiles%\PostgreSQL)
 *   - Linux:   libpq.so.5
 *   - macOS:   libpq.5.dylib
 *
 * The environment variable CRESSQL_POSTGRES_LIBRARY names a specific file.
 *
 * Build: the Cres compiler builds this file along (nativeLibraries in cres.yaml); neither
 * headers nor libraries of PostgreSQL are needed.
 */
#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define CSQ_API __declspec(dllexport)
#else
#include <dlfcn.h>
#define CSQ_API __attribute__((visibility("default")))
#endif

/* ---------------------------------------------------------------- libpq interface */

/* The part of libpq-fe.h used here. These types and numbers belong to the stable ABI of
 * libpq 5 (libpq.so.5 since PostgreSQL 8.2). */
typedef struct pg_conn PGconn;
typedef struct pg_result PGresult;
typedef unsigned int Oid;
typedef int ExecStatusType;
typedef void (*PQnoticeProcessor)(void *arg, const char *message);

#define CONNECTION_OK 0
#define PGRES_EMPTY_QUERY 0
#define PGRES_COMMAND_OK 1
#define PGRES_TUPLES_OK 2
#define PQTRANS_IDLE 0
#define PQERRORS_DEFAULT 1
#define PG_DIAG_SQLSTATE 'C'

/* functions of the client library: return type, name, parameters */
#define CSQ_PG_FUNCS(X)                                                                  \
    X(PGconn *, PQconnectdb, (const char *))                                             \
    X(void, PQfinish, (PGconn *))                                                        \
    X(int, PQstatus, (const PGconn *))                                                   \
    X(char *, PQerrorMessage, (const PGconn *))                                          \
    X(int, PQsetErrorVerbosity, (PGconn *, int))                                         \
    X(PQnoticeProcessor, PQsetNoticeProcessor, (PGconn *, PQnoticeProcessor, void *))    \
    X(int, PQsetClientEncoding, (PGconn *, const char *))                                \
    X(const char *, PQparameterStatus, (const PGconn *, const char *))                   \
    X(int, PQserverVersion, (const PGconn *))                                            \
    X(int, PQtransactionStatus, (const PGconn *))                                        \
    X(PGresult *, PQexec, (PGconn *, const char *))                                      \
    X(PGresult *, PQprepare, (PGconn *, const char *, const char *, int, const Oid *))   \
    X(PGresult *, PQexecPrepared, (PGconn *, const char *, int, const char *const *,     \
                                   const int *, const int *, int))                       \
    X(ExecStatusType, PQresultStatus, (const PGresult *))                                \
    X(char *, PQresultErrorMessage, (const PGresult *))                                  \
    X(char *, PQresultErrorField, (const PGresult *, int))                               \
    X(void, PQclear, (PGresult *))                                                       \
    X(int, PQntuples, (const PGresult *))                                                \
    X(int, PQnfields, (const PGresult *))                                                \
    X(char *, PQfname, (const PGresult *, int))                                          \
    X(Oid, PQftype, (const PGresult *, int))                                             \
    X(char *, PQcmdStatus, (PGresult *))                                                 \
    X(char *, PQcmdTuples, (PGresult *))                                                 \
    X(char *, PQgetvalue, (const PGresult *, int, int))                                  \
    X(int, PQgetlength, (const PGresult *, int, int))                                    \
    X(int, PQgetisnull, (const PGresult *, int, int))

/* pointers with the names of the functions, so that the calls below read as usual */
#define CSQ_DECLARE(ret, name, params) static ret(*name) params;
CSQ_PG_FUNCS(CSQ_DECLARE)
#undef CSQ_DECLARE

/* ---------------------------------------------------------------- loading libpq */

static bool csq_loaded = false;
static char csq_load_message[1536] = "";

#if defined(_WIN32)
typedef HMODULE csq_lib_t;
static csq_lib_t csq_lib_open(const char *name) {
    wchar_t wide[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 1024) == 0) {
        return NULL;
    }
    /* With a full path, libssl and the other DLLs libpq needs are found next to it. */
    bool full = wide[0] != L'\0' && (wide[1] == L':' || (wide[0] == L'\\' && wide[1] == L'\\'));
    return LoadLibraryExW(wide, NULL, full ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
}
static void *csq_lib_symbol(csq_lib_t lib, const char *name) {
    return (void *)GetProcAddress(lib, name);
}
static void csq_lib_close(csq_lib_t lib) { FreeLibrary(lib); }
static const char *const csq_candidates[] = {"libpq.dll", NULL};
#else
typedef void *csq_lib_t;
static csq_lib_t csq_lib_open(const char *name) { return dlopen(name, RTLD_NOW | RTLD_LOCAL); }
static void *csq_lib_symbol(csq_lib_t lib, const char *name) { return dlsym(lib, name); }
static void csq_lib_close(csq_lib_t lib) { dlclose(lib); }
#if defined(__APPLE__)
static const char *const csq_candidates[] = {
    "libpq.5.dylib", "libpq.dylib", "/opt/homebrew/opt/libpq/lib/libpq.5.dylib",
    "/usr/local/opt/libpq/lib/libpq.5.dylib",
    "/Applications/Postgres.app/Contents/Versions/latest/lib/libpq.5.dylib", NULL};
#else
static const char *const csq_candidates[] = {"libpq.so.5", "libpq.so", NULL};
#endif
#endif

/* resolves all symbols; NULL on success, otherwise the name of the missing one */
static const char *csq_resolve(csq_lib_t lib) {
#define CSQ_RESOLVE(ret, name, params)                                                   \
    name = (ret(*) params)csq_lib_symbol(lib, #name);                                    \
    if (name == NULL) {                                                                  \
        return #name;                                                                    \
    }
    CSQ_PG_FUNCS(CSQ_RESOLVE)
#undef CSQ_RESOLVE
    return NULL;
}

static bool csq_try_library(const char *name, char *tried, size_t tried_size) {
    csq_lib_t lib = csq_lib_open(name);
    size_t used = strlen(tried);
    if (lib == NULL) {
        snprintf(tried + used, tried_size - used, "%s%s", used > 0 ? ", " : "", name);
        return false;
    }
    const char *missing = csq_resolve(lib);
    if (missing != NULL) {
        snprintf(tried + used, tried_size - used, "%s%s (no %s)", used > 0 ? ", " : "", name,
                 missing);
        csq_lib_close(lib);
        return false;
    }
    return true;
}

#if defined(_WIN32)
/* The PostgreSQL installer does not extend PATH: look in its default folders,
 * %ProgramFiles%\PostgreSQL\<version>\bin (newest first) and %ProgramFiles%\PostgreSQL\bin. */
static bool csq_try_installed(char *tried, size_t tried_size) {
    wchar_t wide[512];
    char base[1024];
    char path[1200];
    DWORD n = GetEnvironmentVariableW(L"ProgramFiles", wide, 512);
    if (n == 0 || n >= 512 ||
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, base, sizeof base, NULL, NULL) == 0) {
        return false;
    }
    for (int version = 40; version >= 9; version--) {
        if (version > 9) {
            snprintf(path, sizeof path, "%s\\PostgreSQL\\%d\\bin\\libpq.dll", base, version);
        } else {
            snprintf(path, sizeof path, "%s\\PostgreSQL\\bin\\libpq.dll", base);
        }
        if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 512) != 0 &&
            GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES &&
            csq_try_library(path, tried, tried_size)) {
            return true;
        }
    }
    return false;
}
#endif

/* Loads libpq once; a failed attempt is repeated on the next connect. */
static bool csq_load(void) {
    if (csq_loaded) {
        return true;
    }
    char tried[1024] = "";
    const char *env = getenv("CRESSQL_POSTGRES_LIBRARY");
    bool ok = false;
    if (env != NULL && env[0] != '\0') {
        ok = csq_try_library(env, tried, sizeof tried);
    } else {
        for (size_t i = 0; csq_candidates[i] != NULL && !ok; i++) {
            ok = csq_try_library(csq_candidates[i], tried, sizeof tried);
        }
#if defined(_WIN32)
        if (!ok) {
            ok = csq_try_installed(tried, sizeof tried);
        }
#endif
    }
    if (!ok) {
        snprintf(csq_load_message, sizeof csq_load_message,
                 "PostgreSQL client library not found (tried %s); install libpq or name it "
                 "with CRESSQL_POSTGRES_LIBRARY",
                 tried);
        return false;
    }
    csq_loaded = true;
    return true;
}

/* ---------------------------------------------------------------- helpers */

static char *csq_strdup(const char *text) {
    if (text == NULL) {
        return NULL;
    }
    size_t n = strlen(text) + 1;
    char *out = (char *)malloc(n);
    if (out != NULL) {
        memcpy(out, text, n);
    }
    return out;
}

/* SQLSTATE is usually numeric ("23505"). Codes with letters ("22P02") are folded
 * into a stable number so that nativeCode stays useful. */
static int32_t csq_pg_code(const char *state) {
    if (state == NULL || *state == '\0') {
        return 0;
    }
    bool digits = true;
    for (const char *p = state; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p)) {
            digits = false;
            break;
        }
    }
    if (digits) {
        return (int32_t)strtol(state, NULL, 10);
    }
    int64_t value = 0;
    for (const char *p = state; *p != '\0'; p++) {
        int d;
        if (*p >= '0' && *p <= '9') {
            d = *p - '0';
        } else if (*p >= 'A' && *p <= 'Z') {
            d = *p - 'A' + 10;
        } else if (*p >= 'a' && *p <= 'z') {
            d = *p - 'a' + 10;
        } else {
            continue;
        }
        value = value * 36 + d;
    }
    return (int32_t)value;
}

/* ---------------------------------------------------------------- connection */

typedef struct CsqPgConn {
    PGconn *conn;
    int32_t rc;       /* last SQLSTATE as a number, 0 if unknown */
    char *message;    /* own message; PQerrorMessage is used when NULL */
    char version[32]; /* fallback for csq_pg_version */
} CsqPgConn;

static void csq_pg_set_error(CsqPgConn *c, const char *state, const char *message) {
    if (c == NULL) {
        return;
    }
    free(c->message);
    c->message = csq_strdup(message);
    c->rc = csq_pg_code(state);
}

static void csq_pg_clear_error(CsqPgConn *c) {
    if (c == NULL) {
        return;
    }
    free(c->message);
    c->message = NULL;
    c->rc = 0;
}

static void csq_pg_set_result_error(CsqPgConn *c, PGresult *r) {
    const char *state = r != NULL ? PQresultErrorField(r, PG_DIAG_SQLSTATE) : NULL;
    const char *message = r != NULL ? PQresultErrorMessage(r) : NULL;
    if (message == NULL || *message == '\0') {
        message = c != NULL && c->conn != NULL ? PQerrorMessage(c->conn) : "PostgreSQL error";
    }
    csq_pg_set_error(c, state, message);
}

static void csq_pg_notice(void *arg, const char *message) {
    (void)arg;
    (void)message;
}

/* Opens a connection from a libpq conninfo string. Always returns a handle unless
 * memory is exhausted; csq_pg_status tells whether connecting succeeded. */
CSQ_API void *csq_pg_open(const char *conninfo) {
    CsqPgConn *c = (CsqPgConn *)calloc(1, sizeof(CsqPgConn));
    if (c == NULL) {
        return NULL;
    }
    if (!csq_load()) {
        csq_pg_set_error(c, NULL, csq_load_message);
        return c;
    }
    c->conn = PQconnectdb(conninfo != NULL ? conninfo : "");
    if (c->conn == NULL) {
        csq_pg_set_error(c, NULL, "out of memory");
        return c;
    }
    if (PQstatus(c->conn) != CONNECTION_OK) {
        csq_pg_set_error(c, NULL, PQerrorMessage(c->conn));
        return c;
    }
    PQsetErrorVerbosity(c->conn, PQERRORS_DEFAULT);
    /* Notices (for example from DROP TABLE IF EXISTS) should not go to stderr. */
    PQsetNoticeProcessor(c->conn, csq_pg_notice, NULL);
    /* The library exchanges UTF-8 text with Cres. */
    if (PQsetClientEncoding(c->conn, "UTF8") != 0) {
        csq_pg_set_error(c, NULL, PQerrorMessage(c->conn));
        return c;
    }
    csq_pg_clear_error(c);
    return c;
}

CSQ_API void csq_pg_close(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL) {
        return;
    }
    if (c->conn != NULL) {
        PQfinish(c->conn);
        c->conn = NULL;
    }
}

CSQ_API void csq_pg_free(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL) {
        return;
    }
    csq_pg_close(c);
    free(c->message);
    free(c);
}

CSQ_API bool csq_pg_is_open(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    return c != NULL && c->conn != NULL && PQstatus(c->conn) == CONNECTION_OK;
}

/* 0 = CONNECTION_OK, see ConnStatusType in libpq-fe.h */
CSQ_API int32_t csq_pg_status(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL || c->conn == NULL) {
        return -1;
    }
    return (int32_t)PQstatus(c->conn);
}

CSQ_API int32_t csq_pg_errcode(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    return c != NULL ? c->rc : 0;
}

CSQ_API const char *csq_pg_errmsg(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL) {
        return "";
    }
    if (c->message != NULL) {
        return c->message;
    }
    if (c->conn != NULL) {
        return PQerrorMessage(c->conn);
    }
    return "";
}

CSQ_API const char *csq_pg_version(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL || c->conn == NULL) {
        return "";
    }
    const char *v = PQparameterStatus(c->conn, "server_version");
    if (v != NULL) {
        return v;
    }
    int n = PQserverVersion(c->conn);
    snprintf(c->version, sizeof(c->version), "%d.%d", n / 10000, (n / 100) % 100);
    return c->version;
}

CSQ_API int32_t csq_pg_server_version(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    return c != NULL && c->conn != NULL ? (int32_t)PQserverVersion(c->conn) : 0;
}

/* PQtransactionStatus: 0 idle, 1 active, 2 in transaction, 3 failed transaction,
 * 4 unknown. */
CSQ_API int32_t csq_pg_transaction_status(void *h) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL || c->conn == NULL) {
        return 4;
    }
    return (int32_t)PQtransactionStatus(c->conn);
}

static int32_t csq_pg_simple(CsqPgConn *c, const char *sql) {
    if (c == NULL || c->conn == NULL) {
        return -1;
    }
    PGresult *r = PQexec(c->conn, sql);
    if (r == NULL) {
        csq_pg_set_error(c, NULL, "out of memory");
        return -1;
    }
    ExecStatusType st = PQresultStatus(r);
    if (st != PGRES_COMMAND_OK && st != PGRES_TUPLES_OK && st != PGRES_EMPTY_QUERY) {
        csq_pg_set_result_error(c, r);
        PQclear(r);
        return -1;
    }
    PQclear(r);
    csq_pg_clear_error(c);
    return 0;
}

/* Executes one or more statements without parameters and returns the number of
 * rows changed by the last one; -1 on error. */
CSQ_API int64_t csq_pg_exec(void *h, const char *sql) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL || c->conn == NULL) {
        return -1;
    }
    PGresult *r = PQexec(c->conn, sql);
    if (r == NULL) {
        csq_pg_set_error(c, NULL, "out of memory");
        return -1;
    }
    ExecStatusType st = PQresultStatus(r);
    if (st != PGRES_COMMAND_OK && st != PGRES_TUPLES_OK && st != PGRES_EMPTY_QUERY) {
        csq_pg_set_result_error(c, r);
        PQclear(r);
        return -1;
    }
    int64_t changes = 0;
    const char *tuples = PQcmdTuples(r);
    if (tuples != NULL && *tuples != '\0') {
        changes = (int64_t)strtoll(tuples, NULL, 10);
    }
    PQclear(r);
    csq_pg_clear_error(c);
    return changes;
}

CSQ_API int32_t csq_pg_set_read_only(void *h, bool on) {
    return csq_pg_simple((CsqPgConn *)h,
                         on ? "SET default_transaction_read_only = on"
                            : "SET default_transaction_read_only = off");
}

CSQ_API int32_t csq_pg_set_lock_timeout(void *h, int32_t millis) {
    char sql[96];
    if (millis < 0) {
        millis = 0;
    }
    snprintf(sql, sizeof(sql), "SET lock_timeout = '%dms'", (int)millis);
    return csq_pg_simple((CsqPgConn *)h, sql);
}

/* ---------------------------------------------------------------- statement */

typedef struct CsqPgStmt {
    CsqPgConn *conn;
    char *sql;
    char name[32];  /* server-side prepared statement name */
    bool prepared;
    int32_t nparams;
    char **values;  /* text representation, NULL for SQL NULL */
    bool *bound;    /* distinguishes an unbound parameter from a bound NULL */
    PGresult *result;
    int32_t row;    /* -1 before the first row */
    int32_t rows;
    int32_t columns;
    int64_t changes;
    int32_t rc;
    char *message;
    char *command;  /* command tag of the last execution ("INSERT 0 1", ...) */
    bool last_id_done;
    bool has_last_id;
    int64_t last_id;
} CsqPgStmt;

static void csq_pg_stmt_set_error(CsqPgStmt *s, int32_t code, const char *message) {
    if (s == NULL) {
        return;
    }
    free(s->message);
    s->message = csq_strdup(message);
    s->rc = code;
}

static void csq_pg_stmt_clear_error(CsqPgStmt *s) {
    if (s == NULL) {
        return;
    }
    free(s->message);
    s->message = NULL;
    s->rc = 0;
}

static void csq_pg_stmt_clear_result(CsqPgStmt *s) {
    if (s == NULL) {
        return;
    }
    if (s->result != NULL) {
        PQclear(s->result);
        s->result = NULL;
    }
    s->row = -1;
    s->rows = 0;
    s->columns = 0;
}

static void csq_pg_stmt_reset_bindings(CsqPgStmt *s) {
    if (s == NULL) {
        return;
    }
    for (int32_t i = 0; i < s->nparams; i++) {
        free(s->values[i]);
        s->values[i] = NULL;
        s->bound[i] = false;
    }
}

/* Prepares a statement. The SQL already contains PostgreSQL placeholders ($1, $2,
 * ...); nparams is the highest placeholder number. */
CSQ_API void *csq_pg_prepare(void *h, const char *sql, int32_t nparams) {
    CsqPgConn *c = (CsqPgConn *)h;
    if (c == NULL || c->conn == NULL) {
        return NULL;
    }
    if (nparams < 0 || nparams > 65535) {
        csq_pg_set_error(c, NULL, "too many parameters");
        return NULL;
    }
    CsqPgStmt *s = (CsqPgStmt *)calloc(1, sizeof(CsqPgStmt));
    if (s == NULL) {
        csq_pg_set_error(c, NULL, "out of memory");
        return NULL;
    }
    s->conn = c;
    s->sql = csq_strdup(sql != NULL ? sql : "");
    s->nparams = nparams;
    s->row = -1;
    if (s->sql == NULL) {
        free(s);
        csq_pg_set_error(c, NULL, "out of memory");
        return NULL;
    }
    if (nparams > 0) {
        s->values = (char **)calloc((size_t)nparams, sizeof(char *));
        s->bound = (bool *)calloc((size_t)nparams, sizeof(bool));
        if (s->values == NULL || s->bound == NULL) {
            free(s->values);
            free(s->bound);
            free(s->sql);
            free(s);
            csq_pg_set_error(c, NULL, "out of memory");
            return NULL;
        }
    }
    /* Parse on the server now so syntax errors surface in prepare, like SQLite. */
    static unsigned long sequence = 0;
    sequence++;
    snprintf(s->name, sizeof(s->name), "csq_%lu", sequence);
    PGresult *r = PQprepare(c->conn, s->name, s->sql, nparams, NULL);
    if (r == NULL) {
        free(s->values);
        free(s->bound);
        free(s->sql);
        free(s);
        csq_pg_set_error(c, NULL, "out of memory");
        return NULL;
    }
    if (PQresultStatus(r) != PGRES_COMMAND_OK) {
        const char *state = PQresultErrorField(r, PG_DIAG_SQLSTATE);
        csq_pg_set_error(c, state, PQresultErrorMessage(r));
        PQclear(r);
        free(s->values);
        free(s->bound);
        free(s->sql);
        free(s);
        return NULL;
    }
    PQclear(r);
    s->prepared = true;
    csq_pg_stmt_clear_error(s);
    return s;
}

CSQ_API void csq_pg_stmt_free(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL) {
        return;
    }
    if (s->prepared && s->conn != NULL && s->conn->conn != NULL) {
        char sql[64];
        snprintf(sql, sizeof(sql), "DEALLOCATE %s", s->name);
        PGresult *r = PQexec(s->conn->conn, sql);
        if (r != NULL) {
            PQclear(r);
        }
    }
    csq_pg_stmt_clear_result(s);
    csq_pg_stmt_reset_bindings(s);
    free(s->values);
    free(s->bound);
    free(s->sql);
    free(s->message);
    free(s->command);
    free(s);
}

CSQ_API int32_t csq_pg_stmt_errcode(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    return s != NULL ? s->rc : 0;
}

CSQ_API const char *csq_pg_stmt_errmsg(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL) {
        return "";
    }
    if (s->message != NULL) {
        return s->message;
    }
    if (s->result != NULL) {
        return PQresultErrorMessage(s->result);
    }
    return "";
}

static bool csq_pg_bind_ready(CsqPgStmt *s, int32_t i) {
    if (s == NULL || i < 1 || i > s->nparams) {
        if (s != NULL) {
            csq_pg_stmt_set_error(s, 0, "parameter position out of range");
        }
        return false;
    }
    return true;
}

static int32_t csq_pg_bind_text(CsqPgStmt *s, int32_t i, const char *value) {
    if (!csq_pg_bind_ready(s, i)) {
        return -1;
    }
    int32_t k = i - 1;
    free(s->values[k]);
    s->values[k] = csq_strdup(value != NULL ? value : "");
    s->bound[k] = true;
    if (s->values[k] == NULL) {
        csq_pg_stmt_set_error(s, 0, "out of memory");
        return -1;
    }
    return 0;
}

CSQ_API int32_t csq_pg_stmt_bind_null(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (!csq_pg_bind_ready(s, i)) {
        return -1;
    }
    int32_t k = i - 1;
    free(s->values[k]);
    s->values[k] = NULL;
    s->bound[k] = true;
    return 0;
}

CSQ_API int32_t csq_pg_stmt_bind_bool(void *h, int32_t i, bool value) {
    return csq_pg_bind_text((CsqPgStmt *)h, i, value ? "true" : "false");
}

CSQ_API int32_t csq_pg_stmt_bind_int64(void *h, int32_t i, int64_t value) {
    char text[32];
    snprintf(text, sizeof(text), "%lld", (long long)value);
    return csq_pg_bind_text((CsqPgStmt *)h, i, text);
}

CSQ_API int32_t csq_pg_stmt_bind_double(void *h, int32_t i, double value) {
    char text[64];
    /* 17 significant digits round-trip an IEEE double. */
    snprintf(text, sizeof(text), "%.17g", value);
    return csq_pg_bind_text((CsqPgStmt *)h, i, text);
}

CSQ_API int32_t csq_pg_stmt_bind_text(void *h, int32_t i, const char *value) {
    return csq_pg_bind_text((CsqPgStmt *)h, i, value);
}

CSQ_API int32_t csq_pg_stmt_bind_blob(void *h, int32_t i, const uint8_t *data, size_t n) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (!csq_pg_bind_ready(s, i)) {
        return -1;
    }
    static const char hex[] = "0123456789abcdef";
    if (n > (size_t)0x7fffffff / 2) {
        csq_pg_stmt_set_error(s, 0, "BLOB is too large");
        return -1;
    }
    size_t len = 2 + n * 2;
    char *text = (char *)malloc(len + 1);
    if (text == NULL) {
        csq_pg_stmt_set_error(s, 0, "out of memory");
        return -1;
    }
    text[0] = '\\';
    text[1] = 'x';
    for (size_t k = 0; k < n; k++) {
        text[2 + k * 2] = hex[(data[k] >> 4) & 0x0f];
        text[3 + k * 2] = hex[data[k] & 0x0f];
    }
    text[len] = '\0';
    int32_t k = i - 1;
    free(s->values[k]);
    s->values[k] = text;
    s->bound[k] = true;
    return 0;
}

CSQ_API int32_t csq_pg_stmt_clear_bindings(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL) {
        return -1;
    }
    csq_pg_stmt_reset_bindings(s);
    return 0;
}

/* Executes the statement and returns the number of result columns, or -1 on error. */
CSQ_API int32_t csq_pg_stmt_exec(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->conn == NULL || s->conn->conn == NULL) {
        return -1;
    }
    csq_pg_stmt_clear_result(s);
    free(s->command);
    s->command = NULL;
    s->last_id_done = false;
    s->has_last_id = false;
    s->last_id = 0;
    csq_pg_stmt_clear_error(s);
    for (int32_t i = 0; i < s->nparams; i++) {
        if (!s->bound[i]) {
            csq_pg_stmt_set_error(s, 0, "a parameter has no value");
            return -1;
        }
    }
    PGresult *r = PQexecPrepared(s->conn->conn, s->name, s->nparams,
                                 (const char *const *)s->values, NULL, NULL, 0);
    if (r == NULL) {
        csq_pg_stmt_set_error(s, 0, "out of memory");
        return -1;
    }
    ExecStatusType st = PQresultStatus(r);
    if (st != PGRES_COMMAND_OK && st != PGRES_TUPLES_OK && st != PGRES_EMPTY_QUERY) {
        const char *state = PQresultErrorField(r, PG_DIAG_SQLSTATE);
        csq_pg_stmt_set_error(s, csq_pg_code(state), PQresultErrorMessage(r));
        csq_pg_set_result_error(s->conn, r);
        PQclear(r);
        return -1;
    }
    s->result = r;
    s->row = -1;
    s->rows = PQntuples(r);
    s->columns = PQnfields(r);
    s->command = csq_strdup(PQcmdStatus(r));
    const char *tuples = PQcmdTuples(r);
    s->changes = (tuples != NULL && *tuples != '\0') ? (int64_t)strtoll(tuples, NULL, 10) : 0;
    csq_pg_clear_error(s->conn);
    return s->columns;
}

/* 1 = a row is available, 0 = end of result, -1 = error */
CSQ_API int32_t csq_pg_stmt_fetch_next(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL) {
        return 0;
    }
    if (s->row + 1 < s->rows) {
        s->row++;
        return 1;
    }
    s->row = s->rows;
    return 0;
}

CSQ_API int64_t csq_pg_stmt_column_count(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    return s != NULL ? s->columns : 0;
}

CSQ_API const char *csq_pg_stmt_column_name(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || i < 0 || i >= s->columns) {
        return "";
    }
    const char *name = PQfname(s->result, i);
    return name != NULL ? name : "";
}

/* PostgreSQL type OID of a result column, see pg_type.h */
CSQ_API uint32_t csq_pg_stmt_column_type(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || i < 0 || i >= s->columns) {
        return 0;
    }
    return (uint32_t)PQftype(s->result, i);
}

CSQ_API bool csq_pg_stmt_column_is_null(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || s->row < 0 || s->row >= s->rows || i < 0 ||
        i >= s->columns) {
        return true;
    }
    return PQgetisnull(s->result, s->row, i) != 0;
}

CSQ_API int64_t csq_pg_stmt_column_int64(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || s->row < 0 || s->row >= s->rows) {
        return 0;
    }
    const char *v = PQgetvalue(s->result, s->row, i);
    return v != NULL ? (int64_t)strtoll(v, NULL, 10) : 0;
}

CSQ_API double csq_pg_stmt_column_double(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || s->row < 0 || s->row >= s->rows) {
        return 0.0;
    }
    const char *v = PQgetvalue(s->result, s->row, i);
    return v != NULL ? strtod(v, NULL) : 0.0;
}

CSQ_API const char *csq_pg_stmt_column_text(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || s->row < 0 || s->row >= s->rows) {
        return "";
    }
    const char *v = PQgetvalue(s->result, s->row, i);
    return v != NULL ? v : "";
}

/* Decoded length of a bytea value. PostgreSQL returns bytea in hex format
 * ("\\x00ff") by default; the older escape format is handled as well. */
static size_t csq_pg_bytea_size(const char *v, int len) {
    if (v == NULL || len <= 0) {
        return 0;
    }
    if (len >= 2 && v[0] == '\\' && v[1] == 'x') {
        return (size_t)(len - 2) / 2;
    }
    size_t n = 0;
    int i = 0;
    while (i < len) {
        if (v[i] == '\\') {
            if (i + 1 < len && v[i + 1] == '\\') {
                i += 2;
            } else if (i + 3 < len && v[i + 1] >= '0' && v[i + 1] <= '7' &&
                       v[i + 2] >= '0' && v[i + 2] <= '7' && v[i + 3] >= '0' &&
                       v[i + 3] <= '7') {
                i += 4;
            } else {
                i += 2;
            }
        } else {
            i++;
        }
        n++;
    }
    return n;
}

CSQ_API int64_t csq_pg_stmt_column_bytes(void *h, int32_t i) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || s->row < 0 || s->row >= s->rows) {
        return 0;
    }
    int len = PQgetlength(s->result, s->row, i);
    const char *v = PQgetvalue(s->result, s->row, i);
    if (v == NULL) {
        return 0;
    }
    return (int64_t)csq_pg_bytea_size(v, len);
}

static int csq_pg_hex(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

CSQ_API void csq_pg_stmt_column_blob_copy(void *h, int32_t i, uint8_t *buf, size_t n) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL || s->result == NULL || s->row < 0 || s->row >= s->rows || buf == NULL ||
        n == 0) {
        return;
    }
    int len = PQgetlength(s->result, s->row, i);
    const char *v = PQgetvalue(s->result, s->row, i);
    if (v == NULL || len <= 0) {
        return;
    }
    size_t out = 0;
    if (len >= 2 && v[0] == '\\' && v[1] == 'x') {
        for (int k = 2; k + 1 < len && out < n; k += 2) {
            int hi = csq_pg_hex(v[k]);
            int lo = csq_pg_hex(v[k + 1]);
            if (hi < 0 || lo < 0) {
                break;
            }
            buf[out++] = (uint8_t)((hi << 4) | lo);
        }
        return;
    }
    int k = 0;
    while (k < len && out < n) {
        if (v[k] == '\\') {
            if (k + 1 < len && v[k + 1] == '\\') {
                buf[out++] = (uint8_t)'\\';
                k += 2;
            } else if (k + 3 < len && v[k + 1] >= '0' && v[k + 1] <= '7' &&
                       v[k + 2] >= '0' && v[k + 2] <= '7' && v[k + 3] >= '0' &&
                       v[k + 3] <= '7') {
                int value = (v[k + 1] - '0') * 64 + (v[k + 2] - '0') * 8 + (v[k + 3] - '0');
                buf[out++] = (uint8_t)value;
                k += 4;
            } else {
                k += 2;
            }
        } else {
            buf[out++] = (uint8_t)v[k++];
        }
    }
}

CSQ_API int64_t csq_pg_stmt_rows_affected(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    return s != NULL ? s->changes : 0;
}

CSQ_API int64_t csq_pg_stmt_size(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    return s != NULL ? s->rows : 0;
}

/* lastval() only after an INSERT in autocommit mode: inside a transaction a failed
 * lastval() would abort the transaction. Use INSERT ... RETURNING id there. */
static void csq_pg_stmt_compute_last_id(CsqPgStmt *s) {
    if (s == NULL || s->last_id_done) {
        return;
    }
    s->last_id_done = true;
    s->has_last_id = false;
    s->last_id = 0;
    if (s->conn == NULL || s->conn->conn == NULL || s->command == NULL) {
        return;
    }
    if (strncmp(s->command, "INSERT ", 7) != 0) {
        return;
    }
    if (PQtransactionStatus(s->conn->conn) != PQTRANS_IDLE) {
        return;
    }
    PGresult *r = PQexec(s->conn->conn, "SELECT lastval()");
    if (r != NULL) {
        if (PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) > 0 && !PQgetisnull(r, 0, 0)) {
            s->last_id = (int64_t)strtoll(PQgetvalue(r, 0, 0), NULL, 10);
            s->has_last_id = true;
        }
        PQclear(r);
    }
}

CSQ_API bool csq_pg_stmt_has_last_insert_id(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    csq_pg_stmt_compute_last_id(s);
    return s != NULL && s->has_last_id;
}

CSQ_API int64_t csq_pg_stmt_last_insert_id(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    csq_pg_stmt_compute_last_id(s);
    return s != NULL && s->has_last_id ? s->last_id : 0;
}

/* Releases the result; bindings remain so the statement can run again. */
CSQ_API void csq_pg_stmt_finish(void *h) {
    CsqPgStmt *s = (CsqPgStmt *)h;
    if (s == NULL) {
        return;
    }
    csq_pg_stmt_clear_result(s);
}
