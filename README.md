# creslib.sql

[Deutsch](README.de.md)

A SQL library for [Cres](https://github.com/thecodemonkey86/cres_lang), modelled loosely on Qt SQL. It is not part of the standard library. Version 0.2.0 ships two drivers: SQLite, MySQL/MariaDB and PostgreSQL.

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

## MySQL and MariaDB

```cres
SqlConnectOptions o = new SqlConnectOptions("shop");
o.hostName = "db.example.org";
o.userName = "app";
o.password = secret;
o.connectOptions = "MYSQL_OPT_CONNECT_TIMEOUT=5";
SqlDatabase db = SqlDatabase::open("mysql", o);
```

The driver is called `"mysql"` (also `"mariadb"`, `"QMYSQL"`, `"QMARIADB"`). It needs the MySQL or MariaDB client library at run time, but not to build: on the first connect the bridge loads `libmysql.dll` or `libmariadb.dll` (Windows), `libmysqlclient.so.N` or `libmariadb.so.3` (Linux) or the `.dylib` (macOS) from the system search path. The environment variable `CRESSQL_MYSQL_LIBRARY` or the option `CLIENT_LIBRARY=path` names a specific file. If it is missing, `open` throws a `SqlException` (code 2000). Programs that only use SQLite need nothing from MySQL.

- Statements are prepared on the server. The driver rewrites named placeholders (`:name`) to `?`; a name that occurs several times is one parameter. Results are fetched to the client in full, so `size()` is known.
- Values: integers and `BIT` as INTEGER, `FLOAT`/`DOUBLE` as REAL, binary columns (`BLOB`, `VARBINARY`, …) as BLOB, everything else as TEXT, including `DECIMAL` (lossless, `toReal()` converts) and date and time (`"2026-12-07 13:45:00"`). `BIGINT UNSIGNED` above `i64::MAX` comes as TEXT. `BOOLEAN` is `TINYINT(1)` in MySQL and comes as INTEGER.
- `connectOptions` (names as in QMYSQL): `UNIX_SOCKET`, `MYSQL_OPT_CONNECT_TIMEOUT`, `MYSQL_OPT_READ_TIMEOUT`, `MYSQL_OPT_WRITE_TIMEOUT`, `MYSQL_SET_CHARSET_NAME` (default `utf8mb4`), `MYSQL_INIT_COMMAND`, `CLIENT_COMPRESS`, `CLIENT_FOUND_ROWS=0` (UPDATE then counts only rows actually changed; the default, as with SQLite, is all matching rows), `CLIENT_MULTI_STATEMENTS=0`, `CLIENT_LIBRARY`. Unknown options are an error.
- `exec` accepts several statements separated by `;`. `readOnly` issues `SET SESSION TRANSACTION READ ONLY`; `create` and `busyTimeoutMillis` apply to SQLite only.
- `inTransaction()` only knows transactions started through `SqlDatabase`. After `close()`, open queries report error 2006 when read.

## PostgreSQL

`SqlDatabase::drivers()` lists `sqlite` and `postgres`. The PostgreSQL driver is selected by `"postgres"`, `"postgresql"`, `"psql"` or `"qpsql"`. Connection data goes into `SqlConnectOptions`; `databaseName` is the database, `hostName` defaults to the local host, `port` to 5432. `connectOptions` is appended to the libpq conninfo string (for example `sslmode=disable`).

```cres
using creslib.sql.SqlConnectOptions;
using creslib.sql.SqlDatabase;
using creslib.sql.SqlQuery;

i32 main(string[] args) {
    SqlConnectOptions o = new SqlConnectOptions("postgres");
    o.hostName = "localhost";
    o.port = 5432;
    o.userName = "admin";
    o.password = "cres";
    SqlDatabase db = SqlDatabase::open("postgres", o);

    SqlQuery q = db.prepare("SELECT name FROM person WHERE age >= :age ORDER BY name");
    q.bindValue(":age", 18);
    q.exec();
    while (q.next()) {
        print(q.value(0).toText() ?? "");
    }
    return 0;
}
```

Placeholders may be written as `?`, `:name`, `@name`, `$name` or native PostgreSQL `$1`. Named placeholders may repeat; the same name then refers to one parameter. Statements are prepared on the server, so syntax errors are reported by `prepare`. PostgreSQL types are mapped to `SqlType`: booleans, smallint/integer/bigint/oid, real/double precision/numeric, bytea and text for everything else (including date/time, uuid, json and arrays). `lastInsertId()` uses `lastval()` after an `INSERT` in autocommit mode; inside a transaction use `INSERT ... RETURNING id`. `tables(SqlTableType::Tables)` and `Views` list objects in the current schema, `SystemTables` lists `pg_catalog` and `information_schema` entries with a schema prefix.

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

## Building the native bridges

The drivers call the C bridges `native/cressql_sqlite.c` and `native/cressql_mysql.c` through `extern("cressql_sqlite")` and `extern("cressql_mysql")`. `cres.yaml` lists both under `nativeLibraries` with their sources; the Cres compiler builds them along when it builds or runs a program that uses the library (crescc from M35 on). There is no build step of its own; what is needed is the C compiler that `crescc build` needs anyway (MSVC on Windows, `cc` elsewhere).
The SQLite driver calls the C bridge `native/cressql_sqlite.c` through `extern("cressql_sqlite")`, the PostgreSQL driver calls `native/cressql_postgres.c` through `extern("cressql_postgres")`. Build them once before compiling a program that uses the library; the results land in `native/build/`, which `cres.yaml` names as `nativePaths`.

SQLite itself comes from the system: `winsqlite3.dll` on Windows 10 and later (header and import library from the Windows SDK), `libsqlite3.so.0` on Linux, `libsqlite3` on macOS. The MySQL bridge needs no MySQL headers or libraries to build; it loads `libmariadb` or `libmysql` only when connecting.
- Windows (MSVC, x64): `native\build.cmd` creates `cressql_sqlite.dll` and `cressql_postgres.dll`. Without `cl` on the path it loads the Visual Studio environment through `vswhere`.
- Linux and macOS: `native/build.sh` creates `libcressql_sqlite.so`/`.dylib` and `libcressql_postgres.so`/`.dylib` (compiler `$CC`, otherwise `cc`).

For SQLite, if the amalgamation is in `native/sqlite/` (`sqlite3.c`, `sqlite3.h`), it is compiled in. Otherwise the bridge links against the system SQLite: `winsqlite3.dll` on Windows 10 and later (header and import library from the Windows SDK), `libsqlite3` on Linux and macOS.

For PostgreSQL the build needs the libpq headers and library. `pg_config` must be in `PATH`, or `PG_CONFIG` must point to it; `native\build.cmd` also looks under `%ProgramFiles%\PostgreSQL`. The scripts pass `pg_config --includedir` and `--libdir` to the C compiler and link `libpq`. On Windows the build also copies `libpq.dll` together with `libssl`, `libcrypto`, `libintl` and `libiconv` into `native/build`, so the bridge can be loaded without PostgreSQL's `bin` directory on `PATH`.

## Tests

The tests in `tests/conformance/sql/runtime/` use SQLite and need no server. The PostgreSQL test lives in `tests/postgres/conformance/sql/runtime/` and expects a server at `localhost:5432` with user `admin` and password `cres` (database `postgres`). Run them from this folder:

```sh
crescc test tests
crescc test tests/postgres
```

On Windows `crescc` needs `cl`: run the command from a developer command prompt (`vcvars64.bat`).

These tests check the MySQL driver without a server only. `integration/mysql` checks it against a running server (MySQL or MariaDB); the connection comes from `CRESSQL_MYSQL_HOST`, `CRESSQL_MYSQL_PORT`, `CRESSQL_MYSQL_USER`, `CRESSQL_MYSQL_PASSWORD` and `CRESSQL_MYSQL_DATABASE` (default `cressql_test`, must exist):

```sh
crescc run integration/mysql
```

Every line ends in `ok` or `FAIL`; the exit code is the number of failures.
