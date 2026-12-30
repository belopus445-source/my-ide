[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$InstallDir,
    [Parameter(Mandatory = $true)][string]$ArchivePath,
    [Parameter(Mandatory = $true)][string]$LauncherPath,
    [Parameter(Mandatory = $true)][string]$SupportDirectory,
    [string]$ExpectedSha256 = 'c52f6bb6ae8ca511875d28b76d552c835a2f8c4dc0ef823614e0a107021a0544'
)

$ErrorActionPreference = 'Stop'
$ExpectedSha256 = $ExpectedSha256.ToLowerInvariant()
$MarkerName = '.arduino-ide-portable-install'
$ManifestName = '.arduino-ide-program-files.txt'

function Normalize-Path([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    return $full.TrimEnd([char[]]@('\', '/'))
}

function Test-PathWithin([string]$Path, [string]$Parent) {
    $pathFull = Normalize-Path $Path
    $parentFull = Normalize-Path $Parent
    $parentPrefix = $parentFull.TrimEnd('\') + '\'
    $result = $pathFull -ieq $parentFull -or $pathFull.IndexOf($parentPrefix, [StringComparison]::OrdinalIgnoreCase) -eq 0
    return $result
}

function Assert-SafeDirectory([string]$Path) {
    $normalized = Normalize-Path $Path
    $root = [IO.Path]::GetPathRoot($normalized)
    if ([string]::IsNullOrEmpty($root) -or $normalized -eq $root.TrimEnd([char[]]@('\', '/'))) {
        throw 'Нельзя использовать корень диска как каталог установки Arduino IDE.'
    }

    # Do not allow a new folder below Windows, Program Files or ProgramData.
    # The per-user profile itself is allowed only as an exact-match rejection:
    # the default %LOCALAPPDATA%\Programs child must remain usable.
    $forbiddenRoots = @(
        $env:Windir,
        $env:SystemRoot,
        $env:ProgramFiles,
        ${env:ProgramFiles(x86)},
        $env:ProgramData,
        $env:ProgramW6432
    )
    foreach ($item in $forbiddenRoots) {
        if (-not [string]::IsNullOrWhiteSpace($item) -and (Test-PathWithin $normalized $item)) {
            throw 'Выбран системный каталог. Выберите отдельную папку для Arduino IDE.'
        }
    }
    $forbiddenExact = @($env:USERPROFILE, $env:APPDATA, $env:LOCALAPPDATA)
    foreach ($item in $forbiddenExact) {
        if (-not [string]::IsNullOrWhiteSpace($item) -and $normalized -ieq (Normalize-Path $item)) {
            throw 'Выбран профильный каталог. Выберите отдельную папку для Arduino IDE.'
        }
    }

    $item = Get-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
    $cursor = $item
    while ($null -ne $cursor) {
        if (($cursor.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw 'Каталог установки или его родитель является junction/symlink. Выберите обычный каталог.'
        }
        $cursor = $cursor.Parent
    }
    return $normalized
}

function Assert-InsideRoot([string]$Root, [string]$Path) {
    $rootPrefix = $Root.TrimEnd('\') + '\'
    $full = [IO.Path]::GetFullPath($Path)
    if ($full -ine $Root -and $full.IndexOf($rootPrefix, [StringComparison]::OrdinalIgnoreCase) -ne 0) {
        throw "Путь выходит за пределы каталога установки: $Path"
    }
}

function Remove-TreeQuietly([string]$Path) {
    if (Test-Path -LiteralPath $Path) {
        Remove-Item -LiteralPath $Path -Recurse -Force -ErrorAction SilentlyContinue
    }
}

function Get-InitialDirectiveEnd([string]$Text) {
    $position = 0
    if ($Text.Length -gt 0 -and $Text[0] -eq [char]0xFEFF) { $position = 1 }
    if ($Text.StartsWith('#!')) {
        $newline = $Text.IndexOf("`n")
        $position = if ($newline -lt 0) { $Text.Length } else { $newline + 1 }
    }
    while ($true) {
        while ($position -lt $Text.Length -and [char]::IsWhiteSpace($Text[$position])) { $position++ }
        if ($position + 2 -le $Text.Length -and $Text.Substring($position, 2) -eq '//') {
            $newline = $Text.IndexOf("`n", $position)
            $position = if ($newline -lt 0) { $Text.Length } else { $newline + 1 }
            continue
        }
        if ($position + 2 -le $Text.Length -and $Text.Substring($position, 2) -eq '/*') {
            $end = $Text.IndexOf('*/', $position + 2)
            if ($end -lt 0) { return $position }
            $position = $end + 2
            continue
        }
        break
    }
    $remaining = $Text.Substring($position)
    foreach ($directive in @("'use strict';", '"use strict";', "'use strict'", '"use strict"')) {
        if ($remaining.StartsWith($directive, [StringComparison]::Ordinal)) {
            return $position + $directive.Length
        }
    }
    return $position
}

function Inject-PortableBootstrap([IO.FileInfo]$Entry, [string]$BootstrapPath) {
    $text = [IO.File]::ReadAllText($Entry.FullName)
    if ($text.Contains('Arduino IDE portable bootstrap')) { return }
    $entryDirectory = $Entry.DirectoryName.TrimEnd([char[]]@('\', '/')) + [IO.Path]::DirectorySeparatorChar
    $relative = [Uri]::UnescapeDataString(
        ([Uri]::new($entryDirectory)).MakeRelativeUri([Uri]::new($BootstrapPath)).ToString()
    )
    $relative = $relative.Replace('\', '/')
    if (-not $relative.StartsWith('.')) { $relative = "./$relative" }
    $jsonPath = $relative | ConvertTo-Json -Compress
    $position = Get-InitialDirectiveEnd $text
    $injection = "// Arduino IDE portable bootstrap`nrequire($jsonPath);`n"
    $updated = $text.Substring(0, $position) + $injection + $text.Substring($position)
    [IO.File]::WriteAllText($Entry.FullName, $updated, [Text.UTF8Encoding]::new($false))
}

$Root = Assert-SafeDirectory $InstallDir
if (-not (Test-Path -LiteralPath $Root -PathType Container)) {
    New-Item -ItemType Directory -Path $Root -Force | Out-Null
}
$Root = Assert-SafeDirectory $Root
$Archive = Normalize-Path $ArchivePath
$Launcher = Normalize-Path $LauncherPath
$Support = Normalize-Path $SupportDirectory

if (-not (Test-Path -LiteralPath $Archive -PathType Leaf)) {
    throw "ZIP-архив не найден: $Archive"
}
if (-not (Test-Path -LiteralPath $Launcher -PathType Leaf)) {
    throw "Launcher не найден: $Launcher"
}

$archiveInsideRoot = $false
try {
    Assert-InsideRoot $Root $Archive
    $archiveInsideRoot = $true
} catch {
    # An archive outside the installation folder is supported for manual use.
    # The NSIS installer always places it inside the selected folder.
    $archiveInsideRoot = $false
}

# A fresh installation is deliberately transactional. The only permitted
# pre-existing entry is the downloaded archive (or an archive supplied outside
# the folder). Never overwrite an existing Arduino IDE or an unrelated folder.
$existing = @(Get-ChildItem -LiteralPath $Root -Force)
foreach ($entry in $existing) {
    if ($archiveInsideRoot -and $entry.FullName -ieq $Archive) { continue }
    if ($entry.Name -ieq $MarkerName -or $entry.Name -ieq 'Arduino IDE.exe') {
        throw 'Arduino IDE уже установлена в этот каталог. Сначала удалите её или выберите другую папку.'
    }
    throw "Выбранный каталог не пуст: $($entry.FullName). Выберите новый пустой каталог."
}

$actualHash = (Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actualHash -ne $ExpectedSha256) {
    throw "SHA-256 официального ZIP не совпадает. Ожидался $ExpectedSha256, получен $actualHash."
}

$Staging = Join-Path $Root ('.arduino-ide-staging-' + [Guid]::NewGuid().ToString('N'))
$MovedNames = New-Object 'System.Collections.Generic.List[string]'
$MarkerCreated = $false

try {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($Archive, $Staging)

    $executables = @(
        Get-ChildItem -LiteralPath $Staging -Recurse -Force |
            Where-Object { -not $_.PSIsContainer -and $_.Name -ieq 'Arduino IDE.exe' }
    )
    if ($executables.Count -ne 1) {
        throw "В официальном ZIP должно быть ровно один 'Arduino IDE.exe'; найдено $($executables.Count)."
    }

    $payloadRoot = $executables[0].Directory.FullName
    $topItems = @(Get-ChildItem -LiteralPath $Staging -Force)
    if ($payloadRoot -ine $Staging) {
        # Official archives may either contain files at the root or one wrapping
        # directory. Do not silently discard sibling files in an unknown layout.
        if ($topItems.Count -ne 1 -or -not $topItems[0].PSIsContainer -or $topItems[0].FullName -ine $payloadRoot) {
            throw 'Неизвестная структура официального ZIP: файлы Arduino IDE распределены по нескольким каталогам.'
        }
        $payloadRoot = $topItems[0].FullName
    }

    $payloadItems = @(Get-ChildItem -LiteralPath $payloadRoot -Force)
    if ($payloadItems.Count -eq 0) { throw 'Архив Arduino IDE пуст.' }
    $programNames = @($payloadItems | ForEach-Object { $_.Name })
    foreach ($name in $programNames) {
        if ($name -ieq 'data' -or $name -ieq 'Sketchbook' -or $name -ieq $MarkerName -or $name -ieq $ManifestName) {
            throw "Official archive contains a reserved installation entry: $name"
        }
    }

    # Move the complete payload, not just the executable: Electron needs its
    # resources, CLI, language server and native libraries as siblings.
    foreach ($item in $payloadItems) {
        $destination = Join-Path $Root $item.Name
        if (Test-Path -LiteralPath $destination) {
            throw "Целевой путь уже существует: $destination"
        }
        Move-Item -LiteralPath $item.FullName -Destination $destination
        $MovedNames.Add($item.Name)
    }

    $launcherDestination = Join-Path $Root 'Start-ArduinoIDE.exe'
    if (Test-Path -LiteralPath $launcherDestination) {
        throw "Целевой файл уже существует: $launcherDestination"
    }
    $MovedNames.Add('Start-ArduinoIDE.exe')
    Copy-Item -LiteralPath $Launcher -Destination $launcherDestination

    # The online installer has no Python dependency. Apply the same small
    # bootstrap patch directly to the official JavaScript entry points.
    $bootstrapSource = Join-Path $Support 'portable-bootstrap.js'
    if (-not (Test-Path -LiteralPath $bootstrapSource -PathType Leaf)) {
        throw "Portable bootstrap is missing from the installer support files: $bootstrapSource"
    }
    $bootstrapDestination = Join-Path $Root 'portable-bootstrap.js'
    Copy-Item -LiteralPath $bootstrapSource -Destination $bootstrapDestination
    $MovedNames.Add('portable-bootstrap.js')

    $cliMatches = @(
        Get-ChildItem -LiteralPath $Root -Recurse -File -Filter 'arduino-cli.exe' |
            Where-Object { -not (Test-PathWithin $_.FullName (Join-Path $Root 'data')) }
    )
    if ($cliMatches.Count -ne 1) {
        throw "В официальном ZIP должно быть ровно один arduino-cli.exe; найдено $($cliMatches.Count)."
    }
    $relativeCli = $cliMatches[0].FullName.Substring($Root.Length)
    $relativeCli = $relativeCli.TrimStart([char[]]@('\', '/')).Replace('\', '/')
    $dataDirectory = Join-Path $Root 'data'
    New-Item -ItemType Directory -Path $dataDirectory -Force | Out-Null
    $MovedNames.Add('data')
    [IO.File]::WriteAllText(
        (Join-Path $dataDirectory 'arduino-cli-path.txt'),
        $relativeCli + "`r`n",
        [Text.UTF8Encoding]::new($false)
    )

    $electronEntries = @(
        Get-ChildItem -LiteralPath $Root -Recurse -File -Filter 'arduino-ide-electron-main.js'
    )
    if ($electronEntries.Count -ne 1) {
        throw "Ожидался один official Electron entry point; найдено $($electronEntries.Count)."
    }
    $entries = @($electronEntries)
    $entries += @(
        Get-ChildItem -LiteralPath $Root -Recurse -File -Filter 'electron-main.js' |
            Where-Object {
                $_.Directory.Name -ieq 'backend' -and
                ($_.Directory.Parent.Name -ieq 'src-gen' -or $_.Directory.Parent.Name -ieq 'lib')
            }
    )
    $backendEntries = @(
        Get-ChildItem -LiteralPath $Root -Recurse -File |
            Where-Object {
                $_.Name -ieq 'arduino-ide-backend-main.js' -or
                ($_.Name -ieq 'main.js' -and $_.Directory.Name -ieq 'backend' -and
                ($_.Directory.Parent.Name -ieq 'src-gen' -or $_.Directory.Parent.Name -ieq 'lib'))
            }
    )
    if ($backendEntries.Count -eq 0) { throw 'Official Arduino IDE backend entry point was not found.' }
    $entries += $backendEntries
    foreach ($entry in $entries) {
        Inject-PortableBootstrap $entry $bootstrapDestination
    }

    foreach ($name in @('ArduinoIDE-Portable-README.txt', 'ArduinoIDE-LICENSE.txt', 'Uninstall-ArduinoIDE.ps1')) {
        $source = Join-Path $Support $name
        if (Test-Path -LiteralPath $source -PathType Leaf) {
            $destination = Join-Path $Root $name
            if (Test-Path -LiteralPath $destination) {
                throw "Целевой файл уже существует: $destination"
            }
            $MovedNames.Add($name)
            Copy-Item -LiteralPath $source -Destination $destination
        }
    }

    # The manifest contains top-level payload names. It lets the uninstaller
    # remove program files without recursively deleting an arbitrary folder.
    $programNames += 'Start-ArduinoIDE.exe'
    $programNames += 'portable-bootstrap.js'
    $programNames += 'ArduinoIDE-Portable-README.txt'
    $programNames += 'ArduinoIDE-LICENSE.txt'
    $programNames = @($programNames | Sort-Object -Unique)
    $manifestLines = @('# Arduino IDE portable program files; data/ is intentionally excluded.') + $programNames
    $MovedNames.Add($ManifestName)
    [IO.File]::WriteAllLines((Join-Path $Root $ManifestName), $manifestLines, [Text.UTF8Encoding]::new($false))

    $marker = "Arduino IDE 2.3.11 portable`r`nSHA256: $ExpectedSha256`r`n"
    $MarkerCreated = $true
    [IO.File]::WriteAllText((Join-Path $Root $MarkerName), $marker, [Text.UTF8Encoding]::new($false))

    if (-not (Test-Path -LiteralPath (Join-Path $Root 'Arduino IDE.exe') -PathType Leaf)) {
        throw 'После распаковки не найден Arduino IDE.exe.'
    }

    Remove-TreeQuietly $Staging
    if ($archiveInsideRoot) { Remove-TreeQuietly $Archive }
    Write-Output "Arduino IDE 2.3.11 installed in $Root"
} catch {
    # The destination was required to be empty, so every moved name is ours.
    # Roll back partial extraction/copy operations without touching user data.
    foreach ($name in $MovedNames) {
        Remove-TreeQuietly (Join-Path $Root $name)
    }
    if ($MarkerCreated) { Remove-TreeQuietly (Join-Path $Root $MarkerName) }
    Remove-TreeQuietly $Staging
    if ($archiveInsideRoot) { Remove-TreeQuietly $Archive }
    throw
}
