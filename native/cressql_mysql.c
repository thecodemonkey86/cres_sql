/*
 * cressql_mysql: C-Brücke zwischen creslib.sql (Cres) und MySQL bzw. MariaDB.
 *
 * Cres lädt alle extern-Bibliotheken vor main (Kapitel 15, R-15.12). Damit Programme, die nur
 * SQLite benutzen, keine MySQL-Installation brauchen, bindet diese Brücke nicht gegen die
 * Client-Bibliothek, sondern lädt sie erst beim ersten Verbindungsaufbau zur Laufzeit:
 *
 *   - Windows: libmysql.dll (MySQL), libmariadb.dll (MariaDB Connector/C)
 *   - Linux:   libmysqlclient.so.N, libmariadb.so.3
 *   - macOS:   libmysqlclient.dylib, libmariadb.dylib
 *
 * Die Umgebungsvariable CRESSQL_MYSQL_LIBRARY oder die Verbindungsoption CLIENT_LIBRARY nennen
 * eine bestimmte Datei. Beide Bibliotheken haben dieselbe C-Schnittstelle; die wenigen
 * Strukturen, die die Brücke selbst anlegt oder liest (MYSQL_BIND, MYSQL_FIELD), sind in
 * MySQL ab 5.1 und MariaDB Connector/C gleich aufgebaut und hier nachgebildet.
 *
 * Wie in cressql_sqlite.c gibt es zwei Handles: CsqMy (Verbindung) und CsqMyStmt (Anweisung).
 * Anweisungen werden auf dem Server vorbereitet (mysql_stmt_*); Anweisungen, die MySQL nicht
 * vorbereiten kann (Fehler 1295), laufen ohne Platzhalter über das Textprotokoll. Ergebnisse
 * werden immer ganz zum Client geholt (store_result), damit mehrere Abfragen einer Verbindung
 * gleichzeitig offen sein können.
 *
 * Bauen: Der Cres-Compiler übersetzt diese Datei mit (nativeLibraries in cres.yaml); es werden
 * weder Header noch Bibliotheken von MySQL gebraucht.
 */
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

/* ---------------------------------------------------------------- Schnittstelle von MySQL */

typedef struct MYSQL MYSQL;
typedef struct MYSQL_RES MYSQL_RES;
typedef struct MYSQL_STMT MYSQL_STMT;
typedef char **MYSQL_ROW;
typedef unsigned char my_bool_t; /* my_bool (char) in MariaDB, bool in MySQL 8: beide 1 Byte */
typedef unsigned long long my_ulonglong_t;

typedef struct CsqMyField {
    char *name;
    char *org_name;
    char *table;
    char *org_table;
    char *db;
    char *catalog;
    char *def;
    unsigned long length;
    unsigned long max_length;
    unsigned int name_length;
    unsigned int org_name_length;
    unsigned int table_length;
    unsigned int org_table_length;
    unsigned int db_length;
    unsigned int catalog_length;
    unsigned int def_length;
    unsigned int flags;
    unsigned int decimals;
    unsigned int charsetnr;
    int type;
    void *extension;
} CsqMyField;

typedef struct CsqMyBind {
    unsigned long *length;
    my_bool_t *is_null;
    void *buffer;
    my_bool_t *error;
    unsigned char *row_ptr;
    void (*store_param_func)(void *, void *);
    void (*fetch_result)(void *, void *, unsigned char **);
    void (*skip_result)(void *, void *, unsigned char **);
    unsigned long buffer_length;
    unsigned long offset;
    unsigned long length_value;
    unsigned int param_number;
    unsigned int pack_length;
    int buffer_type;
    my_bool_t error_value;
    my_bool_t is_unsigned;
    my_bool_t long_data_used;
    my_bool_t is_null_value;
    void *extension;
} CsqMyBind;

enum {
    T_DECIMAL = 0, T_TINY = 1, T_SHORT = 2, T_LONG = 3, T_FLOAT = 4, T_DOUBLE = 5, T_NULL = 6,
    T_TIMESTAMP = 7, T_LONGLONG = 8, T_INT24 = 9, T_DATE = 10, T_TIME = 11, T_DATETIME = 12,
    T_YEAR = 13, T_NEWDATE = 14, T_VARCHAR = 15, T_BIT = 16, T_TIMESTAMP2 = 17, T_DATETIME2 = 18,
    T_TIME2 = 19, T_JSON = 245, T_NEWDECIMAL = 246, T_ENUM = 247, T_SET = 248, T_TINY_BLOB = 249,
    T_MEDIUM_BLOB = 250, T_LONG_BLOB = 251, T_BLOB = 252, T_VAR_STRING = 253, T_STRING = 254,
    T_GEOMETRY = 255
};

#define F_NOT_NULL 1u
#define F_PRI_KEY 2u
#define F_UNSIGNED 32u
#define F_ENUM 256u
#define F_AUTO_INCREMENT 512u
#define F_SET 2048u
#define CHARSET_BINARY 63u

#define OPT_CONNECT_TIMEOUT 0
#define OPT_COMPRESS 1
#define OPT_INIT_COMMAND 3
#define OPT_SET_CHARSET_NAME 7
#define OPT_READ_TIMEOUT 11
#define OPT_WRITE_TIMEOUT 12

#define CLIENT_FOUND_ROWS 2ul
#define CLIENT_MULTI_STATEMENTS (1ul << 16)
#define CLIENT_MULTI_RESULTS (1ul << 17)

#define MYSQL_NO_DATA 100
#define MYSQL_DATA_TRUNCATED 101

#define ER_UNSUPPORTED_PS 1295
#define CR_UNKNOWN_ERROR 2000
#define CR_OUT_OF_MEMORY 2008
#define CR_SERVER_GONE_ERROR 2006
#define CR_COMMANDS_OUT_OF_SYNC 2014

