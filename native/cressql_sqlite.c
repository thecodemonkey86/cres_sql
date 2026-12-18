/*
 * cressql_sqlite: C-Brücke zwischen creslib.sql (Cres) und SQLite 3.
 *
 * Die Schnittstelle von Kapitel 15 kennt nur Zahlen, bool, string, byte[] und Handles.
 * SQLite arbeitet mit Ausgabeparametern (sqlite3**), Rückgabecodes zum Freigeben und Zeigern
 * auf Spaltendaten; diese Datei übersetzt das in Funktionen, die Cres direkt deklarieren kann:
 *
 *   - ein Handle CsqDb (Verbindung) und ein Handle CsqStmt (vorbereitete Anweisung),
 *     jeweils mit einer Freigabefunktion void f(void*);
 *   - Fehler werden in der Verbindung gemerkt und mit csq_db_errcode/csq_db_errmsg abgefragt;
 *   - BLOB-Spalten werden in einen von Cres bereitgestellten Puffer kopiert.
 *
 * Bauen: Der Cres-Compiler übersetzt diese Datei mit (nativeLibraries in cres.yaml) und bindet
 * gegen die SQLite-Bibliothek des Systems; CSQ_HAVE_SQLITE3_H nimmt deren sqlite3.h, CSQ_WINSQLITE
 * die SQLite von Windows, sonst gelten die Deklarationen unten.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(CSQ_HAVE_SQLITE3_H)
#include "sqlite3.h"
#elif defined(CSQ_WINSQLITE)
/* SQLite von Windows (winsqlite3.dll, ab Windows 10), Header und Importbibliothek aus dem Windows SDK */
#include <winsqlite/winsqlite3.h>
#else
/* Minimale Deklarationen der stabilen SQLite-3-Schnittstelle, falls kein sqlite3.h vorliegt. */
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
typedef long long sqlite3_int64;
#define SQLITE_OK 0
#define SQLITE_ROW 100
#define SQLITE_DONE 101
#define SQLITE_MISUSE 21
#define SQLITE_NOMEM 7
#define SQLITE_OPEN_READONLY 0x00000001
#define SQLITE_OPEN_READWRITE 0x00000002
#define SQLITE_OPEN_CREATE 0x00000004
#define SQLITE_OPEN_URI 0x00000040
#define SQLITE_TRANSIENT ((void (*)(void *))-1)
int sqlite3_open_v2(const char *, sqlite3 **, int, const char *);
int sqlite3_close_v2(sqlite3 *);
int sqlite3_extended_result_codes(sqlite3 *, int);
int sqlite3_errcode(sqlite3 *);
int sqlite3_extended_errcode(sqlite3 *);
const char *sqlite3_errmsg(sqlite3 *);
const char *sqlite3_errstr(int);
int sqlite3_exec(sqlite3 *, const char *, int (*)(void *, int, char **, char **), void *, char **);
void sqlite3_free(void *);
int sqlite3_changes(sqlite3 *);
sqlite3_int64 sqlite3_last_insert_rowid(sqlite3 *);
int sqlite3_get_autocommit(sqlite3 *);
int sqlite3_busy_timeout(sqlite3 *, int);
const char *sqlite3_libversion(void);
int sqlite3_prepare_v2(sqlite3 *, const char *, int, sqlite3_stmt **, const char **);
int sqlite3_finalize(sqlite3_stmt *);
int sqlite3_step(sqlite3_stmt *);
int sqlite3_reset(sqlite3_stmt *);
int sqlite3_clear_bindings(sqlite3_stmt *);
sqlite3 *sqlite3_db_handle(sqlite3_stmt *);
int sqlite3_stmt_readonly(sqlite3_stmt *);
int sqlite3_bind_parameter_count(sqlite3_stmt *);
const char *sqlite3_bind_parameter_name(sqlite3_stmt *, int);
int sqlite3_bind_parameter_index(sqlite3_stmt *, const char *);
int sqlite3_bind_null(sqlite3_stmt *, int);
int sqlite3_bind_int64(sqlite3_stmt *, int, sqlite3_int64);
int sqlite3_bind_double(sqlite3_stmt *, int, double);
int sqlite3_bind_text(sqlite3_stmt *, int, const char *, int, void (*)(void *));
int sqlite3_bind_blob(sqlite3_stmt *, int, const void *, int, void (*)(void *));
int sqlite3_column_count(sqlite3_stmt *);
const char *sqlite3_column_name(sqlite3_stmt *, int);
const char *sqlite3_column_decltype(sqlite3_stmt *, int);
int sqlite3_column_type(sqlite3_stmt *, int);
sqlite3_int64 sqlite3_column_int64(sqlite3_stmt *, int);
double sqlite3_column_double(sqlite3_stmt *, int);
const unsigned char *sqlite3_column_text(sqlite3_stmt *, int);
const void *sqlite3_column_blob(sqlite3_stmt *, int);
int sqlite3_column_bytes(sqlite3_stmt *, int);
#endif

