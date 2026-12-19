[CmdletBinding()]
param(
    [Alias('HostOnlyTests')][switch]$HostOnly,
    [switch]$Test
)
$ErrorActionPreference = 'Stop'
$bash = $env:MSYS_BASH
if (-not $bash) {
    $bash = @(
        (Join-Path $PSScriptRoot '..\ps5-veyra-study\tools\msys64\usr\bin\bash.exe')
        (Join-Path $PSScriptRoot '..\..\ps5-veyra-study\tools\msys64\usr\bin\bash.exe')
        'C:\msys64\usr\bin\bash.exe'
    ) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
}
if (-not $bash -or -not (Test-Path -LiteralPath $bash -PathType Leaf)) {
    throw 'Set MSYS_BASH to MSYS2 usr\bin\bash.exe.'
}

# Host tests run on every build. -Test is accepted for consistency with the other payloads.
$mode = if ($HostOnly) { '--host-only' } elseif ($Test) { '--test' } else { '--build' }
& $bash --noprofile --norc -c 'export PATH=/usr/bin:$PATH; cd "$(cygpath -u "$1")" && exec bash ./build.sh "$2"' ufo-build $PSScriptRoot $mode
if ($LASTEXITCODE -ne 0) { throw "UFO Air Support build failed with exit code $LASTEXITCODE" }
