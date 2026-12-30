[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$InstallDir,
    [switch]$DeleteData = $false
)

$ErrorActionPreference = 'Stop'
$MarkerName = '.arduino-ide-portable-install'
$ManifestName = '.arduino-ide-program-files.txt'

function Normalize-Path([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    return $full.TrimEnd([char[]]@('\', '/'))
}

function Assert-NoReparseAncestors([string]$Path) {
    $cursor = Get-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
    while ($null -ne $cursor) {
        if (($cursor.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw 'Installation path or its parent is a junction/symlink; refusing to uninstall.'
        }
        $cursor = $cursor.Parent
    }
}

function Assert-InsideRoot([string]$Root, [string]$Path) {
    $rootPrefix = $Root.TrimEnd('\') + '\'
    $full = [IO.Path]::GetFullPath($Path)
    if ($full -ine $Root -and $full.IndexOf($rootPrefix, [StringComparison]::OrdinalIgnoreCase) -ne 0) {
        throw "Refusing to remove a path outside the installation folder: $Path"
    }
}

$Root = Normalize-Path $InstallDir
$root = [IO.Path]::GetPathRoot($Root)
if ([string]::IsNullOrEmpty($root) -or $Root -eq $root.TrimEnd([char[]]@('\', '/'))) {
    throw 'Refusing to uninstall from a disk root.'
}
Assert-NoReparseAncestors $Root
if (-not (Test-Path -LiteralPath (Join-Path $Root $MarkerName) -PathType Leaf)) {
    throw 'Installation marker is missing; no files were removed.'
}

$running = @(Get-Process -Name 'Arduino IDE', 'Start-ArduinoIDE', 'arduino-cli', 'arduino-language-server', 'arduino-fwuploader' -ErrorAction SilentlyContinue)
if ($running.Count -ne 0) {
    throw 'Close Arduino IDE and its background processes before uninstalling.'
}

$manifestPath = Join-Path $Root $ManifestName
if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
    throw 'Program-file manifest is missing; no files were removed.'
}
$entries = @(Get-Content -LiteralPath $manifestPath | ForEach-Object { $_.Trim() } | Where-Object { -not [string]::IsNullOrWhiteSpace($_) -and -not $_.StartsWith('#') })

# Validate every entry before removing anything. In particular, a damaged or
# edited manifest must never turn into an arbitrary recursive deletion.
$targets = New-Object 'System.Collections.Generic.List[string]'
foreach ($entry in $entries) {
    if ([IO.Path]::IsPathRooted($entry) -or $entry -eq '.' -or $entry -eq '..' -or $entry.Contains('\') -or $entry.Contains('/')) {
        throw "Unsafe path in installation manifest: $entry"
    }
    if ($entry -ieq 'data' -or $entry.StartsWith('data\') -or $entry.StartsWith('data/')) {
        throw 'The manifest must not contain the user data directory.'
    }
    $target = [IO.Path]::GetFullPath((Join-Path $Root $entry))
    if ($target -ieq $Root) { throw "Unsafe root path in installation manifest: $entry" }
    Assert-InsideRoot $Root $target
    $targets.Add($target)
}

if (-not $DeleteData) {
    $nestedData = Join-Path $Root 'resources\app\data'
    if (Test-Path -LiteralPath $nestedData) {
        $nestedFiles = @(Get-ChildItem -LiteralPath $nestedData -Recurse -File -Force -ErrorAction SilentlyContinue)
        if ($nestedFiles.Count -ne 0) {
            throw 'Nested Theia data was found in resources\\app\\data. Choose full data deletion or preserve this folder manually before uninstalling.'
        }
    }
}

foreach ($target in $targets) {
    if (Test-Path -LiteralPath $target) {
        Assert-NoReparseAncestors $target
        Remove-Item -LiteralPath $target -Recurse -Force
    }
}

if ($DeleteData) {
    $data = Join-Path $Root 'data'
    if (Test-Path -LiteralPath $data) {
        Remove-Item -LiteralPath $data -Recurse -Force
    }
}

Remove-Item -LiteralPath $manifestPath -Force
Remove-Item -LiteralPath (Join-Path $Root $MarkerName) -Force
if ($DeleteData) {
    Write-Output 'Arduino IDE program and data removed.'
} else {
    Write-Output 'Arduino IDE program removed; data preserved.'
}