/* Funktionen der Client-Bibliothek: Rückgabetyp, Name, Parameter */
#define CSQ_MY_FUNCS(X)                                                                          \
    X(MYSQL *, mysql_init, (MYSQL *))                                                            \
    X(int, mysql_options, (MYSQL *, int, const void *))                                          \
    X(MYSQL *, mysql_real_connect, (MYSQL *, const char *, const char *, const char *,          \
                                    const char *, unsigned int, const char *, unsigned long))   \
    X(void, mysql_close, (MYSQL *))                                                              \
    X(unsigned int, mysql_errno, (MYSQL *))                                                      \
    X(const char *, mysql_error, (MYSQL *))                                                      \
    X(int, mysql_real_query, (MYSQL *, const char *, unsigned long))                             \
    X(MYSQL_RES *, mysql_store_result, (MYSQL *))                                                \
    X(void, mysql_free_result, (MYSQL_RES *))                                                    \
    X(unsigned int, mysql_field_count, (MYSQL *))                                                \
    X(int, mysql_next_result, (MYSQL *))                                                         \
    X(my_ulonglong_t, mysql_affected_rows, (MYSQL *))                                            \
    X(my_ulonglong_t, mysql_insert_id, (MYSQL *))                                                \
    X(unsigned int, mysql_num_fields, (MYSQL_RES *))                                             \
    X(my_ulonglong_t, mysql_num_rows, (MYSQL_RES *))                                             \
    X(CsqMyField *, mysql_fetch_field_direct, (MYSQL_RES *, unsigned int))                      \
    X(MYSQL_ROW, mysql_fetch_row, (MYSQL_RES *))                                                 \
    X(unsigned long *, mysql_fetch_lengths, (MYSQL_RES *))                                       \
    X(const char *, mysql_get_server_info, (MYSQL *))                                            \
    X(const char *, mysql_get_client_info, (void))                                               \
    X(MYSQL_STMT *, mysql_stmt_init, (MYSQL *))                                                  \
    X(int, mysql_stmt_prepare, (MYSQL_STMT *, const char *, unsigned long))                      \
    X(unsigned long, mysql_stmt_param_count, (MYSQL_STMT *))                                     \
    X(my_bool_t, mysql_stmt_bind_param, (MYSQL_STMT *, CsqMyBind *))                             \
    X(int, mysql_stmt_execute, (MYSQL_STMT *))                                                   \
    X(MYSQL_RES *, mysql_stmt_result_metadata, (MYSQL_STMT *))                                   \
    X(int, mysql_stmt_store_result, (MYSQL_STMT *))                                              \
    X(my_bool_t, mysql_stmt_bind_result, (MYSQL_STMT *, CsqMyBind *))                            \
    X(int, mysql_stmt_fetch, (MYSQL_STMT *))                                                     \
    X(int, mysql_stmt_fetch_column, (MYSQL_STMT *, CsqMyBind *, unsigned int, unsigned long))    \
    X(my_bool_t, mysql_stmt_free_result, (MYSQL_STMT *))                                         \
    X(my_bool_t, mysql_stmt_close, (MYSQL_STMT *))                                               \
    X(unsigned int, mysql_stmt_errno, (MYSQL_STMT *))                                            \
    X(const char *, mysql_stmt_error, (MYSQL_STMT *))                                            \
    X(my_ulonglong_t, mysql_stmt_affected_rows, (MYSQL_STMT *))                                  \
    X(my_ulonglong_t, mysql_stmt_insert_id, (MYSQL_STMT *))                                      \
    X(my_ulonglong_t, mysql_stmt_num_rows, (MYSQL_STMT *))                                       \
    X(unsigned int, mysql_stmt_field_count, (MYSQL_STMT *))

/* gibt es erst ab MySQL 5.5 / Connector/C 3; fehlt sie, bleiben weitere Ergebnisse von CALL ungelesen */
#define CSQ_MY_OPTIONAL_FUNCS(X) X(int, mysql_stmt_next_result, (MYSQL_STMT *))

#define CSQ_DECLARE(ret, name, params) static ret(*p_##name) params;
CSQ_MY_FUNCS(CSQ_DECLARE)
CSQ_MY_OPTIONAL_FUNCS(CSQ_DECLARE)
#undef CSQ_DECLARE

/* ---------------------------------------------------------------- Laden der Bibliothek */

static int csq_loaded = 0;            /* 0 noch nicht versucht, 1 geladen, -1 gescheitert */
static char csq_load_message[1024] = "";
static char csq_loaded_name[512] = "";

#if defined(_WIN32)
typedef HMODULE csq_lib_t;
static csq_lib_t csq_lib_open(const char *name) {
    wchar_t wide[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 1024) == 0) {
        return NULL;
    }
    return LoadLibraryW(wide);
}
static void *csq_lib_symbol(csq_lib_t lib, const char *name) {
    return (void *)GetProcAddress(lib, name);
}
static void csq_lib_close(csq_lib_t lib) { FreeLibrary(lib); }
static const char *const csq_candidates[] = {"libmysql.dll", "libmariadb.dll", NULL};
#else
typedef void *csq_lib_t;
static csq_lib_t csq_lib_open(const char *name) { return dlopen(name, RTLD_NOW | RTLD_LOCAL); }
static void *csq_lib_symbol(csq_lib_t lib, const char *name) { return dlsym(lib, name); }
static void csq_lib_close(csq_lib_t lib) { dlclose(lib); }
#if defined(__APPLE__)
static const char *const csq_candidates[] = {
    "libmysqlclient.dylib", "libmariadb.dylib", "libmysqlclient.24.dylib",
    "libmysqlclient.21.dylib", "libmariadb.3.dylib",
    "/opt/homebrew/opt/mysql-client/lib/libmysqlclient.dylib",
    "/opt/homebrew/opt/mariadb-connector-c/lib/mariadb/libmariadb.dylib",
    "/usr/local/opt/mysql-client/lib/libmysqlclient.dylib",
    "/usr/local/mysql/lib/libmysqlclient.dylib", NULL};
#else
static const char *const csq_candidates[] = {
    "libmysqlclient.so.24", "libmysqlclient.so.23", "libmysqlclient.so.22", "libmysqlclient.so.21",
    "libmysqlclient.so.20", "libmysqlclient.so.18", "libmariadb.so.3",     "libmysqlclient.so",
    "libmariadb.so",        NULL};
#endif
#endif

/* löst alle Symbole auf; NULL bei Erfolg, sonst der Name des fehlenden Symbols */
static const char *csq_resolve(csq_lib_t lib) {
#define CSQ_RESOLVE(ret, name, params)                                                           \
    p_##name = (ret(*) params)csq_lib_symbol(lib, #name);                                        \
    if (p_##name == NULL) {                                                                      \
        return #name;                                                                            \
    }
    CSQ_MY_FUNCS(CSQ_RESOLVE)
#undef CSQ_RESOLVE
#define CSQ_RESOLVE_OPTIONAL(ret, name, params)                                                  \
    p_##name = (ret(*) params)csq_lib_symbol(lib, #name);
    CSQ_MY_OPTIONAL_FUNCS(CSQ_RESOLVE_OPTIONAL)
#undef CSQ_RESOLVE_OPTIONAL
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
        snprintf(tried + used, tried_size - used, "%s%s (no %s)", used > 0 ? ", " : "", name, missing);
        csq_lib_close(lib);
        return false;
    }
    snprintf(csq_loaded_name, sizeof csq_loaded_name, "%s", name);
    return true;
}

