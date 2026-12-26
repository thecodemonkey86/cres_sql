# creslib.sql – Arbeitsstand

SQL-Bibliothek für Cres (nicht Teil der Standardbibliothek), grob nach Qt SQL.
Sprache und Compiler: `C:\Users\Bernhard\claude\r++` (Spezifikation dort, v. a.
`Cres C Interop.md`, `Cres Packages and Projects.md`, `Cres Standard Library.md`).

## Aufbau
- `cres.yaml`: Library `creslib.sql`, `native: true`, `nativeLibraries` mit den Quellen der
  C-Brücken (R-15.20, crescc ab M35): Der Compiler baut sie mit, Bauskripte gibt es nicht mehr.
  SQLite kommt vom System (`libsWindows: [winsqlite3]` mit `CSQ_WINSQLITE`, `libsLinux:
  [":libsqlite3.so.0"]` ohne Header, `libsMacos: [sqlite3]` mit `CSQ_HAVE_SQLITE3_H`).
  Der Name `creslib.sql` ist ein Vorschlag (Owner `cres` ist reserviert); vor dem
  Veröffentlichen ggf. umbenennen (alle `package`/`using`-Zeilen).
- `src/creslib/sql/`: `SqlValue` (QVariant-Ersatz, `SqlType`), `SqlException`
  (QSqlError als Ausnahme), `SqlField`/`SqlRecord`, `SqlDriver`/`SqlResult` (abstrakte
  Treiber-Schnittstelle, `SqlFeature`, `SqlTableType`, `SqlConnectOptions`),
  `SqlDatabase`, `SqlQuery`.
- `src/creslib/sql/sqlite/Sqlite.cres`: SQLite-Treiber über `extern("cressql_sqlite")`.
- `src/creslib/sql/mysql/Mysql.cres`: MySQL/MariaDB-Treiber über `extern("cressql_mysql")`;
  schreibt `:name`-Platzhalter in `?` um (`MysqlSql`). `native/cressql_mysql.c` lädt
  libmysql/libmariadb erst beim Verbinden (dlopen/LoadLibrary), weil crescc alle
  extern-Bibliotheken vor `main` lädt (R-15.12); MYSQL_BIND/MYSQL_FIELD sind dort nachgebildet.
  Verbindungsaufbau in einem C-Aufruf (`csq_my_connect`, 13 Argumente; seit M35 übergibt auch
  der Interpreter bis zu 24).
- `src/creslib/sql/postgres/Postgres.cres`: PostgreSQL-Treiber über
  `extern("cressql_postgres")`; Platzhalter (`?`, `:name`, `@name`, `$name`, `$1`)
  werden auf `$1 ...` umgeschrieben, Anweisungen serverseitig vorbereitet.
- `native/cressql_sqlite.c`: C-Brücke (Handles, Fehlercodes, BLOB-Kopie), weil
  Kapitel 15 keine `sqlite3**`-Ausgabeparameter kennt.
- Tests: `tests/conformance/sql/runtime/t0*/` (Projekte mit `# Erwartet:`-Kopf),
  ausführen mit `crescc test tests` im Repo-Wurzelverzeichnis. t04 prüft MySQL
  ohne Server, t05 PostgreSQL.
- `integration/mysql`: Prüfprogramm gegen einen echten Server (Umgebungsvariablen
  `CRESSQL_MYSQL_*`, siehe README), `crescc run integration/mysql`.
- `native/cressql_postgres.c`: C-Brücke für libpq (`PQprepare`/`PQexecPrepared`,
  Textparameter, bytea-Dekodierung, Transaktionsstatus). Lädt libpq wie die MySQL-Brücke erst
  beim Verbinden (`CRESSQL_POSTGRES_LIBRARY` nennt eine Datei); die benutzten Teile von
  `libpq-fe.h` sind dort nachgebildet.
- Tests mit Server: `tests/postgres/conformance/sql/runtime/t01_postgres/` (lokaler
  PostgreSQL-Server auf 5432, Benutzer `admin`, Passwort `cres`; `crescc test tests/postgres`).

