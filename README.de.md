# creslib.sql

[English](README.md)

Eine SQL-Bibliothek für [Cres](https://github.com/thecodemonkey86/cres_lang), grob nach dem Vorbild von Qt SQL. Sie gehört nicht zur Standardbibliothek. Version 0.1.0 enthält einen Treiber, SQLite.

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

Der SQLite-Treiber ruft die C-Brücke `native/cressql_sqlite.c` über `extern("cressql_sqlite")` auf. Sie wird einmal gebaut, bevor ein Programm mit der Bibliothek übersetzt wird; das Ergebnis liegt in `native/build/`, das `cres.yaml` als `nativePaths` nennt.

- Windows (MSVC, x64): `native\build.cmd` erzeugt `cressql_sqlite.dll`. Ist `cl` nicht im Suchpfad, wird die Umgebung von Visual Studio über `vswhere` geladen.
- Linux und macOS: `native/build.sh` erzeugt `libcressql_sqlite.so` bzw. `.dylib` (Compiler `$CC`, sonst `cc`).

Liegt die SQLite-Amalgamation in `native/sqlite/` (`sqlite3.c`, `sqlite3.h`), wird sie mit übersetzt. Sonst bindet die Brücke gegen die SQLite des Systems: `winsqlite3.dll` ab Windows 10 (Header und Importbibliothek aus dem Windows SDK), `libsqlite3` unter Linux und macOS.

## Tests

Die Tests in `tests/conformance/sql/runtime/` sind Projekte mit erwarteter Ausgabe in ihrer `cres.yaml`. Ausführen in diesem Ordner:

```sh
crescc test tests
```

Unter Windows braucht `crescc` den Compiler `cl`: den Befehl aus einer Developer-Eingabeaufforderung (`vcvars64.bat`) starten.
