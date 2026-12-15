$ErrorActionPreference = "Stop"
Push-Location (Join-Path $PSScriptRoot "..")
try {
    $local = Join-Path (Get-Location) ".work/ucrt64/bin"
    $previous = $env:Path
    if (Test-Path $local) { $env:Path = "$local;$previous" }
    python -m unittest discover -s tests
    if ($LASTEXITCODE) { throw "Unit tests failed" }
    python benchmarks/generate.py
    if ($LASTEXITCODE) { throw "Generator benchmark failed" }
    if (Get-Command iverilog -ErrorAction SilentlyContinue) {
        python benchmarks/fixed.py
        if ($LASTEXITCODE) { throw "Fixed latency test failed" }
    } else { Write-Warning "Icarus missing, skipping simulation" }
} finally {
    $env:Path = $previous
    Pop-Location
}
