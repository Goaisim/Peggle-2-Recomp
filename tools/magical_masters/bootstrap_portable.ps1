<#
.SYNOPSIS
  Bootstraps isolated portable Python 3.13 (with tkinter + pip packages),
  static ffmpeg, and vgmstream-cli into $PortableDir without touching system installs.
#>
[CmdletBinding()]
param(
    [string]$PortableDir = "",
    [string]$ScriptDir = $PSScriptRoot,
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($ScriptDir)) {
    $ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
}
if ([string]::IsNullOrWhiteSpace($PortableDir)) {
    if (-not [string]::IsNullOrWhiteSpace($env:RECOMPLAUNCHER_DATA)) {
        $PortableDir = Join-Path $env:RECOMPLAUNCHER_DATA "tools_portable"
    } else {
        $PortableDir = Join-Path $ScriptDir ".portable"
    }
}
$PortableDir = [System.IO.Path]::GetFullPath($PortableDir)

$PinnedPyTag = "20261215"
$PinnedPyFile = "cpython-3.13.18+20261215-x86_64-pc-windows-msvc-install_only_stripped.tar.gz"
$PinnedPyUrl = "https://github.com/astral-sh/python-build-standalone/releases/download/$PinnedPyTag/cpython-3.13.18%2B$PinnedPyTag-x86_64-pc-windows-msvc-install_only_stripped.tar.gz"
$FfmpegUrl = "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip"
$VgmstreamFallbackUrl = "https://github.com/vgmstream/vgmstream-releases/releases/download/nightly/vgmstream-win64.zip"

function Invoke-Native([string]$Exe, [string[]]$ArgList, [switch]$SuppressStderr) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($SuppressStderr) {
            & $Exe @ArgList *>&1 | Out-Null
        } else {
            & $Exe @ArgList 2>&1 | Out-Host
        }
        return [int]$LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prev
    }
}

function Get-UrlText([string]$Url) {
    $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
    if ($curl) {
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try {
            $out = & $curl.Source -fsSL --retry 3 --retry-delay 2 -A "Peggle2Recomp/1.0" $Url 2>$null
            if ($LASTEXITCODE -eq 0 -and $out) {
                return ($out -join "`n")
            }
        } finally {
            $ErrorActionPreference = $prev
        }
    }
    return (Invoke-WebRequest -UseBasicParsing -Headers @{ "User-Agent" = "Peggle2Recomp/1.0" } -Uri $Url -TimeoutSec 20).Content
}

function Invoke-FileDownload([string]$Url, [string]$OutFile) {
    $parent = Split-Path -Parent $OutFile
    New-Item -ItemType Directory -Force -Path $parent | Out-Null
    $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
    if ($curl) {
        $rc = Invoke-Native $curl.Source @("-fsSL", "--retry", "3", "--retry-delay", "2", "-A", "Peggle2Recomp/1.0", "-o", $OutFile, $Url)
        if ($rc -eq 0 -and (Test-Path $OutFile) -and (Get-Item $OutFile).Length -gt 0) {
            return
        }
    }
    Invoke-WebRequest -UseBasicParsing -Headers @{ "User-Agent" = "Peggle2Recomp/1.0" } -Uri $Url -OutFile $OutFile
}

function Expand-ArchiveFast([string]$ArchivePath, [string]$DestDir) {
    New-Item -ItemType Directory -Force -Path $DestDir | Out-Null
    $tar = Get-Command tar.exe -ErrorAction SilentlyContinue
    if ($tar) {
        $rc = Invoke-Native $tar.Source @("-xf", $ArchivePath, "-C", $DestDir)
        if ($rc -eq 0) { return }
    }
    if ($ArchivePath -like "*.zip") {
        Expand-Archive -Path $ArchivePath -DestinationPath $DestDir -Force
        return
    }
    throw "Failed to extract $ArchivePath"
}

