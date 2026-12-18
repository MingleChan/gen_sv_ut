#!/usr/bin/env bash
# Check ELF imports without loading the executable or any of its dependencies.
set -u
export LC_ALL=C
if (( $# == 0 )); then
    echo 'Usage: bash tools/check-el7-abi.sh ELF [ELF ...]' >&2
    exit 2
fi
command -v readelf >/dev/null || { echo 'GNU readelf required' >&2; exit 2; }
result=0
for elf in "$@"; do
    if ! report=$(readelf -W -h -l -d -V -- "$elf"); then
        echo "[FAIL] $elf: cannot inspect ELF" >&2
        result=1
        continue
    fi
    if ! awk -v file="$elf" '
        function reject(why) { print "[FAIL] " file ": " why; bad=1 }
        function newer(a,b,   i,x,y,n,m) {
            n=split(a,x,/[.]/); m=split(b,y,/[.]/)
            for (i=1; i<=n || i<=m; i++)
                if (x[i]+0 != y[i]+0) return x[i]+0 > y[i]+0
            return 0
        }
        BEGIN {
            limit["GLIBC"]="2.17"; limit["GLIBCXX"]="3.4.19"; limit["CXXABI"]="1.3.7"
        }
        /Class:.*ELF64/ { wide=1 }
        /Machine:.*X86-64/ { x64=1 }
        /Type:.*(DYN|EXEC)/ { linked=1 }
        /Requesting program interpreter:/ && !/\/lib64\/ld-linux-x86-64.so.2\]/ {
            reject("unexpected program interpreter")
        }
        /\(RELR\)/ { reject("DT_RELR requires a newer loader") }
        /^Version / { needs=($2=="needs") }
        needs && /Name:/ {
            for (i=1; i<NF; i++) if ($i=="Name:") {
                tag=$(i+1)
                if (tag !~ /^(GLIBC|GLIBCXX|CXXABI)_/) continue
                family=substr(tag,1,index(tag,"_")-1)
                v=substr(tag,index(tag,"_")+1)
                if (v !~ /^[0-9]+([.][0-9]+)*$/ || newer(v,limit[family]))
                    reject(tag " exceeds or is outside EL7 baseline " family "_" limit[family])
                else if (newer(v,peak[family])) peak[family]=v
            }
        }
        END {
            if (!wide || !x64 || !linked) reject("expected linked x86-64 ELF")
            if (bad) exit 1
            printf "[OK] %s", file
            for (key in peak) if (peak[key]!="") printf " %s_%s", key,peak[key]
            print ""
        }
    ' <<<"$report"; then
        result=1
    fi
done
exit "$result"
