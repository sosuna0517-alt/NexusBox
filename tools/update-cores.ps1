#requires -Version 5.1
<#
.SYNOPSIS
    Download the newest x64 libretro cores into the cores folder.

.DESCRIPTION
    Reads core names from cores\cores.txt (one per line, # starts a comment)
    and downloads <name>_libretro.dll.zip from the libretro buildbot "latest"
    folder into cores\<name>_libretro.dll.

    Run this script BEFORE "cmake --preset ..." configure, so the new DLLs
    are part of the Visual Studio project and the .appx package. The GitHub
    Actions x64 build runs it automatically.

    The script checks that each file is an x64 DLL and skips a DLL that is
    already identical.

.EXAMPLE
    pwsh tools\update-cores.ps1
#>
$ErrorActionPreference = 'Stop'

# Windows PowerShell 5.1 needs TLS 1.2 for the buildbot site.
try {
    [Net.ServicePointManager]::SecurityProtocol =
        [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
} catch { }

$repoRoot = Split-Path -Parent $PSScriptRoot
$coresDir = Join-Path $repoRoot 'cores'
$listFile = Join-Path $coresDir 'cores.txt'
$baseUrl  = 'https://buildbot.libretro.com/nightly/windows/x86_64/latest'

function Test-Pe64 {
    param([string] $Path)
    $stream = [System.IO.File]::OpenRead($Path)
    try {
        $reader = New-Object System.IO.BinaryReader($stream)
        $stream.Position = 0x3C
        $peOffset = $reader.ReadInt32()
        $stream.Position = $peOffset + 4
        return ($reader.ReadUInt16() -eq 0x8664)
    } finally {
        $stream.Dispose()
    }
}

if (-not (Test-Path -LiteralPath $listFile)) {
    Write-Host "::error::Core list not found: $listFile"
    exit 1
}

$names = @(Get-Content -LiteralPath $listFile |
    ForEach-Object { ($_ -replace '#.*$', '').Trim() } |
    Where-Object { $_ })

if ($names.Count -eq 0) {
    Write-Host "No cores listed in $listFile. Nothing to download."
    exit 0
}

if (-not (Test-Path -LiteralPath $coresDir)) {
    New-Item -ItemType Directory -Path $coresDir | Out-Null
}

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('nbcores-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp | Out-Null

$updated = 0
$same = 0
$failed = 0

try {
    foreach ($name in $names) {
        $dllName = "${name}_libretro.dll"
        $outPath = Join-Path $coresDir $dllName
        $work = Join-Path $tmp $name
        New-Item -ItemType Directory -Path $work | Out-Null
        $zip = Join-Path $work "$dllName.zip"
        try {
            Invoke-WebRequest -Uri "$baseUrl/$dllName.zip" -OutFile $zip -UseBasicParsing -UserAgent 'NexusBox-core-updater' | Out-Null
            Expand-Archive -LiteralPath $zip -DestinationPath $work -Force
            $found = Get-ChildItem -LiteralPath $work -Recurse -Filter $dllName -File | Select-Object -First 1
            if (-not $found) { throw "The zip has no $dllName" }
            if (-not (Test-Pe64 $found.FullName)) { throw "$dllName is not an x64 DLL" }

            $newHash = (Get-FileHash -LiteralPath $found.FullName -Algorithm SHA256).Hash
            $oldHash = ''
            if (Test-Path -LiteralPath $outPath) {
                $oldHash = (Get-FileHash -LiteralPath $outPath -Algorithm SHA256).Hash
            }
            if ($oldHash -eq $newHash) {
                Write-Host ("  same    {0}" -f $dllName)
                $same++
            } else {
                Copy-Item -LiteralPath $found.FullName -Destination $outPath -Force
                Write-Host ("  updated {0}  ({1:N0} bytes, sha256 {2})" -f $dllName, $found.Length, $newHash.Substring(0, 12))
                $updated++
            }
        } catch {
            $msg = ($_.Exception.Message -replace '\r?\n', ' ')
            Write-Host ("::error::Core update failed for {0}: {1}" -f $name, $msg)
            $failed++
        }
    }
} finally {
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host ("Cores: {0} updated, {1} up to date, {2} failed." -f $updated, $same, $failed)
if ($failed -gt 0) { exit 1 }
