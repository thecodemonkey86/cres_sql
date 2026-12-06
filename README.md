# creslib.sql

[Deutsch](README.de.md)

A SQL library for [Cres](https://github.com/thecodemonkey86/cres_lang), modelled loosely on Qt SQL. It is not part of the standard library. Version 0.1.0 ships one driver, SQLite.

## Example

```cres
using creslib.sql.SqlDatabase;
using creslib.sql.SqlQuery;

i32 main(string[] args) {
    SqlDatabase db = SqlDatabase::open("sqlite", ":memory:");
    discard db.exec("CREATE TABLE person (id INTEGER PRIMARY KEY, name TEXT, age INTEGER)");

    SqlQuery ins = db.prepare("INSERT INTO person (name, age) VALUES (:name, :age)");
    ins.bindValue(":name", "Ada");
    ins.bindValue(":age", 36);
    ins.exec();

    SqlQuery q = db.prepare("SELECT name FROM person WHERE age >= ?");
    q.addBindValue(18);
    q.exec();
    while (q.next()) {
        print(q.value(0).toText() ?? "");
    }
    return 0;
}
```

Errors are thrown as `SqlException`. Column and placeholder positions count from 0. A `SqlDatabase` owns its connection and closes it when it is released; unlike Qt there is no global list of named connections.

## Types

| Type | Qt counterpart | Purpose |
|---|---|---|
| `SqlDatabase` | `QSqlDatabase` | Connection: `open`, `exec`, `prepare`, `query`, transactions (`transaction`, `commit`, `rollback`, `transact`), `tables`, `record`, `escapeIdentifier` |
| `SqlQuery` | `QSqlQuery` | Statement and result: binding by name or position, `exec`, `next`, `value`, `record`, `lastInsertId` |
| `SqlValue`, `SqlType` | `QVariant` | A value: NULL, boolean, integer, real, text or BLOB, with conversions (`toInt`, `toReal`, `toBool`, `toText`, `toBlob`) |
| `SqlField`, `SqlRecord` | `QSqlField`, `QSqlRecord` | Column descriptions and rows |
| `SqlException`, `SqlErrorType` | `QSqlError` | Errors as exceptions |
| `SqlDriver`, `SqlResult`, `SqlFeature`, `SqlTableType`, `SqlConnectOptions` | `QSqlDriver`, `QSqlResult` | Driver interface; `SqlDatabase::withDriver` accepts your own drivers |

## Using the library

Add it as a local dependency with native code allowed:

```yaml
dependencies:
  - name: creslib.sql
    path: ../cres_sql
    allowNative: true
```

## Building the native bridge

The SQLite driver calls the C bridge `native/cressql_sqlite.c` through `extern("cressql_sqlite")`. Build it once before compiling a program that uses the library; the result lands in `native/build/`, which `cres.yaml` names as `nativePaths`.

- Windows (MSVC, x64): `native\build.cmd` creates `cressql_sqlite.dll`. Without `cl` on the path it loads the Visual Studio environment through `vswhere`.
- Linux and macOS: `native/build.sh` creates `libcressql_sqlite.so` or `.dylib` (compiler `$CC`, otherwise `cc`).

If the SQLite amalgamation is in `native/sqlite/` (`sqlite3.c`, `sqlite3.h`), it is compiled in. Otherwise the bridge links against the system SQLite: `winsqlite3.dll` on Windows 10 and later (header and import library from the Windows SDK), `libsqlite3` on Linux and macOS.

## Tests

The tests in `tests/conformance/sql/runtime/` are projects with an expected output in their `cres.yaml`. Run them from this folder:

```sh
crescc test tests
```

On Windows `crescc` needs `cl`: run the command from a developer command prompt (`vcvars64.bat`).
