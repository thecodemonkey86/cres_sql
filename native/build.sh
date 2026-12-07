#!/bin/sh
# Baut die C-Brücken native/build/libcressql_sqlite.so und libcressql_mysql.so (Linux)
# bzw. .dylib (macOS).
#   native/build.sh
# Liegt die SQLite-Amalgamation in native/sqlite/ (sqlite3.c und sqlite3.h), wird sie
# eingebunden; sonst wird gegen die SQLite des Systems gebunden (-lsqlite3, Paket
# libsqlite3-dev bzw. sqlite-devel; ohne Header genügt die Laufzeitbibliothek).
# libcressql_mysql braucht beim Bauen nichts von MySQL: sie lädt libmysqlclient bzw.
# libmariadb erst beim Verbinden.
# Der C-Compiler ist $CC, sonst cc.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cc=${CC:-cc}
out="$here/build"
mkdir -p "$out"
case "$(uname -s)" in
    Darwin) ext="dylib"; shared="-dynamiclib"; dl="" ;;
    *)      ext="so";    shared="-shared";     dl="-ldl" ;;
esac
lib="$out/libcressql_sqlite.$ext"
flags="-std=c11 -O2 -fPIC -fvisibility=hidden"
if [ -f "$here/sqlite/sqlite3.c" ]; then
    echo "with the SQLite amalgamation from native/sqlite"
    # shellcheck disable=SC2086
    "$cc" $flags $shared -DCSQ_HAVE_SQLITE3_H -DSQLITE_THREADSAFE=1 -I "$here/sqlite" \
        "$here/cressql_sqlite.c" "$here/sqlite/sqlite3.c" -o "$lib" -lpthread -lm -ldl
else
    link="-lsqlite3"
    hdr=""
    if printf '#include <sqlite3.h>\n' | "$cc" -E - >/dev/null 2>&1; then
        hdr="-DCSQ_HAVE_SQLITE3_H"
    fi
    if ! printf 'int main(void){return 0;}\n' | "$cc" -x c - -lsqlite3 -o /dev/null 2>/dev/null; then
        # nur die Laufzeitbibliothek (libsqlite3.so.0) ist installiert
        so=$(ls /usr/lib/*/libsqlite3.so.0 /usr/lib/libsqlite3.so.0 /usr/lib64/libsqlite3.so.0 2>/dev/null | head -n 1 || true)
        if [ -z "$so" ]; then
            echo "SQLite not found: install libsqlite3-dev or put the amalgamation into native/sqlite/" >&2
            exit 1
        fi
        link="$so"
    fi
    # shellcheck disable=SC2086
    "$cc" $flags $shared $hdr "$here/cressql_sqlite.c" -o "$lib" $link
fi
echo "Built $lib"

mylib="$out/libcressql_mysql.$ext"
# shellcheck disable=SC2086
"$cc" $flags $shared "$here/cressql_mysql.c" -o "$mylib" $dl
echo "Built $mylib"
