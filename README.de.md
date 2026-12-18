# creslib.sql

[English](README.md)

Eine SQL-Bibliothek für [Cres](https://github.com/thecodemonkey86/cres_lang), grob nach dem Vorbild von Qt SQL. Sie gehört nicht zur Standardbibliothek. Version 0.2.0 enthält zwei Treiber: SQLite, MySQL/MariaDB und PostgreSQL.

## Beispiel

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

Fehler werden als `SqlException` geworfen. Positionen von Spalten und Platzhaltern zählen ab 0. Eine `SqlDatabase` besitzt ihre Verbindung und schließt sie beim Freigeben; anders als in Qt gibt es keine globale Liste benannter Verbindungen.

## MySQL und MariaDB

```cres
SqlConnectOptions o = new SqlConnectOptions("shop");
o.hostName = "db.example.org";
o.userName = "app";
o.password = secret;
o.connectOptions = "MYSQL_OPT_CONNECT_TIMEOUT=5";
SqlDatabase db = SqlDatabase::open("mysql", o);
```

Der Treiber heißt `"mysql"` (auch `"mariadb"`, `"QMYSQL"`, `"QMARIADB"`). Er braucht zur Laufzeit die Client-Bibliothek von MySQL oder MariaDB, aber nicht zum Bauen: die Brücke lädt beim ersten Verbinden `libmysql.dll` oder `libmariadb.dll` (Windows), `libmysqlclient.so.N` oder `libmariadb.so.3` (Linux) bzw. die `.dylib` (macOS) aus dem Suchpfad des Systems. Eine bestimmte Datei nennt die Umgebungsvariable `CRESSQL_MYSQL_LIBRARY` oder die Option `CLIENT_LIBRARY=pfad`. Fehlt sie, wirft `open` eine `SqlException` (Code 2000). Programme, die nur SQLite benutzen, brauchen nichts von MySQL.

- Anweisungen werden auf dem Server vorbereitet. Benannte Platzhalter (`:name`) schreibt der Treiber in `?` um; ein Name, der mehrfach vorkommt, ist ein Parameter. Ergebnisse werden ganz zum Client geholt, `size()` ist bekannt.
- Werte: Ganzzahlen und `BIT` als INTEGER, `FLOAT`/`DOUBLE` als REAL, binäre Spalten (`BLOB`, `VARBINARY`, …) als BLOB, alles andere als TEXT, auch `DECIMAL` (verlustfrei, `toReal()` wandelt um) sowie Datum und Zeit (`"2026-12-07 13:45:00"`). `BIGINT UNSIGNED` über `i64::MAX` kommt als TEXT. `BOOLEAN` ist in MySQL `TINYINT(1)` und kommt als INTEGER.
- `connectOptions` (Namen wie bei QMYSQL): `UNIX_SOCKET`, `MYSQL_OPT_CONNECT_TIMEOUT`, `MYSQL_OPT_READ_TIMEOUT`, `MYSQL_OPT_WRITE_TIMEOUT`, `MYSQL_SET_CHARSET_NAME` (Standard `utf8mb4`), `MYSQL_INIT_COMMAND`, `CLIENT_COMPRESS`, `CLIENT_FOUND_ROWS=0` (UPDATE zählt dann nur wirklich geänderte Zeilen; Standard sind wie bei SQLite alle passenden), `CLIENT_MULTI_STATEMENTS=0`, `CLIENT_LIBRARY`. Unbekannte Optionen sind ein Fehler.
- `exec` nimmt mehrere Anweisungen, durch `;` getrennt. `readOnly` setzt `SET SESSION TRANSACTION READ ONLY`; `create` und `busyTimeoutMillis` gelten nur für SQLite.
- `inTransaction()` kennt nur Transaktionen, die über `SqlDatabase` begonnen wurden. Nach `close()` melden offene Abfragen beim Lesen Fehler 2006.

## PostgreSQL

`SqlDatabase::drivers()` liefert `sqlite` und `postgres`. Der PostgreSQL-Treiber wird über `"postgres"`, `"postgresql"`, `"psql"` oder `"qpsql"` gewählt. Die Verbindungsdaten stehen in `SqlConnectOptions`; `databaseName` ist die Datenbank, `hostName` standardmäßig der lokale Rechner, `port` 5432. `connectOptions` wird an die libpq-Conninfo-Zeichenkette angehängt (zum Beispiel `sslmode=disable`).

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

Platzhalter dürfen als `?`, `:name`, `@name`, `$name` oder natives PostgreSQL `$1` geschrieben werden. Benannte Platzhalter dürfen sich wiederholen; derselbe Name bezeichnet dann einen Parameter. Anweisungen werden auf dem Server vorbereitet, Syntaxfehler meldet also schon `prepare`. PostgreSQL-Typen werden auf `SqlType` abgebildet: Wahrheitswerte, smallint/integer/bigint/oid, real/double precision/numeric, bytea und Text für alles andere (auch Datum/Zeit, uuid, json und Arrays). `lastInsertId()` nutzt `lastval()` nach einem `INSERT` im Autocommit-Modus; innerhalb einer Transaktion `INSERT ... RETURNING id` verwenden. `tables(SqlTableType::Tables)` und `Views` listen Objekte im aktuellen Schema, `SystemTables` listet Einträge aus `pg_catalog` und `information_schema` mit Schema-Präfix.

## Typen

| Typ | Entspricht in Qt | Zweck |
|---|---|---|
| `SqlDatabase` | `QSqlDatabase` | Verbindung: `open`, `exec`, `prepare`, `query`, Transaktionen (`transaction`, `commit`, `rollback`, `transact`), `tables`, `record`, `escapeIdentifier` |
| `SqlQuery` | `QSqlQuery` | Anweisung und Ergebnis: Binden nach Name oder Position, `exec`, `next`, `value`, `record`, `lastInsertId` |
| `SqlValue`, `SqlType` | `QVariant` | Ein Wert: NULL, Wahrheitswert, Ganzzahl, Gleitkommazahl, Text oder BLOB, mit Umwandlungen (`toInt`, `toReal`, `toBool`, `toText`, `toBlob`) |
| `SqlField`, `SqlRecord` | `QSqlField`, `QSqlRecord` | Spaltenbeschreibungen und Zeilen |
| `SqlException`, `SqlErrorType` | `QSqlError` | Fehler als Ausnahmen |
| `SqlDriver`, `SqlResult`, `SqlFeature`, `SqlTableType`, `SqlConnectOptions` | `QSqlDriver`, `QSqlResult` | Treiber-Schnittstelle; `SqlDatabase::withDriver` nimmt eigene Treiber an |

## Einbinden

Als lokale Abhängigkeit mit erlaubtem nativem Code:

```yaml
dependencies:
  - name: creslib.sql
    path: ../cres_sql
    allowNative: true
```

## Die nativen Brücken bauen

Die Treiber rufen die C-Brücken `native/cressql_sqlite.c` und `native/cressql_mysql.c` über `extern("cressql_sqlite")` bzw. `extern("cressql_mysql")` auf. `cres.yaml` nennt beide unter `nativeLibraries` mit ihren Quellen; der Cres-Compiler übersetzt sie mit, wenn er ein Programm baut oder ausführt, das die Bibliothek benutzt (crescc ab M35). Einen eigenen Bauschritt gibt es nicht; nötig ist der C-Compiler, den `crescc build` ohnehin braucht (MSVC unter Windows, sonst `cc`).
Der SQLite-Treiber ruft die C-Brücke `native/cressql_sqlite.c` über `extern("cressql_sqlite")` auf, der PostgreSQL-Treiber `native/cressql_postgres.c` über `extern("cressql_postgres")`. Sie werden einmal gebaut, bevor ein Programm mit der Bibliothek übersetzt wird; die Ergebnisse liegen in `native/build/`, das `cres.yaml` als `nativePaths` nennt.

SQLite selbst kommt vom System: `winsqlite3.dll` ab Windows 10 (Header und Importbibliothek aus dem Windows SDK), `libsqlite3.so.0` unter Linux, `libsqlite3` unter macOS. Die MySQL-Brücke braucht beim Bauen weder Header noch Bibliotheken von MySQL; sie lädt `libmariadb` bzw. `libmysql` erst beim Verbinden.
- Windows (MSVC, x64): `native\build.cmd` erzeugt `cressql_sqlite.dll` und `cressql_postgres.dll`. Ist `cl` nicht im Suchpfad, wird die Umgebung von Visual Studio über `vswhere` geladen.
- Linux und macOS: `native/build.sh` erzeugt `libcressql_sqlite.so`/`.dylib` und `libcressql_postgres.so`/`.dylib` (Compiler `$CC`, sonst `cc`).

Für SQLite gilt: Liegt die Amalgamation in `native/sqlite/` (`sqlite3.c`, `sqlite3.h`), wird sie mit übersetzt. Sonst bindet die Brücke gegen die SQLite des Systems: `winsqlite3.dll` ab Windows 10 (Header und Importbibliothek aus dem Windows SDK), `libsqlite3` unter Linux und macOS.

Für PostgreSQL braucht der Bau die libpq-Header und -Bibliothek. `pg_config` muss im `PATH` liegen oder `PG_CONFIG` darauf zeigen; `native\build.cmd` sucht außerdem unter `%ProgramFiles%\PostgreSQL`. Die Skripte reichen `pg_config --includedir` und `--libdir` an den C-Compiler weiter und binden `libpq`. Unter Windows kopiert der Bau zusätzlich `libpq.dll` samt `libssl`, `libcrypto`, `libintl` und `libiconv` nach `native/build`, damit die Brücke auch ohne PostgreSQLs `bin`-Verzeichnis im `PATH` geladen werden kann.

## Tests

Die Tests in `tests/conformance/sql/runtime/` nutzen SQLite und brauchen keinen Server. Der PostgreSQL-Test liegt in `tests/postgres/conformance/sql/runtime/` und erwartet einen Server auf `localhost:5432` mit Benutzer `admin` und Passwort `cres` (Datenbank `postgres`). Ausführen in diesem Ordner:

```sh
crescc test tests
crescc test tests/postgres
```

Unter Windows braucht `crescc` den Compiler `cl`: den Befehl aus einer Developer-Eingabeaufforderung (`vcvars64.bat`) starten.

Der MySQL-Treiber wird dort nur ohne Server geprüft. `integration/mysql` prüft ihn gegen einen laufenden Server (MySQL oder MariaDB); Verbindung über `CRESSQL_MYSQL_HOST`, `CRESSQL_MYSQL_PORT`, `CRESSQL_MYSQL_USER`, `CRESSQL_MYSQL_PASSWORD` und `CRESSQL_MYSQL_DATABASE` (Standard `cressql_test`, muss es geben):

```sh
crescc run integration/mysql
```

Jede Zeile endet mit `ok` oder `FAIL`, der Exit-Code ist die Zahl der Fehlschläge.
