# Descarga FFmpeg para Windows (build LGPL, sin codecs GPL) desde BtbN/FFmpeg-Builds
# y lo deja en build-ffmpeg-windows/win64 para que engine/CMakeLists.txt lo encuentre.
# Ver docs/licenses/ffmpeg.md. Analogo a tools/build-ffmpeg-android.sh, pero esto
# descarga binarios ya compilados en vez de compilar desde fuente.
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "build-ffmpeg-windows\win64"
$zipPath = Join-Path $env:TEMP "ffmpeg-win64-lgpl-shared.zip"

if (Test-Path (Join-Path $dest "include\libavformat\avformat.h")) {
    Write-Host "Ya esta en $dest"
    exit 0
}

$asset = (Invoke-RestMethod https://api.github.com/repos/BtbN/FFmpeg-Builds/releases/latest).assets |
    Where-Object name -like "*win64-lgpl-shared*" | Select-Object -First 1
if (-not $asset) {
    throw "No se encontro un asset win64-lgpl-shared en el ultimo release de BtbN/FFmpeg-Builds."
}

Write-Host "Descargando $($asset.name)..."
Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zipPath

New-Item -ItemType Directory -Force -Path $dest | Out-Null
$tmpExtract = Join-Path $env:TEMP "ffmpeg-win64-extract"
Remove-Item -Recurse -Force $tmpExtract -ErrorAction SilentlyContinue
Expand-Archive -Path $zipPath -DestinationPath $tmpExtract

$inner = Get-ChildItem $tmpExtract -Directory | Select-Object -First 1
Copy-Item "$($inner.FullName)\*" $dest -Recurse -Force
Remove-Item -Recurse -Force $tmpExtract
Remove-Item $zipPath

Write-Host "FFmpeg para Windows listo en $dest"