/* Lädt die Client-Bibliothek einmal. library: Dateiname oder Pfad; leer = suchen. */
static bool csq_load(const char *library) {
    if (csq_loaded == 1) {
        return true;
    }
    char tried[768] = "";
    const char *env = getenv("CRESSQL_MYSQL_LIBRARY");
    bool ok = false;
    if (library != NULL && library[0] != '\0') {
        ok = csq_try_library(library, tried, sizeof tried);
    } else if (env != NULL && env[0] != '\0') {
        ok = csq_try_library(env, tried, sizeof tried);
    } else {
        for (size_t i = 0; csq_candidates[i] != NULL && !ok; i++) {
            ok = csq_try_library(csq_candidates[i], tried, sizeof tried);
        }
    }
    if (ok) {
        csq_loaded = 1;
        csq_load_message[0] = '\0';
        return true;
    }
    csq_loaded = -1;
    snprintf(csq_load_message, sizeof csq_load_message,
             "MySQL client library not found (tried %s); install the MySQL or MariaDB client "
             "library or name it with CRESSQL_MYSQL_LIBRARY or the option CLIENT_LIBRARY",
             tried);
    return false;
}

static char *csq_strdup(const char *s) {
    if (s == NULL) {
        return NULL;
    }
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d != NULL) {
        memcpy(d, s, n);
    }
    return d;
}

static const char *csq_or_null(const char *s) { return s != NULL && s[0] != '\0' ? s : NULL; }

/* ---------------------------------------------------------------- Verbindung */

typedef struct CsqMy {
    MYSQL *my;        /* NULL, wenn die Bibliothek fehlt, das Verbinden scheiterte oder geschlossen */
    bool connected;   /* csq_my_real_connect gelang */
    int refs;         /* das Handle selbst und jede noch lebende Anweisung */
    int rc;           /* letzter Fehlercode (mysql_errno), 0 = kein Fehler */
    char *message;
    int64_t affected; /* geänderte Zeilen der letzten Anweisung von csq_my_exec */
} CsqMy;

static void csq_my_set(CsqMy *c, int rc, const char *message) {
    free(c->message);
    c->message = rc != 0 ? csq_strdup(message != NULL ? message : "") : NULL;
    c->rc = rc;
}

static void csq_my_set_from_server(CsqMy *c) {
    unsigned int e = p_mysql_errno(c->my);
    csq_my_set(c, e != 0 ? (int)e : CR_UNKNOWN_ERROR, p_mysql_error(c->my));
}

static void csq_my_release(CsqMy *c) {
    if (--c->refs == 0) {
        free(c->message);
        free(c);
    }
}

/* Legt eine Verbindung an, noch ohne sie aufzubauen; lädt dazu die Client-Bibliothek.
 * library: Dateiname oder Pfad, leer = suchen. Gibt immer ein Handle zurück (außer bei
 * Speichermangel); fehlt die Bibliothek, meldet csq_my_errcode das. Weiter mit
 * csq_my_connect. */
CSQ_API void *csq_my_init(const char *library) {
    CsqMy *c = (CsqMy *)calloc(1, sizeof(CsqMy));
    if (c == NULL) {
        return NULL;
    }
    c->refs = 1;
    if (!csq_load(library)) {
        csq_my_set(c, CR_UNKNOWN_ERROR, csq_load_message);
        return c;
    }
    c->my = p_mysql_init(NULL);
    if (c->my == NULL) {
        csq_my_set(c, CR_OUT_OF_MEMORY, "out of memory");
    }
    return c;
}

static bool csq_my_require_unconnected(CsqMy *c) {
    if (c->my == NULL || c->connected) {
        csq_my_set(c, CR_COMMANDS_OUT_OF_SYNC, "connection cannot be configured now");
        return false;
    }
    return true;
}

/* Zeitgrenzen in Sekunden; 0 = Standard */
static int32_t csq_my_set_timeouts(void *h, int32_t connect_timeout, int32_t read_timeout,
                                   int32_t write_timeout) {
    CsqMy *c = (CsqMy *)h;
    if (!csq_my_require_unconnected(c)) {
        return c->rc;
    }
    unsigned int t;
    if (connect_timeout > 0) {
        t = (unsigned int)connect_timeout;
        p_mysql_options(c->my, OPT_CONNECT_TIMEOUT, &t);
    }
    if (read_timeout > 0) {
        t = (unsigned int)read_timeout;
        p_mysql_options(c->my, OPT_READ_TIMEOUT, &t);
    }
    if (write_timeout > 0) {
        t = (unsigned int)write_timeout;
        p_mysql_options(c->my, OPT_WRITE_TIMEOUT, &t);
    }
    return 0;
}

/* Textoption: 1 = Zeichensatz (MYSQL_SET_CHARSET_NAME), 2 = Anweisung nach dem Verbinden
 * (MYSQL_INIT_COMMAND). Leerer Text ändert nichts. */
static int32_t csq_my_set_text_option(void *h, int32_t which, const char *value) {
    CsqMy *c = (CsqMy *)h;
    if (!csq_my_require_unconnected(c)) {
        return c->rc;
    }
    if (value[0] == '\0') {
        return 0;
    }
    int option = which == 1 ? OPT_SET_CHARSET_NAME : which == 2 ? OPT_INIT_COMMAND : -1;
    if (option < 0 || p_mysql_options(c->my, option, value) != 0) {
        csq_my_set(c, CR_UNKNOWN_ERROR, "unsupported option");
        return c->rc;
    }
    return 0;
}

/* Baut die Verbindung auf: 0 oder ein Fehlercode (csq_my_errmsg). Leere Texte gelten als nicht
 * angegeben, port 0 als Standard. flags: 1 = CLIENT_FOUND_ROWS, 2 = mehrere Anweisungen in
 * csq_my_exec, 4 = Kompression. Scheitert es, ist das Handle danach geschlossen. */
