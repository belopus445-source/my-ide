[CmdletBinding()]
param(
    [string]$ZigPath = '',
    [string]$MakensisPath = ''
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Root 'build\arduino-ide'
$Launcher = Join-Path $BuildDir 'Start-ArduinoIDE.exe'
$Installer = Join-Path $Root 'ArduinoIDE-Portable-Setup.exe'
New-Item -ItemType Directory -Path $BuildDir -Force | Out-Null

if (-not $ZigPath) {
    $candidates = @(
        (Join-Path $Root 'tools\pylibs\ziglang\zig.exe'),
        (Join-Path $Root 'tools\zig-package\package\bin\zig.exe')
    )
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) {
            $ZigPath = $candidate
            break
        }
    }
    if (-not $ZigPath) {
        $command = Get-Command zig -ErrorAction SilentlyContinue
        if ($command) { $ZigPath = $command.Source }
    }
}
if (-not $ZigPath -or -not (Test-Path -LiteralPath $ZigPath)) {
    throw 'Pass -ZigPath to a Windows zig executable, or put zig on PATH.'
}

if (-not $MakensisPath) {
    $candidates = @(
        (Join-Path $Root 'tools\nsis\package\Bin\makensis.exe'),
        (Join-Path $Root 'tools\nsis-windows-package\package\Bin\makensis.exe')
    )
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) {
            $MakensisPath = $candidate
            $env:NSISDIR = Split-Path -Parent (Split-Path -Parent $candidate)
            break
        }
    }
    if (-not $MakensisPath) {
        $command = Get-Command makensis -ErrorAction SilentlyContinue
        if ($command) { $MakensisPath = $command.Source }
    }
}
if (-not $MakensisPath -or -not (Test-Path -LiteralPath $MakensisPath)) {
    throw 'Pass -MakensisPath to makensis.exe, or put makensis on PATH.'
}
if (-not $env:NSISDIR) {
    $packageDir = Split-Path -Parent (Split-Path -Parent $MakensisPath)
    if (Test-Path -LiteralPath (Join-Path $packageDir 'Include')) {
        $env:NSISDIR = $packageDir
    }
}

$ResourceObject = Join-Path $BuildDir 'resources.o'
Push-Location $Root
try {
    & $ZigPath rc /:target X64 /fo $ResourceObject (Join-Path $PSScriptRoot 'resources.rc')
    if ($LASTEXITCODE -ne 0) { throw "Resource build failed with exit code $LASTEXITCODE." }

    & $ZigPath c++ -std=c++17 -target x86_64-windows-gnu -O2 -s `
        (Join-Path $PSScriptRoot 'Start-ArduinoIDE.cpp') $ResourceObject `
        -o $Launcher -lshell32 -luser32
    if ($LASTEXITCODE -ne 0) { throw "Zig launcher build failed with exit code $LASTEXITCODE." }

    & $MakensisPath (Join-Path $PSScriptRoot 'ArduinoIDEPortable.nsi')
    if ($LASTEXITCODE -ne 0) { throw "NSIS installer build failed with exit code $LASTEXITCODE." }
} finally {
    Pop-Location
}
if (-not (Test-Path -LiteralPath $Installer -PathType Leaf)) {
    throw "Installer was not created at $Installer"
}

Write-Output "Launcher: $Launcher"
Write-Output "Installer: $Installer"
Write-Output "SHA-256: $((Get-FileHash -LiteralPath $Installer -Algorithm SHA256).Hash)"
