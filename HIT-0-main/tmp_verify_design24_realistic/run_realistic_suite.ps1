param()

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$suiteRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $suiteRoot "lib\TestHarness.ps1")

$repoRoot = Get-RepoRoot -SuiteRoot $suiteRoot
$exePath = Get-ConsoleExePath -RepoRoot $repoRoot

$seedValidationScript = Join-Path $suiteRoot "run_seed_validation.ps1"
& $seedValidationScript
$seedExitCode = $LASTEXITCODE
$seedReportPath = Join-Path $suiteRoot "seed_validation_report.json"
if ($seedExitCode -ne 0) {
    Write-Host "seed validation failed: report=$seedReportPath"
    exit $seedExitCode
}

$seedReport = Get-Content -Encoding UTF8 $seedReportPath | ConvertFrom-Json

$caseIds = @(
    "auth_admin_login",
    "audit_log_operations",
    "patient_portal_and_auth_negative",
    "registration_consultation_exam",
    "immediate_validation_negative",
    "registration_past_date_rejected",
    "emergency_priority_queue",
    "prescription_dispense_stockin",
    "prescription_price_lock",
    "low_stock_alert",
    "inpatient_admit_discharge",
    "import_records",
    "import_invalid_rows_matrix",
    "modify_delete_records",
    "reports_release",
    "report_full_menu_coverage",
    "patient_history_query",
    "save_load",
    "save_load_integrity_strong"
)

$runRoot = Join-Path $suiteRoot ".run"
Ensure-Directory -Path $runRoot

$results = foreach ($caseId in $caseIds) {
    Invoke-RealisticCase `
        -RepoRoot $repoRoot `
        -SuiteRoot $suiteRoot `
        -ExePath $exePath `
        -CaseId $caseId
}

$summary = [pscustomobject]@{
    total = @($results).Count
    pass = @(($results | Where-Object { $_.status -eq "PASS" })).Count
    fail = @(($results | Where-Object { $_.status -eq "FAIL" })).Count
    seed_validation = [pscustomobject]@{
        status = $seedReport.status
        report = (Get-RelativeSuitePath -SuiteRoot $suiteRoot -Path $seedReportPath)
    }
    cases = @($results | ForEach-Object {
        [pscustomobject]@{
            id = $_.id
            status = $_.status
            assertion_count = $_.assertion_count
            failure_reason = $_.failure_reason
            output = $_.output
            stderr = $_.stderr
        }
    })
}

$summaryPath = Join-Path $suiteRoot "summary.json"
$summary | ConvertTo-Json -Depth 8 | Set-Content -Path $summaryPath -Encoding UTF8
Write-Host "realistic suite complete: PASS=$($summary.pass) FAIL=$($summary.fail) summary=$summaryPath"

if ($summary.fail -gt 0) {
    exit 1
}
exit 0