static int32_t csq_my_real_connect(void *h, const char *host, const char *user,
                                   const char *password, const char *database, int32_t port,
                                   const char *socket, int32_t flags) {
    CsqMy *c = (CsqMy *)h;
    if (!csq_my_require_unconnected(c)) {
        return c->rc;
    }
    if (flags & 4) {
        p_mysql_options(c->my, OPT_COMPRESS, NULL);
    }
    unsigned long client = 0;
    if (flags & 1) {
        client |= CLIENT_FOUND_ROWS;
    }
    if (flags & 2) {
        client |= CLIENT_MULTI_STATEMENTS | CLIENT_MULTI_RESULTS;
    }
    if (p_mysql_real_connect(c->my, csq_or_null(host), csq_or_null(user), csq_or_null(password),
                             csq_or_null(database), port > 0 ? (unsigned int)port : 0,
                             csq_or_null(socket), client) == NULL) {
        csq_my_set_from_server(c);
        p_mysql_close(c->my);
        c->my = NULL;
        return c->rc;
    }
    c->connected = true;
    csq_my_set(c, 0, NULL);
    return 0;
}

/* Stellt die Verbindung ein und baut sie auf, in einem Aufruf: Zeitgrenzen, Zeichensatz, Anweisung
 * nach dem Verbinden, dann csq_my_real_connect. 0 oder ein Fehlercode (csq_my_errmsg). */
CSQ_API int32_t csq_my_connect(void *h, int32_t connect_timeout, int32_t read_timeout,
                               int32_t write_timeout, const char *charset, const char *init_command,
                               const char *host, const char *user, const char *password,
                               const char *database, int32_t port, const char *socket,
                               int32_t flags) {
    CsqMy *c = (CsqMy *)h;
    if (c->rc != 0) {
        return c->rc;
    }
    int32_t rc = csq_my_set_timeouts(h, connect_timeout, read_timeout, write_timeout);
    if (rc == 0) {
        rc = csq_my_set_text_option(h, 1, charset);
    }
    if (rc == 0) {
        rc = csq_my_set_text_option(h, 2, init_command);
    }
    if (rc == 0) {
        rc = csq_my_real_connect(h, host, user, password, database, port, socket, flags);
    }
    return rc;
}

/* Schließt die Verbindung. Noch lebende Anweisungen bleiben gültige Handles, melden aber
 * CR_SERVER_GONE_ERROR. */
CSQ_API void csq_my_close(void *h) {
    CsqMy *c = (CsqMy *)h;
    if (c->my != NULL) {
        p_mysql_close(c->my);
        c->my = NULL;
    }
    c->connected = false;
}

CSQ_API void csq_my_free(void *h) {
    CsqMy *c = (CsqMy *)h;
    if (c == NULL) {
        return;
    }
    csq_my_close(c);
    csq_my_release(c);
}

CSQ_API bool csq_my_is_open(void *h) {
    CsqMy *c = (CsqMy *)h;
    return c->my != NULL && c->connected;
}

CSQ_API int32_t csq_my_errcode(void *h) { return ((CsqMy *)h)->rc; }

CSQ_API const char *csq_my_errmsg(void *h) {
    CsqMy *c = (CsqMy *)h;
    return c->message != NULL ? c->message : "";
}

static bool csq_my_require(CsqMy *c) {
    if (c->my == NULL || !c->connected) {
        csq_my_set(c, CR_SERVER_GONE_ERROR, "database is not open");
        return false;
    }
    return true;
}

/* liest alle noch ausstehenden Ergebnisse der Verbindung und verwirft sie */
static void csq_my_drain(MYSQL *my) {
    while (p_mysql_next_result(my) == 0) {
        MYSQL_RES *r = p_mysql_store_result(my);
        if (r != NULL) {
            p_mysql_free_result(r);
        }
    }
}

/* Führt eine oder mehrere Anweisungen aus (mehrere nur mit flags & 2) und verwirft Ergebnismengen.
 * Bricht bei der ersten fehlerhaften Anweisung ab. */
CSQ_API int32_t csq_my_exec(void *h, const char *sql) {
    CsqMy *c = (CsqMy *)h;
    if (!csq_my_require(c)) {
        return c->rc;
    }
    if (p_mysql_real_query(c->my, sql, (unsigned long)strlen(sql)) != 0) {
        csq_my_set_from_server(c);
        return c->rc;
    }
    for (;;) {
        MYSQL_RES *r = p_mysql_store_result(c->my);
        if (r != NULL) {
            p_mysql_free_result(r);
        } else if (p_mysql_field_count(c->my) != 0) {
            csq_my_set_from_server(c);
            csq_my_drain(c->my);
            return c->rc;
        } else {
            c->affected = (int64_t)p_mysql_affected_rows(c->my);
        }
        int n = p_mysql_next_result(c->my);
        if (n < 0) {
            break;
        }
        if (n > 0) {
            csq_my_set_from_server(c);
            return c->rc;
        }
    }
    csq_my_set(c, 0, NULL);
    return 0;
}

CSQ_API int64_t csq_my_affected_rows(void *h) { return ((CsqMy *)h)->affected; }

CSQ_API const char *csq_my_server_info(void *h) {
    CsqMy *c = (CsqMy *)h;
    const char *v = c->my != NULL && c->connected ? p_mysql_get_server_info(c->my) : NULL;
    return v != NULL ? v : "";
}

/* Version der Client-Bibliothek, leer wenn sie (noch) nicht geladen ist */
CSQ_API const char *csq_my_client_info(void) {
    return csq_loaded == 1 ? p_mysql_get_client_info() : "";
}

/* Name, unter dem die Client-Bibliothek geladen wurde, sonst leer */
CSQ_API const char *csq_my_client_library(void) { return csq_loaded == 1 ? csq_loaded_name : ""; }

/* ---------------------------------------------------------------- Anweisung */

enum { K_NULL = 0, K_INT = 1, K_REAL = 2, K_TEXT = 3, K_BLOB = 4 };
enum { C_NULL, C_INT, C_REAL, C_BIT, C_TEXT, C_BLOB };

typedef struct CsqMyParam {
    int kind;
    long long ival;
    double dval;
    char *data;
    unsigned long length;
    my_bool_t is_null;
} CsqMyParam;

typedef struct CsqMyCol {
    CsqMyField *field;   /* zeigt in meta */
    int category;
    char decl[48];
    /* Puffer für das Binärprotokoll */
    long long ival;
    double dval;
    char *buf;
    unsigned long cap;   /* Größe von buf; buffer_length ist cap - 1 */
    unsigned long len;
    my_bool_t is_null;
    my_bool_t error;
    /* aktuelle Zelle */
    int kind;
    int64_t cell_int;
    double cell_real;
    const char *cell_data;
    size_t cell_len;
    char numbuf[32];
} CsqMyCol;

