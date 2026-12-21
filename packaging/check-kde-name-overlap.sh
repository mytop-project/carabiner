#!/usr/bin/env bash
# Prove that Lavender's packages share no name with KDE's (tracker #1013).
#
# Rule (Mech, 2026-12-21): "Our libraries need to namespace differently, even if they're the same
# code with only a single line changed." KDE and Lavender share one install, so a Lavender library,
# QML module, CMake package, Plasma plugin or package, or exported C++ symbol with a KDE name can
# replace KDE's copy in some process.
#
# Usage: check-kde-name-overlap.sh LAVENDER_RPM_DIR STOCK_RPM_DIR
#   LAVENDER_RPM_DIR  the Lavender (and Rainbow) RPMs to check
#   STOCK_RPM_DIR     the Fedora KDE RPMs of the same release to check against
# Exit status: 0 no shared name; 1 a shared name (each one is printed); 2 usage or tool error.
#
# Checked, each as the intersection of the two sides, which must be empty:
#   soname      DT_SONAME of every ELF file
#   qml         "module" line of every qmldir
#   cmake       directory name of every <Name>Config.cmake or <name>-config.cmake
#   plasma      Plasma plugin ids (plugins/plasma/**.so, by file name) and package ids
#               (share/plasma/<type>/<id> directories, under any prefix)
#   symbol      defined, non-weak dynamic symbols of every ELF file that has a SONAME
#               (a library another binary can link); plugins are loaded privately and skipped.
#               Symbols that are not the code's own are left out: template instantiations and
#               typeinfo of std:: and Qt types (identical in every library that uses them) and
#               the Qt plugin entry points.
# Used by lavender-workspace, the Rainbow plasma-desktop fork and carabiner's composite build.
set -euo pipefail

[ "$#" = 2 ] || { echo 'usage: check-kde-name-overlap.sh LAVENDER_RPM_DIR STOCK_RPM_DIR' >&2; exit 2; }
for tool in rpm2cpio cpio readelf nm c++filt find sort comm; do
    command -v "$tool" >/dev/null || { echo "check-kde-name-overlap: $tool is missing" >&2; exit 2; }
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

unpack() { # unpack RPM_DIR DEST
    mkdir -p "$2"
    local found=0 r
    for r in "$1"/*.rpm; do
        [ -e "$r" ] || continue
        case $r in *.src.rpm) continue ;; esac
        found=1
        (cd "$2" && rpm2cpio "$r" | cpio -idm --quiet --no-absolute-filenames)
    done
    [ "$found" = 1 ] || { echo "check-kde-name-overlap: no RPMs in $1" >&2; exit 2; }
}

names() { # names TREE KIND  -> one name per line, sorted, unique
    local tree=$1
    case $2 in
        soname)
            find "$tree" -type f \( -name '*.so*' -o -perm -u+x \) -print0 |
                xargs -0 -r sh -c 'for f; do readelf -d "$f" 2>/dev/null; done; exit 0' sh |
                sed -n 's/.*(SONAME).*\[\(.*\)\].*/\1/p' ;;
        qml)
            find "$tree" -type f -name qmldir -print0 | xargs -0 -r sed -n 's/^module[[:space:]]\+\([^[:space:]]\+\).*/\1/p' || : ;;
        cmake)
            find "$tree" -type f \( -name '*Config.cmake' -o -name '*-config.cmake' \) -path '*/cmake/*' |
                sed 's|.*/cmake/\([^/]*\)/.*|\1|' ;;
        plasma)
            find "$tree" -type f -path '*/plugins/plasma/*' -name '*.so' | sed 's|.*/||; s|\.so$||'
            find "$tree" -mindepth 1 -type d -path '*/share/plasma/*/*' | sed -n 's|.*/share/plasma/[^/]*/\([^/]*\)$|\1|p' ;;
        symbol)
            local f
            while IFS= read -r -d '' f; do
                readelf -d "$f" 2>/dev/null | grep -q '(SONAME)' || continue
                # Defined (not U), global, non-weak: T D B R and the like, upper case; W V u are weak/unique.
                nm -D --defined-only "$f" 2>/dev/null | awk '$2 ~ /^[TDBRGS]$/ {print $3}' || :
            done < <(find "$tree" -type f -name '*.so*' -print0) | own_symbols ;;
    esac | sort -u
}

# Keep a mangled symbol only when it is the code's own: drop Qt plugin entry points and anything
# whose demangled name (after "typeinfo for", "guard variable for" and the like) is std:: or Qt's.
own_symbols() {
    sort -u | while IFS= read -r sym; do
        case $sym in qt_plugin_instance|qt_plugin_query_metadata*) continue ;; esac
        printf '%s\t%s\n' "$sym" "$(printf '%s\n' "$sym" | c++filt)"
    done | awk -F '\t' '{
        d = $2
        sub(/^(typeinfo name for|typeinfo for|guard variable for|vtable for|VTT for|construction vtable for) /, "", d)
        if (d ~ /^(std::|__gnu_cxx::|QtPrivate::|QMetaType|QMetaSequence|QMetaAssociation|QtMetaContainerPrivate::|QList<|QHash<|QMap<|QSet<|QArrayData|QTypedArrayData|QSharedPointer<|QtSharedPointer::)/) next
        print $1
    }'
}

unpack "$1" "$work/lavender"
unpack "$2" "$work/stock"

status=0
for kind in soname qml cmake plasma symbol; do
    names "$work/lavender" "$kind" > "$work/lavender.$kind"
    names "$work/stock" "$kind" > "$work/stock.$kind"
    shared=$(comm -12 "$work/lavender.$kind" "$work/stock.$kind")
    printf '%-7s Lavender %5d, stock %6d, shared %d\n' "$kind" \
        "$(wc -l < "$work/lavender.$kind")" "$(wc -l < "$work/stock.$kind")" "$(printf '%s' "$shared" | grep -c . || :)"
    if [ -n "$shared" ]; then
        printf '%s\n' "$shared" | head -n 50 | sed "s/^/FAIL: $kind shared with KDE: /" >&2
        status=1
    fi
done
exit "$status"