function Resolve-PythonArchiveUrl {
    try {
        $latestJson = Get-UrlText "https://raw.githubusercontent.com/astral-sh/python-build-standalone/latest-release/latest-release.json" | ConvertFrom-Json
        $tag = [string]$latestJson.tag
        $prefix = [string]$latestJson.asset_url_prefix
        if ($tag) {
            try {
                $rel = Get-UrlText "https://api.github.com/repos/astral-sh/python-build-standalone/releases/tags/$tag" | ConvertFrom-Json
                $asset = $rel.assets |
                    Where-Object { $_.name -match '^cpython-3\.13\.\d+\+.*-x86_64-pc-windows-msvc-install_only_stripped\.tar\.gz$' } |
                    Select-Object -First 1
                if ($asset -and $asset.browser_download_url) {
                    return [string]$asset.browser_download_url
                }
            } catch {
                # Rate-limited GitHub API fallback: scrape release asset listing HTML
                try {
                    $html = Get-UrlText "https://github.com/astral-sh/python-build-standalone/releases/expanded_assets/$tag"
                    if ($html -match '(cpython-3\.13\.\d+\+[^"''\s/]+-x86_64-pc-windows-msvc-install_only_stripped\.tar\.gz)') {
                        $encoded = $Matches[1].Replace("+", "%2B")
                        if (-not $prefix) {
                            $prefix = "https://github.com/astral-sh/python-build-standalone/releases/download/$tag"
                        }
                        return "$prefix/$encoded"
                    }
                } catch {}
            }
        }
    } catch {}
    return $PinnedPyUrl
}

function Resolve-VgmstreamUrl {
    try {
        $rel = Get-UrlText "https://api.github.com/repos/vgmstream/vgmstream-releases/releases/tags/nightly" | ConvertFrom-Json
        $asset = $rel.assets | Where-Object { $_.name -eq "vgmstream-win64.zip" } | Select-Object -First 1
        if ($asset -and $asset.browser_download_url) {
            return [string]$asset.browser_download_url
        }
    } catch {}
    return $VgmstreamFallbackUrl
}

$PyDir = Join-Path $PortableDir "python"
$PyExe = Join-Path $PyDir "python.exe"
$FfDir = Join-Path $PortableDir "ffmpeg"
$FfExe = Join-Path $FfDir "ffmpeg.exe"
$VgmDir = Join-Path $PortableDir "vgmstream"
$VgmExe = Join-Path $VgmDir "vgmstream-cli.exe"
$TmpDir = Join-Path $PortableDir "_tmp"

$PyUrl = Resolve-PythonArchiveUrl
$VgmUrl = Resolve-VgmstreamUrl

if ($DryRun) {
    Write-Host "PORTABLE_DIR=$PortableDir"
    Write-Host "PYTHON_EXE=$PyExe"
    Write-Host "PYTHON_URL=$PyUrl"
    Write-Host "FFMPEG_EXE=$FfExe"
    Write-Host "FFMPEG_URL=$FfmpegUrl"
    Write-Host "VGMSTREAM_EXE=$VgmExe"
    Write-Host "VGMSTREAM_URL=$VgmUrl"
    exit 0
}

