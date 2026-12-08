param(
    [Parameter(Mandatory)][string]$Qt,
    [Parameter(Mandatory)][string]$MinGW,
    [Parameter(Mandatory)][string]$Occt,
    [string]$BuildDirectory,
    [string]$OutputDirectory,
    [int]$Jobs = 4
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if (!$BuildDirectory) { $BuildDirectory = Join-Path $root 'build-release' }
if (!$OutputDirectory) { $OutputDirectory = Join-Path $root 'release-out/artifacts/windows-x86_64' }
$previousPath = $env:PATH
try {
    $env:PATH = "$MinGW/bin;$Qt/bin;$Occt/win64/gcc/bin;$previousPath"
    & cmake -S $root -B $BuildDirectory -G 'MinGW Makefiles' "-DCMAKE_PREFIX_PATH=$Qt" "-DOpenCASCADE_DIR=$Occt/cmake" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
    if ($LASTEXITCODE) { throw 'CMake configuration failed' }
    & cmake --build $BuildDirectory --parallel $Jobs
    if ($LASTEXITCODE) { throw 'CMake build failed' }
    & ctest --test-dir $BuildDirectory --output-on-failure
    if ($LASTEXITCODE) { throw 'Release tests failed' }
    $version = [regex]::Match((Get-Content (Join-Path $root 'CMakeLists.txt') -Raw), 'project\(OpenMCStudio VERSION ([0-9.]+)').Groups[1].Value
    & python (Join-Path $PSScriptRoot 'package.py') --build $BuildDirectory --qt $Qt --mingw $MinGW --occt $Occt --output $OutputDirectory --version $version
    if ($LASTEXITCODE) { throw 'Windows packaging failed' }
} finally {
    $env:PATH = $previousPath
}