typedef struct CsqMyStmt {
    CsqMy *conn;
    MYSQL_STMT *stmt;    /* NULL: Textprotokoll mit sql */
    char *sql;
    int rc;
    char *message;
    unsigned long nparams;
    CsqMyParam *params;
    CsqMyBind *pbinds;
    MYSQL_RES *meta;     /* Metadaten (vorbereitet) bzw. das ganze Ergebnis (Textprotokoll) */
    unsigned int ncols;
    CsqMyCol *cols;
    CsqMyBind *rbinds;
    int64_t affected;
    int64_t insert_id;
    int64_t num_rows;
} CsqMyStmt;

static void csq_stmt_set(CsqMyStmt *s, int rc, const char *message) {
    free(s->message);
    s->message = rc != 0 ? csq_strdup(message != NULL ? message : "") : NULL;
    s->rc = rc;
}

static void csq_stmt_set_from_stmt(CsqMyStmt *s) {
    unsigned int e = p_mysql_stmt_errno(s->stmt);
    csq_stmt_set(s, e != 0 ? (int)e : CR_UNKNOWN_ERROR, p_mysql_stmt_error(s->stmt));
}

static void csq_stmt_set_from_conn(CsqMyStmt *s) {
    unsigned int e = p_mysql_errno(s->conn->my);
    csq_stmt_set(s, e != 0 ? (int)e : CR_UNKNOWN_ERROR, p_mysql_error(s->conn->my));
}

static bool csq_stmt_require(CsqMyStmt *s) {
    if (s->conn->my == NULL) {
        csq_stmt_set(s, CR_SERVER_GONE_ERROR, "database is not open");
        return false;
    }
    return true;
}

static int csq_category(const CsqMyField *f) {
    switch (f->type) {
    case T_TINY: case T_SHORT: case T_LONG: case T_INT24: case T_LONGLONG: case T_YEAR:
        return C_INT;
    case T_FLOAT: case T_DOUBLE:
        return C_REAL;
    case T_NULL:
        return C_NULL;
    case T_BIT:
        return C_BIT;
    case T_GEOMETRY:
        return C_BLOB;
    case T_TINY_BLOB: case T_MEDIUM_BLOB: case T_LONG_BLOB: case T_BLOB:
    case T_VAR_STRING: case T_STRING: case T_VARCHAR:
        if ((f->flags & (F_ENUM | F_SET)) == 0 && f->charsetnr == CHARSET_BINARY) {
            return C_BLOB;
        }
        return C_TEXT;
    default: /* DECIMAL, Datum und Zeit, JSON: als Text */
        return C_TEXT;
    }
}

static void csq_decltype(const CsqMyField *f, char *out, size_t size) {
    bool binary = f->charsetnr == CHARSET_BINARY;
    const char *n;
    switch (f->type) {
    case T_TINY: n = "TINYINT"; break;
    case T_SHORT: n = "SMALLINT"; break;
    case T_INT24: n = "MEDIUMINT"; break;
    case T_LONG: n = "INT"; break;
    case T_LONGLONG: n = "BIGINT"; break;
    case T_FLOAT: n = "FLOAT"; break;
    case T_DOUBLE: n = "DOUBLE"; break;
    case T_DECIMAL: case T_NEWDECIMAL: n = "DECIMAL"; break;
    case T_DATE: case T_NEWDATE: n = "DATE"; break;
    case T_TIME: case T_TIME2: n = "TIME"; break;
    case T_DATETIME: case T_DATETIME2: n = "DATETIME"; break;
    case T_TIMESTAMP: case T_TIMESTAMP2: n = "TIMESTAMP"; break;
    case T_YEAR: n = "YEAR"; break;
    case T_BIT: n = "BIT"; break;
    case T_JSON: n = "JSON"; break;
    case T_ENUM: n = "ENUM"; break;
    case T_SET: n = "SET"; break;
    case T_GEOMETRY: n = "GEOMETRY"; break;
    case T_NULL: n = "NULL"; break;
    case T_TINY_BLOB: case T_MEDIUM_BLOB: case T_LONG_BLOB: case T_BLOB:
        n = binary ? "BLOB" : "TEXT";
        break;
    case T_STRING:
        n = (f->flags & F_ENUM) ? "ENUM" : (f->flags & F_SET) ? "SET" : binary ? "BINARY" : "CHAR";
        break;
    case T_VAR_STRING: case T_VARCHAR:
        n = binary ? "VARBINARY" : "VARCHAR";
        break;
    default: n = ""; break;
    }
    bool is_unsigned = (f->flags & F_UNSIGNED) != 0 &&
                       (f->type == T_TINY || f->type == T_SHORT || f->type == T_INT24 ||
                        f->type == T_LONG || f->type == T_LONGLONG || f->type == T_FLOAT ||
                        f->type == T_DOUBLE || f->type == T_DECIMAL || f->type == T_NEWDECIMAL);
    snprintf(out, size, "%s%s", n, is_unsigned ? " UNSIGNED" : "");
}

static void csq_free_params(CsqMyStmt *s) {
    for (unsigned long i = 0; i < s->nparams; i++) {
        free(s->params[i].data);
        s->params[i].data = NULL;
        s->params[i].kind = K_NULL;
    }
}

/* gibt die Ergebnismenge der letzten Ausführung frei */
static void csq_release_result(CsqMyStmt *s) {
    if (s->stmt != NULL) {
        p_mysql_stmt_free_result(s->stmt);
        if (p_mysql_stmt_next_result != NULL) {
            while (p_mysql_stmt_next_result(s->stmt) == 0) {
                p_mysql_stmt_free_result(s->stmt);
            }
        }
    }
    if (s->meta != NULL) {
        p_mysql_free_result(s->meta);
        s->meta = NULL;
    }
    for (unsigned int i = 0; i < s->ncols; i++) {
        free(s->cols[i].buf);
    }
    free(s->cols);
    free(s->rbinds);
    s->cols = NULL;
    s->rbinds = NULL;
    s->ncols = 0;
    s->num_rows = 0;
}

