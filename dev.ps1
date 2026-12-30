# Local development helper for Windows (MSYS2 UCRT64).
# Usage: .\dev.ps1 [build|run|test|ide|configure]
param(
    [ValidateSet('build', 'run', 'test', 'ide', 'configure')]
    [string]$Action = 'run'
)

$ErrorActionPreference = 'Stop'
$ucrt = 'C:\msys64\ucrt64'
$build = Join-Path $PSScriptRoot 'build-debug'
$saved = $env:Path, $env:GDAL_DATA, $env:PROJ_LIB

function Invoke-Configure {
    cmake -S $PSScriptRoot -B $build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCCACHE_PROGRAM=ccache -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    if ($LASTEXITCODE) { throw 'Configure failed' }
}

function Invoke-Build {
    if (-not (Test-Path "$build\build.ninja")) { Invoke-Configure }
    cmake --build $build --parallel 16
    if ($LASTEXITCODE) { throw 'Build failed' }
}

try {
    $env:Path = "$ucrt\bin;C:\msys64\usr\bin;$env:Path"
    $env:GDAL_DATA = "$ucrt\share\gdal"   # required by template_t and file_format_t
    $env:PROJ_LIB = "$ucrt\share\proj"

    switch ($Action) {
        'configure' { Invoke-Configure }
        'build' { Invoke-Build }
        'run' { Invoke-Build; Start-Process "$build\src\Mapper.exe" }
        'test' {
            Invoke-Build
            ctest --test-dir $build -j12 --output-on-failure
            if ($LASTEXITCODE) { throw 'Tests failed' }
        }
        'ide' { Start-Process "$ucrt\bin\qtcreator.exe" -ArgumentList "`"$PSScriptRoot\CMakeLists.txt`"" }
    }
}
finally {
    $env:Path, $env:GDAL_DATA, $env:PROJ_LIB = $saved
}
