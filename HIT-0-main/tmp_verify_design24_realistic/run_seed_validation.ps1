param()

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$suiteRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = Split-Path -Parent $suiteRoot
$scriptPath = Join-Path $repoRoot "scripts\verify_seed_integrity.ps1"
$reportPath = Join-Path $suiteRoot "seed_validation_report.json"

& $scriptPath -SeedDir (Join-Path $repoRoot "data\seed") -ReportPath $reportPath
if ($null -ne (Get-Variable -Name LASTEXITCODE -ErrorAction SilentlyContinue)) {
    exit $LASTEXITCODE
}
exit 0
