[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Url,
    [Parameter(Mandatory = $true)][string]$ArchivePath,
    [Parameter(Mandatory = $true)][string]$ExpectedSha256
)

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$ExpectedSha256 = $ExpectedSha256.ToLowerInvariant()
$Destination = [IO.Path]::GetFullPath($ArchivePath)
$Parent = Split-Path -Parent $Destination
if (-not (Test-Path -LiteralPath $Parent)) {
    New-Item -ItemType Directory -Path $Parent -Force | Out-Null
}
$Temporary = $Destination + '.downloading'

for ($attempt = 1; $attempt -le 3; ++$attempt) {
    try {
        Remove-Item -LiteralPath $Temporary -Force -ErrorAction SilentlyContinue
        Write-Output "Downloading official Arduino IDE (attempt $attempt of 3)..."
        Invoke-WebRequest -Uri $Url -OutFile $Temporary -UseBasicParsing -TimeoutSec 300
        $actual = (Get-FileHash -LiteralPath $Temporary -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actual -ne $ExpectedSha256) {
            throw "SHA-256 mismatch: expected $ExpectedSha256, got $actual"
        }
        Remove-Item -LiteralPath $Destination -Force -ErrorAction SilentlyContinue
        Move-Item -LiteralPath $Temporary -Destination $Destination
        Write-Output "Official Arduino IDE ZIP downloaded and verified."
        return
    } catch {
        Remove-Item -LiteralPath $Temporary -Force -ErrorAction SilentlyContinue
        if ($attempt -eq 3) { throw }
        Start-Sleep -Seconds ($attempt * 2)
    }
}
