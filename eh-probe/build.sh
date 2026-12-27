#!/bin/bash
# LLVM=<clang の bin> ./build.sh <出力先>    ehx-{x86,x64,x86-eha,x64-eha,arm64}.exe を組む (CRT は vcruntime140 と ucrtbase)
set -e
cd "$(dirname "$0")"; O=${1:?出力先}; mkdir -p "$O"; T=$(mktemp -d); trap 'rm -r "$T"' EXIT
F="-O2 -fms-extensions -fcxx-exceptions -fexceptions -std=c++17 -Wno-microsoft-exception-spec -Wno-ignored-attributes -mno-stack-arg-probe"
def() { # 名前 DLL 記号...
    local n=$1 d=$2; shift 2; { echo "LIBRARY $d"; echo EXPORTS; printf '%s\n' "$@"; } > "$T/$n.def"; }
one() { # 出力 target machine EHの記号の DLL
    local o=$1 t=$2 m=$3 eh=$4 k=; [ "$m" = i386 ] && k=1
    if [ $k ]; then
        def k kernel32.dll RaiseException@16 CreateThread@24 WaitForSingleObject@8 CloseHandle@4 ExitProcess@4 GetStdHandle@4 WriteFile@20 GetCommandLineA@0 SetUnhandledExceptionFilter@4
        def v $eh _CxxThrowException@8==_CxxThrowException __CxxFrameHandler3 $([ $eh = msvcrt.dll ] || echo __std_terminate) _except_handler3 memset memcpy __uncaught_exceptions _set_se_translator _setjmp3 longjmp __CxxLongjmpUnwind@4
    else
        def k kernel32.dll RaiseException CreateThread WaitForSingleObject CloseHandle ExitProcess GetStdHandle WriteFile GetCommandLineA SetUnhandledExceptionFilter
        def v $eh _CxxThrowException __CxxFrameHandler3 __std_terminate __C_specific_handler memset memcpy __uncaught_exceptions _set_se_translator _setjmp==__intrinsic_setjmp _setjmpex==__intrinsic_setjmpex longjmp
    fi
    local P=$([ $k ] && echo PA || echo PEA) C=$([ $k ] && echo PB || echo PEB)
    { echo LIBRARY msvcp140.dll; echo EXPORTS; for x in Create Destroy CurrentException; do echo "?__ExceptionPtr$x@@YAX${P}X@Z"; done; echo "?__ExceptionPtrRethrow@@YAX${C}X@Z"; } > "$T/p.def"
    { echo LIBRARY ucrtbase.dll; echo EXPORTS; echo set_terminate; echo terminate; } > "$T/u.def"
    for l in k v p u; do "$LLVM/llvm-dlltool" -m $m ${k:+-k} -d "$T/$l.def" -l "$T/$l.lib"; done
    for s in ehx rt; do "$LLVM/clang" --target=$t-pc-windows-msvc $F $5 $([ $s = rt ] && echo -fno-rtti) -c $s.cpp -o "$T/$s.obj"; done
    "$LLVM/lld-link" -nologo -nodefaultlib ${k:+-safeseh:no} -subsystem:console -entry:main -out:"$O/$o" "$T/ehx.obj" "$T/rt.obj" "$T/k.lib" "$T/v.lib" "$T/p.lib" "$T/u.lib"
}
one ehx-x86.exe i686 i386 vcruntime140.dll -msse2
one ehx-x64.exe x86_64 i386:x86-64 vcruntime140.dll
one ehx-x86-eha.exe i686 i386 vcruntime140.dll "-msse2 -fasync-exceptions -DEHA"
one ehx-x64-eha.exe x86_64 i386:x86-64 vcruntime140.dll "-fasync-exceptions -DEHA"
one ehx-arm64.exe aarch64 arm64 vcruntime140.dll
