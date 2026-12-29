$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$python = 'C:\esp\v6.1.1\tools\python\v6.1.1\venv\Scripts\python.exe'
$cmake = 'C:\esp\v6.1.1\tools\cmake\4.0.3\bin\cmake.exe'
$ninja = 'C:\esp\v6.1.1\tools\ninja\1.12.1\ninja.exe'
foreach ($tool in @($python,$cmake,$ninja)) {
    if (-not (Test-Path -LiteralPath $tool)) { throw "Missing local tool: $tool" }
}
$tcc = Join-Path $root 'tools/tcc/tccbox/tcc_dist/tcc.exe'
if (-not (Test-Path -LiteralPath $tcc)) {
    & $python -m pip install --disable-pip-version-check --timeout 90 --target (Join-Path $root 'tools/tcc') 'tccbox==2025.10.27'
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
$build = Join-Path $root 'build'
& $cmake -S $root -B $build -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" "-DPython3_EXECUTABLE=$python"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cmake --build $build
exit $LASTEXITCODE
