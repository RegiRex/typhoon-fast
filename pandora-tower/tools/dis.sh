# dis.sh RECOMP_DIR ADDR : the PowerPC listing of one recompiled function (ADDR in capitals, as 803E8900)
cd "$1"; f=$(grep -l "^void f_$2" recomp_*.cpp); n=$(grep -n "^void f_$2" $f | cut -d: -f1); sed -n "$n,/^}/p" $f | grep -o "// 80.*" | cut -c4-