#if defined(_WIN32)
#define CSQ_API __declspec(dllexport)
#else
#define CSQ_API __attribute__((visibility("default")))
#endif

/* ---------------------------------------------------------------- Verbindung */

typedef struct CsqDb {
    sqlite3 *db;      /* NULL nach csq_db_close */
    int rc;           /* letzter Rückgabecode der Brücke (erweitert) */
    char *message;    /* eigene Meldung, wenn kein sqlite3 vorhanden ist */
} CsqDb;

static void csq_db_set(CsqDb *c, int rc, const char *message) {
    free(c->message);
    c->message = NULL;
    c->rc = rc;
    if (message != NULL) {
        size_t n = strlen(message) + 1;
        c->message = (char *)malloc(n);
        if (c->message != NULL) {
            memcpy(c->message, message, n);
        }
    }
}

static int csq_db_track(CsqDb *c, int rc) {
    free(c->message);
    c->message = NULL;
    c->rc = (rc == SQLITE_OK || rc == SQLITE_ROW || rc == SQLITE_DONE || c->db == NULL)
                ? rc
                : sqlite3_extended_errcode(c->db);
    return c->rc;
}

/* Öffnet eine Datenbank. Gibt immer ein Handle zurück (außer bei Speichermangel);
 * ob das Öffnen gelang, sagt csq_db_errcode. flags: 1 = nur lesen, 2 = nicht anlegen, 4 = URI. */