/* Bereitet eine Anweisung vor. NULL bei einem Fehler (csq_my_errcode/-errmsg der Verbindung). */
CSQ_API void *csq_my_stmt_prepare(void *h, const char *sql) {
    CsqMy *c = (CsqMy *)h;
    if (!csq_my_require(c)) {
        return NULL;
    }
    MYSQL_STMT *st = p_mysql_stmt_init(c->my);
    if (st == NULL) {
        csq_my_set(c, CR_OUT_OF_MEMORY, "out of memory");
        return NULL;
    }
    if (p_mysql_stmt_prepare(st, sql, (unsigned long)strlen(sql)) != 0) {
        unsigned int e = p_mysql_stmt_errno(st);
        if (e != ER_UNSUPPORTED_PS) {
            csq_my_set(c, e != 0 ? (int)e : CR_UNKNOWN_ERROR, p_mysql_stmt_error(st));
            p_mysql_stmt_close(st);
            return NULL;
        }
        p_mysql_stmt_close(st);
        st = NULL;
    }
    CsqMyStmt *s = (CsqMyStmt *)calloc(1, sizeof(CsqMyStmt));
    char *copy = st == NULL ? csq_strdup(sql) : NULL;
    unsigned long n = st != NULL ? p_mysql_stmt_param_count(st) : 0;
    CsqMyParam *params = n > 0 ? (CsqMyParam *)calloc(n, sizeof(CsqMyParam)) : NULL;
    CsqMyBind *pbinds = n > 0 ? (CsqMyBind *)calloc(n, sizeof(CsqMyBind)) : NULL;
    if (s == NULL || (st == NULL && copy == NULL) || (n > 0 && (params == NULL || pbinds == NULL))) {
        free(s);
        free(copy);
        free(params);
        free(pbinds);
        if (st != NULL) {
            p_mysql_stmt_close(st);
        }
        csq_my_set(c, CR_OUT_OF_MEMORY, "out of memory");
        return NULL;
    }
    s->conn = c;
    c->refs++;
    s->stmt = st;
    s->sql = copy;
    s->nparams = n;
    s->params = params;
    s->pbinds = pbinds;
    csq_my_set(c, 0, NULL);
    return s;
}

CSQ_API void csq_my_stmt_free(void *h) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    if (s == NULL) {
        return;
    }
    if (s->conn->my != NULL || s->stmt == NULL) {
        csq_release_result(s);
    } else {
        /* Verbindung zu: MYSQL_STMT ist abgehängt, nur noch den eigenen Speicher freigeben */
        if (s->meta != NULL) {
            p_mysql_free_result(s->meta);
            s->meta = NULL;
        }
        for (unsigned int i = 0; i < s->ncols; i++) {
            free(s->cols[i].buf);
        }
        free(s->cols);
        free(s->rbinds);
    }
    if (s->stmt != NULL) {
        p_mysql_stmt_close(s->stmt);
    }
    csq_free_params(s);
    free(s->params);
    free(s->pbinds);
    free(s->sql);
    free(s->message);
    csq_my_release(s->conn);
    free(s);
}

CSQ_API int32_t csq_my_stmt_errcode(void *h) { return ((CsqMyStmt *)h)->rc; }

CSQ_API const char *csq_my_stmt_errmsg(void *h) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    return s->message != NULL ? s->message : "";
}

CSQ_API int32_t csq_my_stmt_param_count(void *h) { return (int32_t)((CsqMyStmt *)h)->nparams; }

static CsqMyParam *csq_param(CsqMyStmt *s, int32_t i) {
    if (i < 0 || (unsigned long)i >= s->nparams) {
        csq_stmt_set(s, CR_UNKNOWN_ERROR, "placeholder position out of range");
        return NULL;
    }
    CsqMyParam *p = &s->params[i];
    free(p->data);
    p->data = NULL;
    p->length = 0;
    p->kind = K_NULL;
    csq_stmt_set(s, 0, NULL);
    return p;
}

CSQ_API int32_t csq_my_stmt_bind_null(void *h, int32_t i) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    return csq_param(s, i) != NULL ? 0 : s->rc;
}

CSQ_API int32_t csq_my_stmt_bind_int64(void *h, int32_t i, int64_t v) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    CsqMyParam *p = csq_param(s, i);
    if (p == NULL) {
        return s->rc;
    }
    p->kind = K_INT;
    p->ival = (long long)v;
    return 0;
}

CSQ_API int32_t csq_my_stmt_bind_double(void *h, int32_t i, double v) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    CsqMyParam *p = csq_param(s, i);
    if (p == NULL) {
        return s->rc;
    }
    p->kind = K_REAL;
    p->dval = v;
    return 0;
}

static int32_t csq_bind_bytes(CsqMyStmt *s, int32_t i, const void *data, size_t n, int kind) {
    CsqMyParam *p = csq_param(s, i);
    if (p == NULL) {
        return s->rc;
    }
    if (n > 0xffffffffu) {
        csq_stmt_set(s, CR_UNKNOWN_ERROR, "value too large");
        return s->rc;
    }
    p->data = (char *)malloc(n > 0 ? n : 1);
    if (p->data == NULL) {
        csq_stmt_set(s, CR_OUT_OF_MEMORY, "out of memory");
        return s->rc;
    }
    if (n > 0) {
        memcpy(p->data, data, n);
    }
    p->length = (unsigned long)n;
    p->kind = kind;
    return 0;
}

CSQ_API int32_t csq_my_stmt_bind_text(void *h, int32_t i, const char *v) {
    return csq_bind_bytes((CsqMyStmt *)h, i, v, strlen(v), K_TEXT);
}

CSQ_API int32_t csq_my_stmt_bind_blob(void *h, int32_t i, const uint8_t *data, size_t n) {
    return csq_bind_bytes((CsqMyStmt *)h, i, data, n, K_BLOB);
}

CSQ_API void csq_my_stmt_clear_bindings(void *h) { csq_free_params((CsqMyStmt *)h); }

/* legt die Spalten der Ergebnismenge an; im Binärprotokoll auch die Puffer */
static bool csq_setup_columns(CsqMyStmt *s, unsigned int n) {
    s->cols = (CsqMyCol *)calloc(n, sizeof(CsqMyCol));
    if (s->cols == NULL) {
        return false;
    }
    s->ncols = n;
    if (s->stmt != NULL) {
        s->rbinds = (CsqMyBind *)calloc(n, sizeof(CsqMyBind));
        if (s->rbinds == NULL) {
            return false;
        }
    }
    for (unsigned int i = 0; i < n; i++) {
        CsqMyCol *col = &s->cols[i];
        col->field = p_mysql_fetch_field_direct(s->meta, i);
        col->category = csq_category(col->field);
        csq_decltype(col->field, col->decl, sizeof col->decl);
        if (s->stmt == NULL) {
            continue;
        }
        CsqMyBind *b = &s->rbinds[i];
        b->is_null = &col->is_null;
        b->error = &col->error;
        b->length = &col->len;
        switch (col->category) {
        case C_INT:
            b->buffer_type = T_LONGLONG;
            b->buffer = &col->ival;
            b->is_unsigned = (col->field->flags & F_UNSIGNED) != 0;
            break;
        case C_REAL:
            b->buffer_type = T_DOUBLE;
            b->buffer = &col->dval;
            break;
        default:
            col->cap = 256;
            col->buf = (char *)malloc(col->cap);
            if (col->buf == NULL) {
                return false;
            }
            b->buffer_type = col->category == C_BLOB || col->category == C_BIT ? T_BLOB : T_STRING;
            b->buffer = col->buf;
            b->buffer_length = col->cap - 1;
            break;
        }
    }
    return true;
}

