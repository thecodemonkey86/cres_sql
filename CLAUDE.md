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

## Stand (07.12.2026)
- `crescc diagnose` ohne Fehler; t01–t03 bestehen unter Windows nativ und mit `--interp`
  (crescc.exe aus `r++\cres-compiler\build`, Stand b0296ab, in einer vcvars64-Umgebung);
  unter Linux liefen zuvor nur t01/t02.
- README.md / README.de.md, .gitignore und erster Commit erledigt.
- Offen: vor dem Veröffentlichen den Paketnamen klären (siehe oben); t03 unter Linux
  noch nicht ausgeführt. `crescc fmt --check` bemängelt in `Sqlite.cres` nur
  `extern("…")` (der Formatierer will `extern ("…")`).

## Frühere Compiler-Bugs (crescc M31) – behoben, Umgehungen am 07.12.2026 entfernt
Die Bibliothek braucht damit einen crescc ab Commit b0296ab (r++, 07.12.2026).
1. `switch (Extern::f(...))` direkt auf einem extern-Aufruf ließ `crescc c` mit
   `IndexError: Range -1..0 is outside 0..0` abstürzen. Behoben mit M34.
2. `: base(<berechneter Wert>)` in einem Konstruktor (etwa `base(SqlException::compose(...))`
   oder `base("a" + b)`) gab die Zwischenwerte frei, bevor der Basiskonstruktor lief
   (Absturz im nativen Code). Behoben in b0296ab.
3. Eine Methode mit eigenem Rückgabewert direkt auf dem Ergebnis einer `ref`-Methode
   (`byte[]? b = q.value(0).toBlob();`) meldete fälschlich R-5.24. Behoben in b0296ab.
