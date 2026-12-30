[CmdletBinding()]
param(
    [ValidateSet('Online', 'Offline')]
    [string]$Mode = 'Online',

    # Offline mode deliberately requires a second confirmation because the
    # ESP32 core and its toolchains can occupy several GiB.
    [switch]$ConfirmLargeDownload,

    [string]$ZigPath = '',
    [string]$MakensisPath = '',
    [string]$OutputDirectory = '.'
)

$ErrorActionPreference = 'Stop'
$Root = [IO.Path]::GetFullPath((Split-Path -Parent $MyInvocation.MyCommand.Path))
$BuildDir = Join-Path $Root 'build'
$AppDir = Join-Path $BuildDir 'app'
$ToolsDir = Join-Path $Root 'tools'
$OfflineDir = Join-Path $BuildDir 'offline'
if ([string]::IsNullOrWhiteSpace($OutputDirectory) -or $OutputDirectory -eq '.') {
    $OutputDirectory = $Root
} elseif (-not [IO.Path]::IsPathRooted($OutputDirectory)) {
    $OutputDirectory = Join-Path $Root $OutputDirectory
}
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
$RunningOnWindows = ($env:OS -eq 'Windows_NT')

$CliPackageUrl = 'https://registry.npmjs.org/kidsblock-arduino-cli/-/kidsblock-arduino-cli-1.4.1.tgz'
$CliPackageSha256 = 'c8d5c560c4cdcdbad9a4b082defe38d0f49ddfb8cf7ee8da08e951e5c5af2437'
$CliExeSha256 = '8f73503f7ac280dc1245b085c4e856c9549eb1e88c2904c777bf229692ee4c39'
$ZigPackageUrl = 'https://registry.npmjs.org/@zigc/win32-x64/-/win32-x64-0.17.0.tgz'
$ZigPackageSha256 = 'f9c87d6e5d2185f4be5760d41f154b7d2687065806f3918b335511e9e78dc9c2'
$NsisWindowsUrl = 'https://registry.npmjs.org/@nsis-u/makensis/-/makensis-3.3.0.tgz'
$NsisWindowsSha256 = '2b1d94f52a05e278275e6cda2bbec9cbd943bd2f6621524152924beadfefc519'
$NsisLinuxUrl = 'https://registry.npmjs.org/@ohos-ports/nsis-bin/-/nsis-bin-3.0.4-beta.0.tgz'
$NsisLinuxSha256 = '8d904fcb12f6c928440b684ab793d2275df3fd978fd717e1a8f2237a20713c9b'
$CliSourceUrl = 'https://codeload.github.com/arduino/arduino-cli/tar.gz/refs/tags/v1.4.1'
$CliSourceSha256 = '5a07d1848a5e2e6fbf49aef0ba6794aa865c8b31d74ffed979eb382810725bdd'

if ($Mode -eq 'Offline' -and -not $ConfirmLargeDownload) {
    throw 'Offline mode can download a multi-GiB ESP32 core. Re-run with -ConfirmLargeDownload after reading the size warning in README.md.'
}

