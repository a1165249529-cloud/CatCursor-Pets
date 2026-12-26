param(
    [string]$Toolchain = $env:LLVM_MINGW,
    [switch]$CrossCheck,
    [switch]$SizeCheck,
    [switch]$ParrotCheck,
    [switch]$RenderCheck
)
$ErrorActionPreference = 'Stop'
$Bin = if ($Toolchain) { Join-Path $Toolchain 'bin' } else { Split-Path (Get-Command clang++.exe -ErrorAction Stop).Source }
$Compiler = Join-Path $Bin 'clang++.exe'
$ResourceCompiler = Join-Path $Bin 'windres.exe'
$Build = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Force -Path $Build | Out-Null
$Common = @('-std=c++20','-O2','-static','-s','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00','-DUNICODE','-D_UNICODE','-DNDEBUG','-Wno-ignored-pragmas')
$Libs = @('-luser32','-lgdi32','-lshell32','-lpsapi','-ladvapi32')
Push-Location (Join-Path $PSScriptRoot 'src')
try {
    & $ResourceCompiler resource.rc -O coff -o ../build/resource.o
    if ($LASTEXITCODE -ne 0) { throw 'Resource build failed' }
    if ($RenderCheck) {
        foreach ($Name in 'clearancecheck','upwardcheck','travelcheck','driftcheck','responsecheck') {
            & $Compiler @Common -mconsole -I. "../tests/$Name.cpp" ../build/resource.o @Libs -o "../build/$Name.exe"
            if ($LASTEXITCODE -ne 0) { throw "$Name build failed" }
            & "../build/$Name.exe"
            if ($LASTEXITCODE -ne 0) { throw "$Name exited with code $LASTEXITCODE" }
        }
        foreach ($Name in 'turncheck_latency','sidestepcheck','gaitcheck', 'shadowcheck', 'wheelcheck', 'reactioncheck', 'settlecheck', 'sleepcheck', 'turncheck', 'yarncheck') {
            & $Compiler @Common -mconsole -I. "../tests/$Name.cpp" -o "../build/$Name.exe"
            if ($LASTEXITCODE -ne 0) { throw "$Name build failed" }
            & "../build/$Name.exe"
            if ($LASTEXITCODE -ne 0) { throw "$Name exited with code $LASTEXITCODE" }
        }
    }
    if ($ParrotCheck) {
        & $Compiler @Common -mconsole -I. ../tests/speciescheck.cpp ../build/resource.o @Libs -o ../build/speciescheck.exe
        if ($LASTEXITCODE -ne 0) { throw 'Species check build failed' }
        & ../build/speciescheck.exe
        if ($LASTEXITCODE -ne 0) { throw "Species check exited with code $LASTEXITCODE" }
        & $Compiler @Common -mconsole -I. ../tests/feedcheck.cpp ../build/resource.o @Libs -o ../build/feedcheck.exe
        if ($LASTEXITCODE -ne 0) { throw 'Feeding test build failed' }
        & ../build/feedcheck.exe
        if ($LASTEXITCODE -ne 0) { throw "Feeding test exited with code $LASTEXITCODE" }
        New-Item -ItemType Directory -Force -Path ../build/parrotcheck | Out-Null
        & $Compiler @Common -mconsole -I. ../tests/parrotcheck.cpp ../build/resource.o @Libs -o ../build/parrotcheck/parrotcheck.exe
        if ($LASTEXITCODE -ne 0) { throw 'Parrot test build failed' }
        & ../build/parrotcheck/parrotcheck.exe
        if ($LASTEXITCODE -ne 0) { throw "Parrot test exited with code $LASTEXITCODE" }
    }
    if ($SizeCheck) {
        New-Item -ItemType Directory -Force -Path ../build/sizecheck | Out-Null
        & $Compiler @Common -mconsole -I. ../tests/sizecheck.cpp ../build/resource.o @Libs -o ../build/sizecheck/sizecheck.exe
        if ($LASTEXITCODE -ne 0) { throw 'Size test build failed' }
        & ../build/sizecheck/sizecheck.exe
        if ($LASTEXITCODE -ne 0) { throw "Size test exited with code $LASTEXITCODE" }
    }
    if ($CrossCheck) {
        & $Compiler @Common -mconsole -I. ../tests/crosscheck.cpp ../build/resource.o @Libs -o ../build/crosscheck.exe
        if ($LASTEXITCODE -ne 0) { throw 'Test build failed' }
        & ../build/crosscheck.exe
        if ($LASTEXITCODE -ne 0) { throw "Cross-screen test exited with code $LASTEXITCODE" }
    } elseif (-not $SizeCheck -and -not $ParrotCheck -and -not $RenderCheck) {
        & $Compiler @Common -mwindows -municode main.cpp ../build/resource.o @Libs -o ../CatCursor.exe
        if ($LASTEXITCODE -ne 0) { throw 'CatCursor build failed' }
    }
} finally {
    Pop-Location
}
