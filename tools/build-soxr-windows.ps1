# Compila libsoxr 0.1.3 (LGPL-2.1+, ver docs/licenses/libsoxr.md) como DLL con MinGW-w64
# y lo deja en build-soxr-windows/install para que engine/CMakeLists.txt lo encuentre.
# Analogo a tools/fetch-ffmpeg-windows.ps1, pero libsoxr no publica binarios de Windows,
# asi que se compila desde el codigo fuente oficial. Necesita cmake, ninja y gcc (MinGW-w64)
# en el PATH, el mismo toolchain de la Etapa 2b (docs/stages/stage-2b.md).
$ErrorActionPreference = "Stop"

$version = "0.1.3"
$sha256 = "b111c15fdc8c029989330ff559184198c161100a59312f5dc19ddeb9b5a15889"
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "build-soxr-windows\install"

if (Test-Path (Join-Path $dest "include\soxr.h")) {
    Write-Host "Ya esta en $dest"
    exit 0
}

$work = Join-Path $env:TEMP "soxr-build"
Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $work | Out-Null
$archive = Join-Path $work "soxr.tar.xz"

Write-Host "Descargando soxr-$version-Source.tar.xz..."
# curl.exe (viene con Windows 10+) y no Invoke-WebRequest: SourceForge redirige por una cadena de
# mirrors que Invoke-WebRequest de PowerShell 5.1 rechaza ("no"), verificado en la VM de la Etapa 3.
curl.exe -fsSL -o $archive "https://downloads.sourceforge.net/project/soxr/soxr-$version-Source.tar.xz"
if ($LASTEXITCODE -ne 0) { throw "no se pudo descargar libsoxr" }
if ((Get-FileHash $archive -Algorithm SHA256).Hash.ToLower() -ne $sha256) {
    throw "El SHA-256 de libsoxr no coincide: descarga corrupta o fuente distinta a la revisada."
}

tar -xf $archive -C $work
if ($LASTEXITCODE -ne 0) { throw "no se pudo extraer libsoxr" }
$src = Join-Path $work "soxr-$version-Source"
$build = Join-Path $work "build"

# CMAKE_POLICY_VERSION_MINIMUM: el CMakeLists de libsoxr es de 2018 y CMake 4 ya no lo acepta sin esto.
cmake -S $src -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON `
    -DBUILD_TESTS=OFF -DBUILD_EXAMPLES=OFF -DWITH_OPENMP=OFF -DWITH_LSR_BINDINGS=OFF `
    "-DCMAKE_POLICY_VERSION_MINIMUM=3.5" "-DCMAKE_INSTALL_PREFIX=$dest"
if ($LASTEXITCODE -ne 0) { throw "cmake configure fallo" }
cmake --build $build
if ($LASTEXITCODE -ne 0) { throw "cmake build fallo" }
cmake --install $build
if ($LASTEXITCODE -ne 0) { throw "cmake install fallo" }

Remove-Item -Recurse -Force $work
Write-Host "libsoxr para Windows listo en $dest"