/* Führt die Anweisung (erneut) aus: 0 oder ein Fehlercode (csq_my_stmt_errmsg) */
CSQ_API int32_t csq_my_stmt_execute(void *h) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    if (!csq_stmt_require(s)) {
        return s->rc;
    }
    csq_release_result(s);
    s->affected = 0;
    s->insert_id = 0;
    if (s->stmt == NULL) {
        MYSQL *my = s->conn->my;
        if (p_mysql_real_query(my, s->sql, (unsigned long)strlen(s->sql)) != 0) {
            csq_stmt_set_from_conn(s);
            return s->rc;
        }
        s->meta = p_mysql_store_result(my);
        if (s->meta == NULL && p_mysql_field_count(my) != 0) {
            csq_stmt_set_from_conn(s);
            csq_my_drain(my);
            return s->rc;
        }
        s->affected = s->meta != NULL ? 0 : (int64_t)p_mysql_affected_rows(my);
        s->insert_id = (int64_t)p_mysql_insert_id(my);
        csq_my_drain(my);
        if (s->meta != NULL) {
            s->num_rows = (int64_t)p_mysql_num_rows(s->meta);
            if (!csq_setup_columns(s, p_mysql_num_fields(s->meta))) {
                csq_release_result(s);
                csq_stmt_set(s, CR_OUT_OF_MEMORY, "out of memory");
                return s->rc;
            }
        }
        csq_stmt_set(s, 0, NULL);
        return 0;
    }
    for (unsigned long i = 0; i < s->nparams; i++) {
        CsqMyParam *p = &s->params[i];
        CsqMyBind *b = &s->pbinds[i];
        memset(b, 0, sizeof *b);
        p->is_null = 0;
        switch (p->kind) {
        case K_INT:
            b->buffer_type = T_LONGLONG;
            b->buffer = &p->ival;
            break;
        case K_REAL:
            b->buffer_type = T_DOUBLE;
            b->buffer = &p->dval;
            break;
        case K_TEXT:
        case K_BLOB:
            b->buffer_type = p->kind == K_TEXT ? T_STRING : T_BLOB;
            b->buffer = p->data;
            b->buffer_length = p->length;
            b->length = &p->length;
            break;
        default:
            b->buffer_type = T_NULL;
            p->is_null = 1;
            b->is_null = &p->is_null;
            break;
        }
    }
    if (s->nparams > 0 && p_mysql_stmt_bind_param(s->stmt, s->pbinds) != 0) {
        csq_stmt_set_from_stmt(s);
        return s->rc;
    }
    if (p_mysql_stmt_execute(s->stmt) != 0) {
        csq_stmt_set_from_stmt(s);
        return s->rc;
    }
    unsigned int n = p_mysql_stmt_field_count(s->stmt);
    if (n > 0) {
        s->meta = p_mysql_stmt_result_metadata(s->stmt);
        if (s->meta == NULL) {
            csq_stmt_set_from_stmt(s);
            return s->rc;
        }
        if (p_mysql_stmt_store_result(s->stmt) != 0) {
            csq_stmt_set_from_stmt(s);
            csq_release_result(s);
            return s->rc;
        }
        if (!csq_setup_columns(s, n)) {
            csq_release_result(s);
            csq_stmt_set(s, CR_OUT_OF_MEMORY, "out of memory");
            return s->rc;
        }
        if (p_mysql_stmt_bind_result(s->stmt, s->rbinds) != 0) {
            csq_stmt_set_from_stmt(s);
            csq_release_result(s);
            return s->rc;
        }
        s->num_rows = (int64_t)p_mysql_stmt_num_rows(s->stmt);
    } else {
        my_ulonglong_t a = p_mysql_stmt_affected_rows(s->stmt);
        s->affected = a == (my_ulonglong_t)-1 ? 0 : (int64_t)a;
    }
    s->insert_id = (int64_t)p_mysql_stmt_insert_id(s->stmt);
    csq_stmt_set(s, 0, NULL);
    return 0;
}

static void csq_cell_int_text(CsqMyCol *col, unsigned long long u) {
    snprintf(col->numbuf, sizeof col->numbuf, "%llu", u);
    col->kind = K_TEXT;
    col->cell_data = col->numbuf;
    col->cell_len = strlen(col->numbuf);
}

/* BIT(n) kommt als Bytes in Big-Endian */
static void csq_cell_bits(CsqMyCol *col, const unsigned char *p, size_t n) {
    unsigned long long u = 0;
    for (size_t k = 0; k < n; k++) {
        u = (u << 8) | p[k];
    }
    if (u > (unsigned long long)INT64_MAX) {
        csq_cell_int_text(col, u);
        return;
    }
    col->kind = K_INT;
    col->cell_int = (int64_t)u;
}

/* füllt die aktuelle Zelle aus dem Text der Spalte (Textprotokoll) */
static void csq_cell_from_text(CsqMyCol *col, const char *p, size_t n) {
    col->cell_data = p;
    col->cell_len = n;
    switch (col->category) {
    case C_INT:
        if ((col->field->flags & F_UNSIGNED) != 0) {
            unsigned long long u = strtoull(p, NULL, 10);
            if (u > (unsigned long long)INT64_MAX) {
                csq_cell_int_text(col, u);
                return;
            }
            col->cell_int = (int64_t)u;
        } else {
            col->cell_int = (int64_t)strtoll(p, NULL, 10);
        }
        col->kind = K_INT;
        return;
    case C_REAL:
        col->kind = K_REAL;
        col->cell_real = strtod(p, NULL);
        return;
    case C_BIT:
        csq_cell_bits(col, (const unsigned char *)p, n);
        return;
    case C_BLOB:
        col->kind = K_BLOB;
        return;
    default:
        col->kind = K_TEXT;
        return;
    }
}