[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

function New-Directory([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { New-Item -ItemType Directory -Path $Path -Force | Out-Null }
}

function Get-Sha256([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Download-Verified([string]$Url, [string]$Destination, [string]$ExpectedSha256) {
    New-Directory (Split-Path -Parent $Destination)
    if (Test-Path -LiteralPath $Destination) {
        if ((Get-Sha256 $Destination) -eq $ExpectedSha256.ToLowerInvariant()) { return }
        Remove-Item -LiteralPath $Destination -Force
    }
    $lastError = $null
    for ($attempt = 1; $attempt -le 3; ++$attempt) {
        try {
            Write-Host "Downloading $Url (attempt $attempt)"
            Invoke-WebRequest -Uri $Url -OutFile $Destination -UseBasicParsing
            $actual = Get-Sha256 $Destination
            if ($actual -ne $ExpectedSha256.ToLowerInvariant()) {
                throw "SHA-256 mismatch for $Destination`: expected $ExpectedSha256, got $actual"
            }
            return
        } catch {
            $lastError = $_
            if (Test-Path -LiteralPath $Destination) { Remove-Item -LiteralPath $Destination -Force -ErrorAction SilentlyContinue }
            if ($attempt -lt 3) { Start-Sleep -Seconds ($attempt * 2) }
        }
    }
    throw "Download failed after retries: $Url. $lastError"
}

function Expand-ArchiveVerified([string]$Archive, [string]$Destination, [string]$Marker) {
    if (Test-Path -LiteralPath $Marker) { return }
    if (Test-Path -LiteralPath $Destination) { Remove-Item -LiteralPath $Destination -Recurse -Force }
    New-Directory $Destination
    Write-Host "Extracting $Archive"
    & tar -xzf $Archive -C $Destination
    if ($LASTEXITCODE -ne 0) { throw "tar failed with exit code $LASTEXITCODE" }
    New-Directory (Split-Path -Parent $Marker)
    [IO.File]::WriteAllText($Marker, 'complete', [Text.UTF8Encoding]::new($false))
}

function Ensure-Cli {
    New-Directory $AppDir
    $archive = Join-Path $ToolsDir 'kidsblock-arduino-cli-1.4.1.tgz'
    $extract = Join-Path $ToolsDir 'cli-package'
    Download-Verified $CliPackageUrl $archive $CliPackageSha256
    Expand-ArchiveVerified $archive $extract (Join-Path $extract '.complete')
    $source = Join-Path $extract 'package/bin/win32-x64/arduino-cli.exe'
    if (-not (Test-Path -LiteralPath $source)) { throw "Arduino CLI executable not found in $extract" }
    if ((Get-Sha256 $source) -ne $CliExeSha256) { throw 'Arduino CLI exe SHA-256 mismatch after extraction.' }
    Copy-Item -LiteralPath $source -Destination (Join-Path $AppDir 'arduino-cli.exe') -Force
    $sourceArchive = Join-Path $Root 'licenses/source/arduino-cli-v1.4.1.tar.gz'
    Download-Verified $CliSourceUrl $sourceArchive $CliSourceSha256
}

function Ensure-Zig {
    if ($ZigPath) { return $ZigPath }
    $command = Get-Command zig -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    $archive = Join-Path $ToolsDir 'zig-win32-x64-0.17.0.tgz'
    $extract = Join-Path $ToolsDir 'zig-package'
    Download-Verified $ZigPackageUrl $archive $ZigPackageSha256
    Expand-ArchiveVerified $archive $extract (Join-Path $extract '.complete')
    $candidate = Join-Path $extract 'package/bin/zig.exe'
    if (-not (Test-Path -LiteralPath $candidate)) { throw "Zig executable not found in $extract" }
    return $candidate
}

function Ensure-Makensis {
    if ($MakensisPath) { return $MakensisPath }
    $command = Get-Command makensis -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    if ($RunningOnWindows) {
        $archive = Join-Path $ToolsDir 'nsis-windows-3.3.0.tgz'
        $extract = Join-Path $ToolsDir 'nsis-windows-package'
        Download-Verified $NsisWindowsUrl $archive $NsisWindowsSha256
        Expand-ArchiveVerified $archive $extract (Join-Path $extract '.complete')
        $env:NSISDIR = Join-Path $extract 'package'
        return (Join-Path $extract 'package/Bin/makensis.exe')
    }
    $linuxArchive = Join-Path $ToolsDir 'nsis-linux-3.0.4.tgz'
    $linuxExtract = Join-Path $ToolsDir 'nsis-linux-package'
    Download-Verified $NsisLinuxUrl $linuxArchive $NsisLinuxSha256
    Expand-ArchiveVerified $linuxArchive $linuxExtract (Join-Path $linuxExtract '.complete')
    $candidate = Join-Path $linuxExtract 'package/linux-x64/makensis'
    if (-not $RunningOnWindows) { & chmod +x $candidate }
    $env:NSISDIR = Join-Path $linuxExtract 'package'
    return $candidate
}

function Yaml-Quote([string]$Value) {
    return "'" + $Value.Replace("'", "''") + "'"
}

function Invoke-CliChecked([string]$Executable, [string]$Config, [string[]]$Arguments) {
    $all = @('--config-file', $Config) + $Arguments
    Write-Host "arduino-cli $($Arguments -join ' ')"
    & $Executable @all
    if ($LASTEXITCODE -ne 0) { throw "arduino-cli failed with exit code $LASTEXITCODE" }
}

function New-LocalBootstrapIndex {
    param(
        [string]$DataDir,
        [string]$Board = 'esp32',
        [switch]$IncludeBuiltin
    )
    $catalog = Get-Content -LiteralPath (Join-Path $Root 'data/bootstrap.json') -Raw | ConvertFrom-Json
    $official = Get-Content -LiteralPath (Join-Path $Root 'data/package_esp32_index.json') -Raw | ConvertFrom-Json
    $coreVersion = [string]$catalog.coreVersion
    $boardProperty = $catalog.boardTools.PSObject.Properties.Item($Board)
    if (-not $boardProperty) { throw "Board $Board is not present in bootstrap.json" }
    $boardTool = $boardProperty.Value
    $compiler = [pscustomobject]@{
        packager = 'esp32'
        name = [string]$boardTool.compiler
        version = [string]$boardTool.compilerVersion
    }
    $commonTools = @($catalog.commonTools | ForEach-Object {
        [pscustomobject]@{ packager = 'esp32'; name = [string]$_.name; version = [string]$_.version }
    })
    $dependencies = @($compiler) + $commonTools
    $esp32Package = @($official.packages | Where-Object { $_.name -eq 'esp32' })[0]
    if (-not $esp32Package) { throw 'The official ESP32 index has no esp32 package' }
    $platform = @($esp32Package.platforms | Where-Object {
        $_.version -eq $coreVersion -and $_.architecture -eq 'esp32'
    })[0]
    if (-not $platform) { throw "The official ESP32 index has no core $coreVersion" }

    $dependencyJson = @()
    $toolJson = @()
    foreach ($dependency in $dependencies) {
        $tool = @($esp32Package.tools | Where-Object {
            $_.name -eq $dependency.name -and $_.version -eq $dependency.version
        })[0]
        if (-not $tool) { throw "Missing tool $($dependency.name)@$($dependency.version)" }
        $dependencyJson += [pscustomobject]@{
            packager = $dependency.packager
            name = $dependency.name
            version = $dependency.version
        }
        $toolJson += $tool
    }
    $platform | Add-Member -NotePropertyName toolsDependencies -NotePropertyValue $dependencyJson -Force
    $platform.PSObject.Properties.Remove('discoveryDependencies')
    $platform.PSObject.Properties.Remove('monitorDependencies')
    $esp32Package | Add-Member -NotePropertyName platforms -NotePropertyValue @($platform) -Force
    $esp32Package | Add-Member -NotePropertyName tools -NotePropertyValue $toolJson -Force
    $packages = @($esp32Package)

    if ($IncludeBuiltin) {
        $builtinPackage = [pscustomobject]@{
            name = 'builtin'
            maintainer = 'Arduino'
            websiteURL = 'https://github.com/arduino'
            email = 'info@arduino.cc'
            platforms = @()
            tools = @($catalog.builtinTools)
        }
        $packages += $builtinPackage
    }
    $index = [pscustomobject]@{ packages = @($packages) }
    $json = $index | ConvertTo-Json -Depth 30
    New-Directory $DataDir
    [IO.File]::WriteAllText((Join-Path $DataDir 'package_index.json'), $json, [Text.UTF8Encoding]::new($false))
    Copy-Item -LiteralPath (Join-Path $Root 'data/library_index.json') -Destination (Join-Path $DataDir 'library_index.json') -Force
}

function Build-OfflinePayload([string]$CliExecutable) {
    Write-Host 'WARNING: Offline mode downloads the pinned ESP32 core, selected Windows toolchain, discovery tools and base libraries. Extracted data can occupy several GiB.'
    New-Directory $OfflineDir
    $data = Join-Path $OfflineDir 'arduino15'
    # Arduino CLI libraries live below data/user, alongside the core and
    # indexes. ESP32 Studio sketches remain in the separate user sketchbook.
    $user = Join-Path $data 'user'
    $downloads = Join-Path $OfflineDir 'staging'
    New-Directory $data; New-Directory $user; New-Directory $downloads
    $config = Join-Path $OfflineDir 'arduino-cli.yaml'
    $yaml = @(
        'board_manager:',
        '  additional_urls: []',
        '  enable_unsafe_install: false',
        'directories:',
        ('  data: ' + (Yaml-Quote $data)),
        ('  downloads: ' + (Yaml-Quote $downloads)),
        ('  user: ' + (Yaml-Quote $user)),
        'library:',
        '  enable_unsafe_install: false',
        'locale: ru'
    ) -join "`n"
    [IO.File]::WriteAllText($config, $yaml, [Text.UTF8Encoding]::new($false))

    # Include builtin tools only for this explicit build operation. After the
    # core/tools are installed, restore the ordinary index so a later CLI
    # invocation cannot silently retry a missing builtin download.
    New-LocalBootstrapIndex -DataDir $data -Board 'esp32' -IncludeBuiltin
    $catalog = Get-Content -LiteralPath (Join-Path $Root 'data/bootstrap.json') -Raw | ConvertFrom-Json
    $coreReference = 'esp32:esp32@' + [string]$catalog.coreVersion
    Invoke-CliChecked $CliExecutable $config @('core', 'install', $coreReference)
    New-LocalBootstrapIndex -DataDir $data -Board 'esp32'

    $libraryIndex = Get-Content -LiteralPath (Join-Path $data 'library_index.json') -Raw | ConvertFrom-Json
    $baseNames = @('ArduinoJson', 'DHT sensor library', 'Adafruit GFX Library',
                   'Adafruit SSD1306', 'PubSubClient', 'FastLED', 'AsyncTCP')
    foreach ($name in $baseNames) {
        $library = @($libraryIndex.libraries | Where-Object { $_.name -eq $name })[0]
        if (-not $library) { throw "Base library $name is missing from the curated index" }
        $specification = $library.name + '@' + $library.version
        Invoke-CliChecked $CliExecutable $config @('lib', 'install', $specification)
    }
}

Write-Host "ESP32 Studio build: Mode=$Mode Root=$Root"
New-Directory $OutputDirectory
New-Directory $ToolsDir
New-Directory $AppDir
if (Test-Path -LiteralPath $BuildDir) { Remove-Item -LiteralPath $BuildDir -Recurse -Force }
New-Directory $AppDir

Ensure-Cli
# Keep a runnable build/app directory as well as the files embedded by NSIS.
# The bootstrap reads these files from <application directory>/data at runtime.
$appData = Join-Path $AppDir 'data'
New-Directory $appData
Copy-Item -Path (Join-Path $Root 'data\*') -Destination $appData -Recurse -Force
$zig = Ensure-Zig
$makensis = Ensure-Makensis

Push-Location $Root
try {
    $resourceObject = Join-Path $BuildDir 'resources.o'
    Write-Host 'Compiling manifest and version resources...'
    & $zig rc /:target X64 /fo $resourceObject src/resources.rc
    if ($LASTEXITCODE -ne 0) { throw "Resource build failed with exit code $LASTEXITCODE" }
    $sources = @('src/main.cpp', 'src/gui.cpp', 'src/arduino.cpp', 'src/bootstrap.cpp', 'src/process.cpp', 'src/sketch.cpp', 'src/json.cpp')
    $arguments = @('c++', '-std=c++17', '-target', 'x86_64-windows-gnu', '-O2', '-s', '-Isrc') + $sources
    $arguments += $resourceObject
    $arguments += @('-o', (Join-Path $AppDir 'ESP32Studio.exe'), '-luser32', '-lgdi32', '-lcomctl32', '-lshell32', '-ladvapi32', '-lwininet', '-lole32')
    Write-Host 'Building ESP32Studio.exe with Zig C++17...'
    & $zig @arguments
    if ($LASTEXITCODE -ne 0) { throw "Zig build failed with exit code $LASTEXITCODE" }
}
finally { Pop-Location }

if ($Mode -eq 'Offline') { Build-OfflinePayload (Join-Path $AppDir 'arduino-cli.exe') }

$installerArguments = @()
if ($Mode -eq 'Offline') { $installerArguments += '-DOFFLINE_PAYLOAD' }
$installerArguments += 'ESP32Studio.nsi'
Push-Location (Join-Path $Root 'installer')
try {
    Write-Host 'Compiling NSIS installer...'
    & $makensis @installerArguments
    if ($LASTEXITCODE -ne 0) { throw "makensis failed with exit code $LASTEXITCODE" }
}
finally { Pop-Location }

New-Directory $OutputDirectory
$installer = Join-Path $OutputDirectory 'ESP32Studio-Setup.exe'
if ($OutputDirectory -ne $Root) {
    # NSIS writes beside the repository root by design; copy to a requested
    # output directory without changing the installer script.
    $rootInstaller = Join-Path $Root 'ESP32Studio-Setup.exe'
    if (Test-Path -LiteralPath $rootInstaller) { Copy-Item -LiteralPath $rootInstaller -Destination $installer -Force }
}
if (-not (Test-Path -LiteralPath $installer)) { throw "Installer was not produced at $installer" }
$hash = Get-Sha256 $installer
$size = (Get-Item -LiteralPath $installer).Length
Write-Host ("Installer: {0}" -f $installer)
Write-Host ("Size: {0} bytes" -f $size)
Write-Host ("SHA-256: {0}" -f $hash)
Write-Host 'Online mode: ESP32 core and libraries are downloaded only by the first-run wizard or explicit library actions.'
