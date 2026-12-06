# creslib.sql – Arbeitsstand

SQL-Bibliothek für Cres (nicht Teil der Standardbibliothek), grob nach Qt SQL.
Sprache und Compiler: `C:\Users\Bernhard\claude\r++` (Spezifikation dort, v. a.
`Cres C Interop.md`, `Cres Packages and Projects.md`, `Cres Standard Library.md`).

## Aufbau
- `cres.yaml`: Library `creslib.sql`, `native: true`, `nativePaths: [native/build]`.
  Der Name `creslib.sql` ist ein Vorschlag (Owner `cres` ist reserviert); vor dem
  Veröffentlichen ggf. umbenennen (alle `package`/`using`-Zeilen).
- `src/creslib/sql/`: `SqlValue` (QVariant-Ersatz, `SqlType`), `SqlException`
  (QSqlError als Ausnahme), `SqlField`/`SqlRecord`, `SqlDriver`/`SqlResult` (abstrakte
  Treiber-Schnittstelle, `SqlFeature`, `SqlTableType`, `SqlConnectOptions`),
  `SqlDatabase`, `SqlQuery`.
- `src/creslib/sql/sqlite/Sqlite.cres`: SQLite-Treiber über `extern("cressql_sqlite")`.
- `native/cressql_sqlite.c`: C-Brücke (Handles, Fehlercodes, BLOB-Kopie), weil
  Kapitel 15 keine `sqlite3**`-Ausgabeparameter kennt. `native/build.sh` baut
  `native/build/libcressql_sqlite.so` (mit `native/sqlite/sqlite3.c`, falls vorhanden,
  sonst gegen System-SQLite). `native\build.cmd` baut unter Windows (MSVC, lädt
  vcvars über vswhere) `native\build\cressql_sqlite.dll`: mit Amalgamation aus
  `native\sqlite\`, sonst gegen `winsqlite3.dll` aus dem Windows SDK (`CSQ_WINSQLITE`).
- Tests: `tests/conformance/sql/runtime/t0*/` (Projekte mit `# Erwartet:`-Kopf),
  ausführen mit `crescc test tests` im Repo-Wurzelverzeichnis.

## Stand (06.12.2026)
- `crescc diagnose` ohne Fehler; t01–t03 bestehen unter Windows (crescc.exe aus
  `r++\cres-compiler\build`, in einer vcvars64-Umgebung) und zuvor t01/t02 unter Linux.
- README.md / README.de.md, .gitignore und erster Commit erledigt.
- Offen: vor dem Veröffentlichen den Paketnamen klären (siehe oben); t03 unter Linux
  noch nicht ausgeführt.

## Gefundene Compiler-Bugs (crescc M31) – Umgehungen sind im Code kommentiert
1. `switch (Extern::f(...))` direkt auf einem extern-Aufruf: `crescc c` stürzt mit
   `IndexError: Range -1..0 is outside 0..0` ab. Umgehung: Ergebnis erst in eine Variable.
2. Statischer Aufruf mit lokalen Variablen im `base(...)`-Argument eines Konstruktors
   (Klasse erbt von Exception) verdirbt den Speicher (Segfault beim Freigeben).
   Minimalbeispiel: Klasse SqlException mit `: base(SqlException::compose(...))`,
   wobei compose `string m = …; m = m + …;` und einen switch enthält. Umgehung:
   `: base(text)` und `this.message = compose(...)` im Rumpf.
3. Eine Methode mit eigenem Rückgabewert (`own byte[]?`, `own i64[]`), direkt auf dem
   Ergebnis einer `ref`-Methode aufgerufen und einer Variablen zugewiesen
   (`byte[]? b = q.value(0).toBlob();`), meldet fälschlich R-5.24 („call returns a
   borrow“); `string`- und Zahlen-Rückgaben sind nicht betroffen. Umgehung:
   `ref SqlValue v = q.value(0); byte[]? b = v.toBlob();` (in t03).