CSQ_API void *csq_db_open(const char *path, int32_t flags) {
    CsqDb *c = (CsqDb *)calloc(1, sizeof(CsqDb));
    if (c == NULL) {
        return NULL;
    }
    int f = (flags & 1) ? SQLITE_OPEN_READONLY
                        : (SQLITE_OPEN_READWRITE | ((flags & 2) ? 0 : SQLITE_OPEN_CREATE));
    if (flags & 4) {
        f |= SQLITE_OPEN_URI;
    }
    sqlite3 *db = NULL;
    int rc = sqlite3_open_v2(path, &db, f, NULL);
    if (db != NULL) {
        sqlite3_extended_result_codes(db, 1);
    }
    if (rc != SQLITE_OK) {
        int ext = db != NULL ? sqlite3_extended_errcode(db) : rc;
        csq_db_set(c, ext, db != NULL ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
        if (db != NULL) {
            sqlite3_close_v2(db);
        }
        c->db = NULL;
        return c;
    }
    c->db = db;
    c->rc = SQLITE_OK;
    return c;
}

/* Schließt die Verbindung. Noch offene Anweisungen bleiben gültig (sqlite3_close_v2);
 * SQLite schließt endgültig, wenn die letzte freigegeben ist. */
CSQ_API void csq_db_close(void *h) {
    CsqDb *c = (CsqDb *)h;
    if (c->db != NULL) {
        sqlite3_close_v2(c->db);
        c->db = NULL;
    }
}

CSQ_API void csq_db_free(void *h) {
    CsqDb *c = (CsqDb *)h;
    if (c == NULL) {
        return;
    }
    csq_db_close(c);
    free(c->message);
    free(c);
}

CSQ_API bool csq_db_is_open(void *h) { return ((CsqDb *)h)->db != NULL; }

CSQ_API int32_t csq_db_errcode(void *h) { return ((CsqDb *)h)->rc; }

CSQ_API const char *csq_db_errmsg(void *h) {
    CsqDb *c = (CsqDb *)h;
    if (c->message != NULL) {
        return c->message;
    }
    if (c->rc == SQLITE_OK) {
        return "";
    }
    if (c->db != NULL) {
        return sqlite3_errmsg(c->db);
    }
    return sqlite3_errstr(c->rc);
}

static bool csq_db_require(CsqDb *c) {
    if (c->db == NULL) {
        csq_db_set(c, SQLITE_MISUSE, "database is not open");
        return false;
    }
    return true;
}

/* Führt eine oder mehrere Anweisungen ohne Ergebnis aus. */
CSQ_API int32_t csq_db_exec(void *h, const char *sql) {
    CsqDb *c = (CsqDb *)h;
    if (!csq_db_require(c)) {
        return c->rc;
    }
    char *err = NULL;
    int rc = sqlite3_exec(c->db, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(c->db);
        csq_db_set(c, ext, err != NULL ? err : sqlite3_errmsg(c->db));
    } else {
        csq_db_set(c, SQLITE_OK, NULL);
    }
    sqlite3_free(err);
    return c->rc;
}

CSQ_API int64_t csq_db_changes(void *h) {
    CsqDb *c = (CsqDb *)h;
    return c->db != NULL ? sqlite3_changes(c->db) : 0;
}

CSQ_API int64_t csq_db_last_insert_rowid(void *h) {
    CsqDb *c = (CsqDb *)h;
    return c->db != NULL ? (int64_t)sqlite3_last_insert_rowid(c->db) : 0;
}

CSQ_API bool csq_db_autocommit(void *h) {
    CsqDb *c = (CsqDb *)h;
    return c->db != NULL ? sqlite3_get_autocommit(c->db) != 0 : true;
}

CSQ_API int32_t csq_db_busy_timeout(void *h, int32_t millis) {
    CsqDb *c = (CsqDb *)h;
    if (!csq_db_require(c)) {
        return c->rc;
    }
    return csq_db_track(c, sqlite3_busy_timeout(c->db, millis));
}

CSQ_API const char *csq_libversion(void) { return sqlite3_libversion(); }

/* ---------------------------------------------------------------- Anweisung */

typedef struct CsqStmt {
    sqlite3_stmt *stmt;
    sqlite3 *db;        /* bleibt gültig, solange stmt lebt (sqlite3_close_v2) */
    int rc;             /* letzter Rückgabecode (erweitert) */
} CsqStmt;

static int csq_stmt_track(CsqStmt *s, int rc) {
    s->rc = (rc == SQLITE_OK || rc == SQLITE_ROW || rc == SQLITE_DONE)
                ? rc
                : sqlite3_extended_errcode(s->db);
    return s->rc;
}

/* Bereitet die erste Anweisung in sql vor. NULL bei einem Fehler (csq_db_errcode/-errmsg);
 * NULL mit errcode 0, wenn sql keine Anweisung enthält. *rest_out gibt es nicht: der Rest
 * nach der ersten Anweisung lässt sich mit csq_db_tail_offset erfragen. */
CSQ_API void *csq_stmt_prepare(void *h, const char *sql) {
    CsqDb *c = (CsqDb *)h;
    if (!csq_db_require(c)) {
        return NULL;
    }
    sqlite3_stmt *st = NULL;
    int rc = sqlite3_prepare_v2(c->db, sql, -1, &st, NULL);
    if (rc != SQLITE_OK) {
        csq_db_set(c, sqlite3_extended_errcode(c->db), sqlite3_errmsg(c->db));
        return NULL;
    }
    csq_db_set(c, SQLITE_OK, NULL);
    if (st == NULL) {
        return NULL;
    }
    CsqStmt *s = (CsqStmt *)calloc(1, sizeof(CsqStmt));
    if (s == NULL) {
        sqlite3_finalize(st);
        csq_db_set(c, SQLITE_NOMEM, "out of memory");
        return NULL;
    }
    s->stmt = st;
    s->db = c->db;
    return s;
}

CSQ_API void csq_stmt_free(void *h) {
    CsqStmt *s = (CsqStmt *)h;
    if (s == NULL) {
        return;
    }
    sqlite3_finalize(s->stmt);
    free(s);
}

CSQ_API int32_t csq_stmt_errcode(void *h) { return ((CsqStmt *)h)->rc; }

CSQ_API const char *csq_stmt_errmsg(void *h) {
    CsqStmt *s = (CsqStmt *)h;
    return s->rc == SQLITE_OK || s->rc == SQLITE_ROW || s->rc == SQLITE_DONE ? ""
                                                                              : sqlite3_errmsg(s->db);
}

/* SQLITE_ROW (100), SQLITE_DONE (101) oder ein Fehlercode */
CSQ_API int32_t csq_stmt_step(void *h) {
    CsqStmt *s = (CsqStmt *)h;
    return csq_stmt_track(s, sqlite3_step(s->stmt));
}

CSQ_API int32_t csq_stmt_reset(void *h) {
    CsqStmt *s = (CsqStmt *)h;
    return csq_stmt_track(s, sqlite3_reset(s->stmt));
}

CSQ_API int32_t csq_stmt_clear_bindings(void *h) {
    CsqStmt *s = (CsqStmt *)h;
    return csq_stmt_track(s, sqlite3_clear_bindings(s->stmt));
}

CSQ_API bool csq_stmt_readonly(void *h) { return sqlite3_stmt_readonly(((CsqStmt *)h)->stmt) != 0; }

CSQ_API int64_t csq_stmt_changes(void *h) { return sqlite3_changes(((CsqStmt *)h)->db); }

CSQ_API int64_t csq_stmt_last_insert_rowid(void *h) {
    return (int64_t)sqlite3_last_insert_rowid(((CsqStmt *)h)->db);
}

CSQ_API int32_t csq_stmt_param_count(void *h) {
    return sqlite3_bind_parameter_count(((CsqStmt *)h)->stmt);
}

/* Name des Parameters i (ab 1) mit Präfix (":id"), NULL bei ? und ?NNN */
CSQ_API const char *csq_stmt_param_name(void *h, int32_t i) {
    return sqlite3_bind_parameter_name(((CsqStmt *)h)->stmt, i);
}

/* Position (ab 1) des Parameters mit genau diesem Namen samt Präfix, 0 wenn es ihn nicht gibt */
CSQ_API int32_t csq_stmt_param_index(void *h, const char *name) {
    return sqlite3_bind_parameter_index(((CsqStmt *)h)->stmt, name);
}

CSQ_API int32_t csq_stmt_bind_null(void *h, int32_t i) {
    CsqStmt *s = (CsqStmt *)h;
    return csq_stmt_track(s, sqlite3_bind_null(s->stmt, i));
}

CSQ_API int32_t csq_stmt_bind_int64(void *h, int32_t i, int64_t v) {
    CsqStmt *s = (CsqStmt *)h;
    return csq_stmt_track(s, sqlite3_bind_int64(s->stmt, i, (sqlite3_int64)v));
}

CSQ_API int32_t csq_stmt_bind_double(void *h, int32_t i, double v) {
    CsqStmt *s = (CsqStmt *)h;
    return csq_stmt_track(s, sqlite3_bind_double(s->stmt, i, v));
}

CSQ_API int32_t csq_stmt_bind_text(void *h, int32_t i, const char *v) {
    CsqStmt *s = (CsqStmt *)h;
    return csq_stmt_track(s, sqlite3_bind_text(s->stmt, i, v, -1, SQLITE_TRANSIENT));
}

CSQ_API int32_t csq_stmt_bind_blob(void *h, int32_t i, const uint8_t *data, size_t n) {
    CsqStmt *s = (CsqStmt *)h;
    static const uint8_t empty = 0;
    if (n > 0x7fffffff) {
        s->rc = 18; /* SQLITE_TOOBIG */
        return s->rc;
    }
    return csq_stmt_track(s, sqlite3_bind_blob(s->stmt, i, n == 0 ? (const void *)&empty : data,
                                               (int)n, SQLITE_TRANSIENT));
}

CSQ_API int32_t csq_stmt_column_count(void *h) {
    return sqlite3_column_count(((CsqStmt *)h)->stmt);
}

CSQ_API const char *csq_stmt_column_name(void *h, int32_t i) {
    const char *n = sqlite3_column_name(((CsqStmt *)h)->stmt, i);
    return n != NULL ? n : "";
}

/* deklarierter Typ der Spalte ("INTEGER", "TEXT", …), NULL bei Ausdrücken */
CSQ_API const char *csq_stmt_column_decltype(void *h, int32_t i) {
    return sqlite3_column_decltype(((CsqStmt *)h)->stmt, i);
}

/* 1 INTEGER, 2 FLOAT, 3 TEXT, 4 BLOB, 5 NULL */
CSQ_API int32_t csq_stmt_column_type(void *h, int32_t i) {
    return sqlite3_column_type(((CsqStmt *)h)->stmt, i);
}

CSQ_API int64_t csq_stmt_column_int64(void *h, int32_t i) {
    return (int64_t)sqlite3_column_int64(((CsqStmt *)h)->stmt, i);
}

CSQ_API double csq_stmt_column_double(void *h, int32_t i) {
    return sqlite3_column_double(((CsqStmt *)h)->stmt, i);
}

CSQ_API const char *csq_stmt_column_text(void *h, int32_t i) {
    const unsigned char *t = sqlite3_column_text(((CsqStmt *)h)->stmt, i);
    return t != NULL ? (const char *)t : "";
}

CSQ_API int64_t csq_stmt_column_bytes(void *h, int32_t i) {
    CsqStmt *s = (CsqStmt *)h;
    (void)sqlite3_column_blob(s->stmt, i); /* Bytes beziehen sich auf die BLOB-Form */
    return sqlite3_column_bytes(s->stmt, i);
}

/* kopiert höchstens n Bytes der BLOB-Spalte i nach buf */
CSQ_API void csq_stmt_column_blob_copy(void *h, int32_t i, uint8_t *buf, size_t n) {
    CsqStmt *s = (CsqStmt *)h;
    const void *p = sqlite3_column_blob(s->stmt, i);
    size_t have = (size_t)sqlite3_column_bytes(s->stmt, i);
    if (p != NULL && n > 0) {
        memcpy(buf, p, have < n ? have : n);
    }
}