## Stand (26.12.2026)
- `cressql_postgres` stand nicht in `nativeLibraries`: Aus einem frischen Checkout scheiterten
  deshalb alle Programme mit der Bibliothek. Jetzt baut der Compiler die Brücke mit, ohne Header
  und Bibliotheken von PostgreSQL.
- Die Treibernamen `sqlite3`, `QSQLITE`, `QMYSQL`, `mariadb`, `QMARIADB` gehen wieder (README, t02
  und t04 setzen sie voraus); `isDriverAvailable` kennt dieselben Namen wie `open`.
- t01–t05 bestehen unter Windows mit `crescc test`, `--interp` und `cresc test`, ebenso der Test
  mit einem PostgreSQL-Server. Unter Linux und macOS nicht ausgeführt.

## Stand (07.12.2026)
- Version 0.3.0 (M35 von crescc): `nativeLibraries` statt `native/build.cmd` und `build.sh`,
  ein Aufruf für den Verbindungsaufbau. t01–t04 bestehen unter Windows aus einem frischen Checkout
  mit `crescc test tests`, `crescc test --interp tests` und `cresc test tests`. `csq_my_connect`
  ist gegen einen echten Server noch nicht gelaufen (`integration/mysql`).
- Version 0.2.0: MySQL/MariaDB-Treiber dazu. t01–t04 bestehen unter Windows nativ und mit
  `--interp`; `integration/mysql` besteht nativ und mit `--interp` gegen MariaDB 11.4.14
  (Windows-ZIP, libmariadb.dll). Nicht getestet: Oracle-MySQL-Server und libmysql.dll, Linux und
  macOS zur Laufzeit (unter Linux nur gebaut, gcc -Wall -Wextra ohne Warnung), der
  Textprotokoll-Ausweg für nicht vorbereitbare Anweisungen (Fehler 1295; MariaDB bereitet alles vor).
- `crescc diagnose` ohne Fehler; t01–t03 bestehen unter Windows nativ und mit `--interp`
  (crescc.exe aus `r++\cres-compiler\build`, Stand b0296ab, in einer vcvars64-Umgebung);
  unter Linux liefen zuvor nur t01/t02.
- README.md / README.de.md, .gitignore und erster Commit erledigt.
- Offen: vor dem Veröffentlichen den Paketnamen klären (siehe oben); t03 unter Linux
  noch nicht ausgeführt. `crescc fmt --check` ist seit M35 ohne Befund (`extern("…")`).

## Behobener crescc-Fehler (gefunden und behoben 07.12.2026)
`crescc test` (parallel) baut Laufzeittests, deren Dateien „timeout“, „sleep“, „Duration“ …
enthalten, im Teilprozess vor (`ConformanceTest.prebuild`) und verschob dabei nur die .exe, nicht
die DLLs daneben: STATUS_DLL_NOT_FOUND (-1073741515) im Releasemodus unter Windows. Behoben in r++
(die DLLs ziehen mit um); die Umgehung in t04 („bad number“ statt „bad timeout“) ist entfernt.
Mit einem älteren crescc `-j 1` verwenden.

## Frühere Compiler-Bugs (crescc M31) – behoben, Umgehungen am 07.12.2026 entfernt
Die Bibliothek braucht damit einen crescc ab Commit b0296ab (r++, 07.12.2026).
1. `switch (Extern::f(...))` direkt auf einem extern-Aufruf ließ `crescc c` mit
   `IndexError: Range -1..0 is outside 0..0` abstürzen. Behoben mit M34.
2. `: base(<berechneter Wert>)` in einem Konstruktor (etwa `base(SqlException::compose(...))`
   oder `base("a" + b)`) gab die Zwischenwerte frei, bevor der Basiskonstruktor lief
   (Absturz im nativen Code). Behoben in b0296ab.
3. Eine Methode mit eigenem Rückgabewert direkt auf dem Ergebnis einer `ref`-Methode
   (`byte[]? b = q.value(0).toBlob();`) meldete fälschlich R-5.24. Behoben in b0296ab.
