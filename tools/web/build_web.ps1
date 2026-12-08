#Requires -Version 5.1
<#
.SYNOPSIS
    Builds the browser (WebGPU / Emscripten) bundle in one command.

.DESCRIPTION
    Runs the whole browser flow: the native host shader tools, the wasm pages, and
    the install that assembles dist/emscripten. That directory is a self-contained
    bundle - pages, their .wasm/.data siblings, and serve.cmd/serve.sh - so it can
    be served and opened with one more command, or copied elsewhere.

    The configure step resolves its native Tint automatically: an explicit
    SHADER_WGSL_CONVERTER or DAWN_ROOT wins, otherwise the pinned Dawn Release
    package from build/_deps is reused (or fetched once), so no environment
    variable is required for the browser build.

.PARAMETER Emsdk
    Activated emsdk root. Defaults to $env:EMSDK, then $env:EMSDK_ROOT.

.PARAMETER Serve
    Start the bundle's server (and open the browser) when the install finishes.

.PARAMETER Port
    Port for -Serve. Defaults to 8098.

.EXAMPLE
    pwsh tools/web/build_web.ps1

.EXAMPLE
    pwsh tools/web/build_web.ps1 -Serve
#>
[CmdletBinding()]
param(
    [string] $Emsdk,
    [switch] $Serve,
    [int] $Port = 8098
)

$ErrorActionPreference = 'Stop'

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$bundle = Join-Path $repo 'dist\emscripten'

function Invoke-CMake {
    param([Parameter(Mandatory)][string[]] $Arguments)

    Write-Host "> cmake $($Arguments -join ' ')" -ForegroundColor Cyan
    & cmake @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "cmake $($Arguments -join ' ') exited with code $LASTEXITCODE."
    }
}

function Assert-Tool {
    param(
        [Parameter(Mandatory)][string] $Name,
        [Parameter(Mandatory)][string] $Hint
    )

    if (-not (Get-Command $Name -ErrorAction SilentlyContinue)) {
        throw "$Name was not found on PATH. $Hint"
    }
}

# --- Toolchain prerequisites ------------------------------------------------
# The Emscripten preset only reads EMSDK / EMSDK_ROOT; emcc itself comes from the
# SDK checkout, not from PATH.
Assert-Tool cmake 'Install CMake 3.21 or newer.'
Assert-Tool ninja 'Install Ninja and put it on PATH; the emscripten preset uses the Ninja generator.'

if (-not $Emsdk) { $Emsdk = $env:EMSDK }
if (-not $Emsdk) { $Emsdk = $env:EMSDK_ROOT }
if (-not $Emsdk) {
    throw 'No emsdk found. Set EMSDK to an activated emsdk root, or pass -Emsdk <path>.'
}
$Emsdk = (Resolve-Path -LiteralPath $Emsdk).Path
$emscriptenPlatform = Join-Path $Emsdk 'upstream\emscripten\cmake\Modules\Platform\Emscripten.cmake'
if (-not (Test-Path -LiteralPath $emscriptenPlatform)) {
    throw "'$Emsdk' is not an activated emsdk: expected $emscriptenPlatform."
}
$env:EMSDK = $Emsdk
$env:EMSDK_ROOT = $Emsdk

$python = Join-Path $repo '.venv\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $python)) {
    throw "The reflection parser needs '$python'. Create it as described in docs/build_instructions/windows_msvc.md."
}

# --- Build ------------------------------------------------------------------
Push-Location $repo
try {
    Write-Host 'Building the native host shader tools...' -ForegroundColor Green
    Invoke-CMake @('--preset', 'host-tools')
    Invoke-CMake @('--build', '--preset', 'host-tools')

    Write-Host 'Configuring the browser build...' -ForegroundColor Green
    Invoke-CMake @('--preset', 'emscripten')

    Write-Host 'Building the browser pages...' -ForegroundColor Green
    Invoke-CMake @('--build', '--preset', 'emscripten')

    Write-Host 'Installing the bundle...' -ForegroundColor Green
    Invoke-CMake @('--install', 'build/emscripten')
}
finally {
    Pop-Location
}

$pages = @(Get-ChildItem -LiteralPath $bundle -Filter '*.html' | Sort-Object Name)
if ($pages.Count -eq 0) {
    throw "The install produced no pages in '$bundle'."
}

Write-Host ''
Write-Host "Browser bundle: $bundle" -ForegroundColor Green
foreach ($page in $pages) {
    Write-Host "  $($page.Name)"
}
Write-Host "Serve it: & '$bundle\serve.cmd'"

if ($Serve) {
    & (Join-Path $bundle 'serve.cmd') '--port' $Port
}
