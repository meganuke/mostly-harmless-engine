param(
    [Parameter(Mandatory = $true)]
    [string] $Path,
    [Parameter(Mandatory = $true)]
    [string] $Librarian
)

# A short extract of Dawn's archive makes link.exe report LNK1127
# (library is corrupt). Re-extract that one file from the tarball.
# Do not rebuild the archive with lib.exe: that breaks COMDAT symbols.

$ErrorActionPreference = "Stop"

function Test-DawnLib([string] $Lib, [string] $LibExe) {
    $log = Join-Path ([System.IO.Path]::GetTempPath()) ("dawn-lib-list-" + [guid]::NewGuid().ToString("n") + ".txt")
    try {
        & $LibExe /NOLOGO /LIST $Lib > $log 2>&1
        return $LASTEXITCODE -eq 0
    }
    finally {
        Remove-Item -Force $log -ErrorAction SilentlyContinue
    }
}

if (Test-DawnLib $Path $Librarian) {
    exit 0
}

$srcDir = Split-Path (Split-Path $Path -Parent) -Parent
$subbuild = Join-Path (Split-Path $srcDir -Parent) "dawn_release-subbuild"
$tar = Get-ChildItem -Path (Join-Path $subbuild "dawn_release-populate-prefix\src") -Filter "*.tar.gz" -ErrorAction SilentlyContinue |
    Select-Object -First 1
if ($null -eq $tar) {
    throw "webgpu_dawn.lib is corrupt and the Dawn tarball is missing"
}

$temp = Join-Path ([System.IO.Path]::GetTempPath()) ("dawn-reextract-" + [guid]::NewGuid().ToString("n"))
New-Item -ItemType Directory -Path $temp | Out-Null
try {
    & tar -xzf $tar.FullName -C $temp
    if ($LASTEXITCODE -ne 0) {
        throw "Could not extract the Dawn tarball"
    }
    $fresh = Get-ChildItem -Path $temp -Recurse -Filter "webgpu_dawn.lib" | Select-Object -First 1
    if ($null -eq $fresh) {
        throw "The Dawn tarball has no webgpu_dawn.lib"
    }
    Copy-Item -Force $fresh.FullName $Path
}
finally {
    Remove-Item -Recurse -Force $temp
}

if (-not (Test-DawnLib $Path $Librarian)) {
    exit 1
}