/* nächste Zeile: 0 Zeile, 100 keine weitere, sonst ein Fehlercode */
CSQ_API int32_t csq_my_stmt_fetch(void *h) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    if (s->meta == NULL) {
        return MYSQL_NO_DATA;
    }
    if (s->stmt == NULL) {
        MYSQL_ROW row = p_mysql_fetch_row(s->meta);
        if (row == NULL) {
            return MYSQL_NO_DATA;
        }
        unsigned long *lengths = p_mysql_fetch_lengths(s->meta);
        for (unsigned int i = 0; i < s->ncols; i++) {
            CsqMyCol *col = &s->cols[i];
            if (row[i] == NULL || col->category == C_NULL) {
                col->kind = K_NULL;
            } else {
                csq_cell_from_text(col, row[i], lengths[i]);
            }
        }
        return 0;
    }
    if (!csq_stmt_require(s)) {
        return s->rc;
    }
    int rc = p_mysql_stmt_fetch(s->stmt);
    if (rc == MYSQL_NO_DATA) {
        return MYSQL_NO_DATA;
    }
    if (rc != 0 && rc != MYSQL_DATA_TRUNCATED) {
        csq_stmt_set_from_stmt(s);
        return s->rc;
    }
    bool rebind = false;
    for (unsigned int i = 0; i < s->ncols; i++) {
        CsqMyCol *col = &s->cols[i];
        if (col->is_null || col->category == C_NULL) {
            col->kind = K_NULL;
            continue;
        }
        switch (col->category) {
        case C_INT:
            if ((col->field->flags & F_UNSIGNED) != 0 &&
                (unsigned long long)col->ival > (unsigned long long)INT64_MAX) {
                csq_cell_int_text(col, (unsigned long long)col->ival);
            } else {
                col->kind = K_INT;
                col->cell_int = (int64_t)col->ival;
            }
            continue;
        case C_REAL:
            col->kind = K_REAL;
            col->cell_real = col->dval;
            continue;
        default:
            break;
        }
        if (col->len > col->cap - 1) {
            /* abgeschnitten: Puffer vergrößern und die Spalte noch einmal holen */
            char *bigger = (char *)realloc(col->buf, (size_t)col->len + 1);
            if (bigger == NULL) {
                csq_stmt_set(s, CR_OUT_OF_MEMORY, "out of memory");
                return s->rc;
            }
            col->buf = bigger;
            col->cap = col->len + 1;
            CsqMyBind *b = &s->rbinds[i];
            b->buffer = col->buf;
            b->buffer_length = col->cap - 1;
            if (p_mysql_stmt_fetch_column(s->stmt, b, i, 0) != 0) {
                csq_stmt_set_from_stmt(s);
                return s->rc;
            }
            rebind = true;
        }
        col->buf[col->len] = '\0';
        if (col->category == C_BIT) {
            csq_cell_bits(col, (const unsigned char *)col->buf, col->len);
        } else {
            col->kind = col->category == C_BLOB ? K_BLOB : K_TEXT;
            col->cell_data = col->buf;
            col->cell_len = col->len;
        }
    }
    if (rebind && p_mysql_stmt_bind_result(s->stmt, s->rbinds) != 0) {
        csq_stmt_set_from_stmt(s);
        return s->rc;
    }
    return 0;
}

/* gibt die Ergebnismenge frei; Bindungen bleiben */
CSQ_API void csq_my_stmt_free_result(void *h) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    if (s->conn->my != NULL || s->stmt == NULL) {
        csq_release_result(s);
    }
}

CSQ_API int64_t csq_my_stmt_affected_rows(void *h) { return ((CsqMyStmt *)h)->affected; }

CSQ_API int64_t csq_my_stmt_insert_id(void *h) { return ((CsqMyStmt *)h)->insert_id; }

CSQ_API int64_t csq_my_stmt_num_rows(void *h) { return ((CsqMyStmt *)h)->num_rows; }

/* Anzahl der Spalten der letzten Ausführung; vorher die der vorbereiteten Anweisung */
CSQ_API int32_t csq_my_stmt_column_count(void *h) {
    CsqMyStmt *s = (CsqMyStmt *)h;
    return (int32_t)s->ncols;
}

static CsqMyCol *csq_col(CsqMyStmt *s, int32_t i) {
    return i >= 0 && (unsigned int)i < s->ncols ? &s->cols[i] : NULL;
}

CSQ_API const char *csq_my_stmt_column_name(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL && col->field->name != NULL ? col->field->name : "";
}

CSQ_API const char *csq_my_stmt_column_table(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL && col->field->org_table != NULL ? col->field->org_table : "";
}

/* Typname wie in CREATE TABLE, aber ohne Länge ("VARCHAR", "INT UNSIGNED") */
CSQ_API const char *csq_my_stmt_column_decltype(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL ? col->decl : "";
}

/* 0 NULL, 1 INTEGER, 2 REAL, 3 TEXT, 4 BLOB */
CSQ_API int32_t csq_my_stmt_column_kind(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    if (col == NULL) {
        return K_NULL;
    }
    switch (col->category) {
    case C_INT: case C_BIT: return K_INT;
    case C_REAL: return K_REAL;
    case C_BLOB: return K_BLOB;
    case C_TEXT: return K_TEXT;
    default: return K_NULL;
    }
}

/* Bits: 1 NOT NULL, 2 Primärschlüssel, 512 AUTO_INCREMENT */
CSQ_API int32_t csq_my_stmt_column_flags(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL ? (int32_t)(col->field->flags & (F_NOT_NULL | F_PRI_KEY | F_AUTO_INCREMENT)) : 0;
}

/* Art des Werts in der aktuellen Zeile: 0 NULL, 1 INTEGER, 2 REAL, 3 TEXT, 4 BLOB */
CSQ_API int32_t csq_my_stmt_value_kind(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL ? col->kind : K_NULL;
}

CSQ_API int64_t csq_my_stmt_value_int64(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL && col->kind == K_INT ? col->cell_int : 0;
}

CSQ_API double csq_my_stmt_value_double(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL && col->kind == K_REAL ? col->cell_real : 0.0;
}

CSQ_API const char *csq_my_stmt_value_text(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL && (col->kind == K_TEXT || col->kind == K_BLOB) && col->cell_data != NULL
               ? col->cell_data
               : "";
}

CSQ_API int64_t csq_my_stmt_value_bytes(void *h, int32_t i) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    return col != NULL && (col->kind == K_TEXT || col->kind == K_BLOB) ? (int64_t)col->cell_len : 0;
}

/* kopiert höchstens n Bytes des Werts der Spalte i nach buf */
CSQ_API void csq_my_stmt_value_blob_copy(void *h, int32_t i, uint8_t *buf, size_t n) {
    CsqMyCol *col = csq_col((CsqMyStmt *)h, i);
    if (col == NULL || (col->kind != K_TEXT && col->kind != K_BLOB) || col->cell_data == NULL) {
        return;
    }
    size_t have = col->cell_len;
    if (n > 0) {
        memcpy(buf, col->cell_data, have < n ? have : n);
    }
}
