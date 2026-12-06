param([string]$ToolchainBin, [switch]$Test, [string]$OutputDirectory = 'dist')
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    . .\tools\release-version.ps1
    $version = Get-DeskAnchorVersion
    $compiler = 'clang++'
    $resourceCompiler = 'windres'
    if ($ToolchainBin) {
        $compiler = Join-Path $ToolchainBin 'x86_64-w64-mingw32-clang++.exe'
        $resourceCompiler = Join-Path $ToolchainBin 'x86_64-w64-mingw32-windres.exe'
    }
    New-Item -ItemType Directory -Force build,$OutputDirectory | Out-Null
    & $resourceCompiler --codepage=65001 "-DDA_MAJOR=$($version.Major)" "-DDA_MINOR=$($version.Minor)" "-DDA_PATCH=$($version.Build)" -I src src/app.rc -O coff -o build/app.res.o
    if ($LASTEXITCODE) { throw 'Resource compilation failed' }
    $options = @('-std=c++17','-Os','-DNDEBUG','-DUNICODE','-D_UNICODE','-DNOMINMAX','-D_WIN32_WINNT=0x0A00','-static','-s','-municode')
    $options += @("-DDA_MAJOR=$($version.Major)", "-DDA_MINOR=$($version.Minor)", "-DDA_PATCH=$($version.Build)")
    $libs = @('-lole32','-loleaut32','-luuid','-lshell32','-lshlwapi','-lcomctl32','-lgdiplus','-lgdi32','-lcomdlg32','-luxtheme','-ladvapi32','-lwinhttp')
    & $compiler @options -mwindows src/main.cpp build/app.res.o @libs -o (Join-Path $OutputDirectory DeskAnchor.exe)
    if ($LASTEXITCODE) { throw 'Compilation failed' }
    if ($Test) {
        & $compiler @options -DDESKANCHOR_TESTING tests/check.cpp src/main.cpp build/app.res.o @libs -loleacc -o build/check.exe
        if ($LASTEXITCODE) { throw 'Test compilation failed' }
        & ./build/check.exe
        if ($LASTEXITCODE) { throw 'Test failed' }
    }
} finally {
    Pop-Location
}