try {
    New-Item -ItemType Directory -Force -Path $PortableDir | Out-Null

    # 1. Portable Python (Astral python-build-standalone with tkinter + pip)
    $needPyExtract = -not (Test-Path $PyExe)
    if ($needPyExtract) {
        Write-Host "[Portable] Downloading standalone Python 3.13 (tkinter + pip)..."
        $pyArc = Join-Path $TmpDir "python-standalone.tar.gz"
        $pyStage = Join-Path $TmpDir "py_stage"
        if (Test-Path $pyStage) { Remove-Item $pyStage -Recurse -Force }
        Invoke-FileDownload $PyUrl $pyArc
        Write-Host "[Portable] Extracting standalone Python..."
        Expand-ArchiveFast $pyArc $pyStage
        $extractedRoot = Join-Path $pyStage "python"
        if (-not (Test-Path (Join-Path $extractedRoot "python.exe"))) {
            $foundPy = Get-ChildItem $pyStage -Filter "python.exe" -Recurse | Select-Object -First 1
            if (-not $foundPy) { throw "Extracted standalone archive did not contain python.exe" }
            $extractedRoot = $foundPy.DirectoryName
        }
        if (Test-Path $PyDir) { Remove-Item $PyDir -Recurse -Force }
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $PyDir) | Out-Null
        Move-Item -Path $extractedRoot -Destination $PyDir
        Remove-Item $pyArc -Force -ErrorAction SilentlyContinue
        if (Test-Path $pyStage) { Remove-Item $pyStage -Recurse -Force -ErrorAction SilentlyContinue }
    }

    $rc = Invoke-Native $PyExe @("-c", "import tkinter, PIL, numpy, lz4.block, xxhash, cryptography") -SuppressStderr
    if ($rc -ne 0) {
        Write-Host "[Portable] Installing Python packages (Pillow, numpy, lz4, xxhash, cryptography)..."
        $rcPip = Invoke-Native $PyExe @("-m", "pip", "install", "--upgrade", "--no-warn-script-location", "Pillow", "numpy", "lz4", "xxhash", "cryptography")
        if ($rcPip -ne 0) {
            throw "Portable Python pip install failed with exit code $rcPip"
        }
        $rcVerify = Invoke-Native $PyExe @("-c", "import tkinter, PIL, numpy, lz4.block, xxhash, cryptography")
        if ($rcVerify -ne 0) {
            throw "Portable Python package verification failed"
        }
    }

    # 2. Portable FFmpeg static binary
    if (-not (Test-Path $FfExe)) {
        Write-Host "[Portable] Downloading static ffmpeg..."
        $ffArc = Join-Path $TmpDir "ffmpeg-win64.zip"
        $ffStage = Join-Path $TmpDir "ff_stage"
        if (Test-Path $ffStage) { Remove-Item $ffStage -Recurse -Force }
        Invoke-FileDownload $FfmpegUrl $ffArc
        Write-Host "[Portable] Extracting ffmpeg.exe..."
        Expand-ArchiveFast $ffArc $ffStage
        $foundFf = Get-ChildItem $ffStage -Filter "ffmpeg.exe" -Recurse | Select-Object -First 1
        if (-not $foundFf) { throw "ffmpeg.exe not found inside downloaded archive" }
        New-Item -ItemType Directory -Force -Path $FfDir | Out-Null
        Copy-Item $foundFf.FullName -Destination $FfExe -Force
        Remove-Item $ffArc -Force -ErrorAction SilentlyContinue
        Remove-Item $ffStage -Recurse -Force -ErrorAction SilentlyContinue
    }

    # 3. Portable vgmstream-cli (+ companion DLLs)
    if (-not (Test-Path $VgmExe)) {
        Write-Host "[Portable] Downloading vgmstream-cli..."
        $vgmArc = Join-Path $TmpDir "vgmstream-win64.zip"
        $vgmStage = Join-Path $TmpDir "vgm_stage"
        if (Test-Path $vgmStage) { Remove-Item $vgmStage -Recurse -Force }
        Invoke-FileDownload $VgmUrl $vgmArc
        Write-Host "[Portable] Extracting vgmstream-cli.exe and companion DLLs..."
        Expand-ArchiveFast $vgmArc $vgmStage
        $foundVgm = Get-ChildItem $vgmStage -Filter "vgmstream-cli.exe" -Recurse | Select-Object -First 1
        if (-not $foundVgm) { throw "vgmstream-cli.exe not found inside downloaded archive" }
        New-Item -ItemType Directory -Force -Path $VgmDir | Out-Null
        Get-ChildItem $foundVgm.DirectoryName -File | Copy-Item -Destination $VgmDir -Force
        Remove-Item $vgmArc -Force -ErrorAction SilentlyContinue
        Remove-Item $vgmStage -Recurse -Force -ErrorAction SilentlyContinue
    }
} finally {
    if (Test-Path $TmpDir) {
        Remove-Item $TmpDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Write-Host "PORTABLE_DIR=$PortableDir"
Write-Host "PYTHON_EXE=$PyExe"
Write-Host "FFMPEG_EXE=$FfExe"
Write-Host "VGMSTREAM_EXE=$VgmExe"
exit 0
