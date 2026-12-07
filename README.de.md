# creslib.sql

[English](README.md)

Eine SQL-Bibliothek für [Cres](https://github.com/thecodemonkey86/cres_lang), grob nach dem Vorbild von Qt SQL. Sie gehört nicht zur Standardbibliothek. Version 0.2.0 enthält zwei Treiber: SQLite und MySQL/MariaDB.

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

## Die native Brücke bauen

Die Treiber rufen die C-Brücken `native/cressql_sqlite.c` und `native/cressql_mysql.c` über `extern("cressql_sqlite")` bzw. `extern("cressql_mysql")` auf. Sie werden einmal gebaut, bevor ein Programm mit der Bibliothek übersetzt wird; das Ergebnis liegt in `native/build/`, das `cres.yaml` als `nativePaths` nennt.

- Windows (MSVC, x64): `native\build.cmd` erzeugt `cressql_sqlite.dll` und `cressql_mysql.dll`. Ist `cl` nicht im Suchpfad, wird die Umgebung von Visual Studio über `vswhere` geladen.
- Linux und macOS: `native/build.sh` erzeugt `libcressql_sqlite.so` und `libcressql_mysql.so` bzw. `.dylib` (Compiler `$CC`, sonst `cc`).

Liegt die SQLite-Amalgamation in `native/sqlite/` (`sqlite3.c`, `sqlite3.h`), wird sie mit übersetzt. Sonst bindet die Brücke gegen die SQLite des Systems: `winsqlite3.dll` ab Windows 10 (Header und Importbibliothek aus dem Windows SDK), `libsqlite3` unter Linux und macOS. Die MySQL-Brücke braucht beim Bauen weder Header noch Bibliotheken von MySQL.

## Tests

Die Tests in `tests/conformance/sql/runtime/` sind Projekte mit erwarteter Ausgabe in ihrer `cres.yaml`. Ausführen in diesem Ordner:

```sh
crescc test tests
```

Unter Windows braucht `crescc` den Compiler `cl`: den Befehl aus einer Developer-Eingabeaufforderung (`vcvars64.bat`) starten.

Der MySQL-Treiber wird dort nur ohne Server geprüft. `integration/mysql` prüft ihn gegen einen laufenden Server (MySQL oder MariaDB); Verbindung über `CRESSQL_MYSQL_HOST`, `CRESSQL_MYSQL_PORT`, `CRESSQL_MYSQL_USER`, `CRESSQL_MYSQL_PASSWORD` und `CRESSQL_MYSQL_DATABASE` (Standard `cressql_test`, muss es geben):

```sh
crescc run integration/mysql
```

Jede Zeile endet mit `ok` oder `FAIL`, der Exit-Code ist die Zahl der Fehlschläge.
