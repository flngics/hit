Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Get-RepoRoot {
    param([string]$SuiteRoot)

    if ([string]::IsNullOrWhiteSpace($SuiteRoot)) {
        throw "Suite root is required."
    }
    return (Split-Path -Parent $SuiteRoot)
}

function Get-ConsoleExePath {
    param([string]$RepoRoot)

    $candidates = @(
        (Join-Path $RepoRoot "build\hospital_console.exe"),
        (Join-Path $RepoRoot "build-mingw\hospital_console.exe"),
        (Join-Path $RepoRoot "build-runtime-gcc\hospital_console.exe")
    )

    foreach ($exePath in $candidates) {
        if (Test-Path -LiteralPath $exePath) {
            return $exePath
        }
    }

    throw "Executable not found. Tried: $($candidates -join ', ')"
}

function Ensure-Directory {
    param([string]$Path)

    if (!(Test-Path -LiteralPath $Path)) {
        New-Item -ItemType Directory -Path $Path -Force | Out-Null
    }
}

function Reset-Directory {
    param([string]$Path)

    if (Test-Path -LiteralPath $Path) {
        Get-ChildItem -LiteralPath $Path -Recurse -Force -ErrorAction SilentlyContinue | ForEach-Object {
            if (-not $_.PSIsContainer) {
                $_.IsReadOnly = $false
            }
        }
        Remove-Item -LiteralPath $Path -Recurse -Force
    }
    New-Item -ItemType Directory -Path $Path -Force | Out-Null
}

function Copy-DirectorySafe {
    param(
        [string]$Source,
        [string]$Destination
    )

    if (!(Test-Path -LiteralPath $Source)) {
        return
    }

    Ensure-Directory -Path $Destination
    Get-ChildItem -LiteralPath $Source -Force | ForEach-Object {
        $target = Join-Path $Destination $_.Name
        if ($_.PSIsContainer) {
            Copy-DirectorySafe -Source $_.FullName -Destination $target
        } else {
            Copy-Item -LiteralPath $_.FullName -Destination $target -Force
        }
    }
}

function Read-Utf8Text {
    param([string]$Path)

    if (!(Test-Path -LiteralPath $Path)) {
        return ""
    }
    return [System.IO.File]::ReadAllText($Path, [System.Text.Encoding]::UTF8)
}

function Write-Utf8Text {
    param(
        [string]$Path,
        [string]$Text
    )

    $parent = Split-Path -Parent $Path
    if (-not [string]::IsNullOrWhiteSpace($parent)) {
        Ensure-Directory -Path $parent
    }
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($Path, $Text, $utf8NoBom)
}

function Read-TestLines {
    param([string]$Path)

    if (!(Test-Path -LiteralPath $Path)) {
        return @()
    }

    $lines = [System.IO.File]::ReadAllLines($Path, [System.Text.Encoding]::UTF8)
    $filtered = New-Object System.Collections.Generic.List[string]
    foreach ($line in $lines) {
        $trimmed = $line.Trim()
        if ([string]::IsNullOrWhiteSpace($trimmed)) {
            continue
        }
        if ($trimmed.StartsWith("#")) {
            continue
        }
        $filtered.Add($trimmed)
    }
    return @($filtered)
}

function Expand-InputPlaceholders {
    param([string]$Text)

    $today = Get-Date
    $map = @{
        '{{TODAY}}' = $today.ToString('yyyy-MM-dd')
        '{{NOW_DATE}}' = $today.ToString('yyyy-MM-dd')
        '{{TODAY_PLUS_1}}' = $today.AddDays(1).ToString('yyyy-MM-dd')
        '{{TODAY_PLUS_3}}' = $today.AddDays(3).ToString('yyyy-MM-dd')
        '{{TODAY_MINUS_1}}' = $today.AddDays(-1).ToString('yyyy-MM-dd')
    }

    foreach ($key in $map.Keys) {
        $Text = $Text.Replace($key, $map[$key])
    }

    return $Text
}

function Get-CaseInputFiles {
    param([string]$CaseAssetDir)

    $files = @(Get-ChildItem -LiteralPath $CaseAssetDir -File -Filter "input*.txt" | Sort-Object Name)
    if ($null -eq $files) {
        return @()
    }
    return @($files)
}

function Get-StepSuffix {
    param([string]$InputFileName)

    if ($InputFileName -eq "input.txt") {
        return ""
    }

    $match = [regex]::Match($InputFileName, "^input(\.\d+)\.txt$")
    if ($match.Success) {
        return $match.Groups[1].Value
    }

    throw "Unsupported input file name: $InputFileName"
}

function Get-AssertionFilePath {
    param(
        [string]$CaseAssetDir,
        [string]$BaseName,
        [string]$StepSuffix
    )

    if ([string]::IsNullOrWhiteSpace($StepSuffix)) {
        return Join-Path $CaseAssetDir ($BaseName + ".txt")
    }
    return Join-Path $CaseAssetDir ($BaseName + $StepSuffix + ".txt")
}

function Get-RelativeSuitePath {
    param(
        [string]$SuiteRoot,
        [string]$Path
    )

    $base = [System.IO.Path]::GetFullPath($SuiteRoot)
    $target = [System.IO.Path]::GetFullPath($Path)
    if ($target.StartsWith($base, [System.StringComparison]::OrdinalIgnoreCase)) {
        $relative = $target.Substring($base.Length).TrimStart('\')
        return ($relative -replace "\\", "/")
    }
    return $target
}

function Initialize-CaseWorkspace {
    param(
        [string]$RepoRoot,
        [string]$SuiteRoot,
        [string]$CaseId,
        [string]$CaseAssetDir
    )

    $runDir = Join-Path $SuiteRoot (".run\" + $CaseId)
    Reset-Directory -Path $runDir

    $dataDir = Join-Path $runDir "data"
    Ensure-Directory -Path $dataDir

    Copy-Item -LiteralPath (Join-Path $RepoRoot "data\seed") -Destination (Join-Path $dataDir "seed") -Recurse -Force
    Copy-Item -LiteralPath (Join-Path $RepoRoot "data\account_passwords.txt") -Destination (Join-Path $dataDir "account_passwords.txt") -Force

    $caseFilesDir = Join-Path $CaseAssetDir "files"
    if (Test-Path -LiteralPath $caseFilesDir) {
        Copy-DirectorySafe -Source $caseFilesDir -Destination $runDir
    }

    return $runDir
}

function Invoke-ConsoleCase {
    param(
        [string]$ExePath,
        [string]$CaseRunDir,
        [string]$InputFile,
        [string]$OutputFile,
        [string]$StderrFile
    )

    if (!(Test-Path -LiteralPath $InputFile)) {
        throw "Input file not found: $InputFile"
    }

    if (Test-Path -LiteralPath $OutputFile) {
        Remove-Item -LiteralPath $OutputFile -Force
    }
    if (Test-Path -LiteralPath $StderrFile) {
        Remove-Item -LiteralPath $StderrFile -Force
    }

    $expandedInputPath = Join-Path $CaseRunDir (Split-Path -Leaf $InputFile)
    $expandedInputPath = $expandedInputPath + ".expanded.txt"
    $expandedInputText = Expand-InputPlaceholders -Text (Read-Utf8Text -Path $InputFile)
    Write-Utf8Text -Path $expandedInputPath -Text $expandedInputText

    Push-Location $CaseRunDir
    try {
        $cmdLine = "`"$ExePath`" < `"$expandedInputPath`" > `"$OutputFile`" 2> `"$StderrFile`""
        & $env:ComSpec /d /c $cmdLine
        $exitCode = $LASTEXITCODE
    } finally {
        Pop-Location
    }

    return [pscustomobject]@{
        exit_code = $exitCode
        output = $OutputFile
        stderr = $StderrFile
    }
}

function Assert-Contains {
    param(
        [string]$Text,
        [string]$Needle
    )

    if ($Text.Contains($Needle)) {
        return $null
    }
    return "assert_contains: missing [$Needle]"
}

function Assert-NotContains {
    param(
        [string]$Text,
        [string]$Needle
    )

    if (-not $Text.Contains($Needle)) {
        return $null
    }
    return "assert_not_contains: unexpected [$Needle]"
}

function Assert-Regex {
    param(
        [string]$Text,
        [string]$Pattern
    )

    if ($Text -match $Pattern) {
        return $null
    }
    return "assert_regex: pattern not matched [$Pattern]"
}

function Assert-Order {
    param(
        [string]$Text,
        [string]$First,
        [string]$Second
    )

    $firstIndex = $Text.IndexOf($First, [System.StringComparison]::Ordinal)
    $secondIndex = $Text.IndexOf($Second, [System.StringComparison]::Ordinal)
    if ($firstIndex -ge 0 -and $secondIndex -ge 0 -and $firstIndex -lt $secondIndex) {
        return $null
    }
    return "assert_order: expected [$First] before [$Second]"
}

function Assert-CountAtLeast {
    param(
        [string]$Text,
        [string]$Needle,
        [int]$Minimum
    )

    $count = ([regex]::Matches($Text, [regex]::Escape($Needle))).Count
    if ($count -ge $Minimum) {
        return $null
    }
    return "assert_count_at_least: [$Needle] count=$count expected>=$Minimum"
}

function Assert-FileExists {
    param([string]$Path)

    if (Test-Path -LiteralPath $Path) {
        return $null
    }
    return "assert_files_exist: missing [$Path]"
}

function Assert-FileNonEmpty {
    param([string]$Path)

    if (!(Test-Path -LiteralPath $Path)) {
        return "assert_files_nonempty: missing [$Path]"
    }
    $item = Get-Item -LiteralPath $Path
    if ($item.Length -gt 0) {
        return $null
    }
    return "assert_files_nonempty: empty [$Path]"
}

function Assert-FileContains {
    param(
        [string]$Path,
        [string]$Needle
    )

    $text = Read-Utf8Text -Path $Path
    if ($text.Contains($Needle)) {
        return $null
    }
    return "assert_file_contains: missing [$Needle] in [$Path]"
}

function Assert-FileRegex {
    param(
        [string]$Path,
        [string]$Pattern
    )

    $text = Read-Utf8Text -Path $Path
    if ($text -match $Pattern) {
        return $null
    }
    return "assert_file_regex: pattern not matched [$Pattern] in [$Path]"
}

function Invoke-Assertions {
    param(
        [string]$CaseAssetDir,
        [string]$CaseRunDir,
        [string]$OutputPath,
        [string]$StderrPath,
        [string]$StepSuffix
    )

    $outputText = Read-Utf8Text -Path $OutputPath
    $stderrText = Read-Utf8Text -Path $StderrPath
    $combinedText = $outputText
    if (-not [string]::IsNullOrWhiteSpace($stderrText)) {
        if (-not [string]::IsNullOrWhiteSpace($combinedText)) {
            $combinedText += "`r`n"
        }
        $combinedText += $stderrText
    }

    $assertionCount = 0
    $failures = New-Object System.Collections.Generic.List[string]

    foreach ($needle in Read-TestLines -Path (Get-AssertionFilePath -CaseAssetDir $CaseAssetDir -BaseName "assert_contains" -StepSuffix $StepSuffix)) {
        $assertionCount += 1
        $failure = Assert-Contains -Text $combinedText -Needle $needle
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($needle in Read-TestLines -Path (Get-AssertionFilePath -CaseAssetDir $CaseAssetDir -BaseName "assert_not_contains" -StepSuffix $StepSuffix)) {
        $assertionCount += 1
        $failure = Assert-NotContains -Text $combinedText -Needle $needle
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($pattern in Read-TestLines -Path (Get-AssertionFilePath -CaseAssetDir $CaseAssetDir -BaseName "assert_regex" -StepSuffix $StepSuffix)) {
        $assertionCount += 1
        $failure = Assert-Regex -Text $combinedText -Pattern $pattern
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($line in Read-TestLines -Path (Get-AssertionFilePath -CaseAssetDir $CaseAssetDir -BaseName "assert_order" -StepSuffix $StepSuffix)) {
        $assertionCount += 1
        $parts = $line -split "\s*=>\s*", 2
        if ($parts.Count -ne 2) {
            $failures.Add("assert_order: invalid rule [$line]")
            continue
        }
        $failure = Assert-Order -Text $combinedText -First $parts[0] -Second $parts[1]
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($line in Read-TestLines -Path (Get-AssertionFilePath -CaseAssetDir $CaseAssetDir -BaseName "assert_count_at_least" -StepSuffix $StepSuffix)) {
        $assertionCount += 1
        $match = [regex]::Match($line, "^(.*)\s+>=\s+(\d+)$")
        if (-not $match.Success) {
            $failures.Add("assert_count_at_least: invalid rule [$line]")
            continue
        }
        $needle = $match.Groups[1].Value
        $minimum = [int]$match.Groups[2].Value
        $failure = Assert-CountAtLeast -Text $combinedText -Needle $needle -Minimum $minimum
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($relativePath in Read-TestLines -Path (Join-Path $CaseAssetDir "assert_files_exist.txt")) {
        $assertionCount += 1
        $absolutePath = Join-Path $CaseRunDir $relativePath
        $failure = Assert-FileExists -Path $absolutePath
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($relativePath in Read-TestLines -Path (Join-Path $CaseAssetDir "assert_files_nonempty.txt")) {
        $assertionCount += 1
        $absolutePath = Join-Path $CaseRunDir $relativePath
        $failure = Assert-FileNonEmpty -Path $absolutePath
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($line in Read-TestLines -Path (Join-Path $CaseAssetDir "assert_file_contains.txt")) {
        $assertionCount += 1
        $parts = $line -split '\s*=>\s*', 2
        if ($parts.Count -ne 2) {
            $failures.Add("assert_file_contains: invalid rule [$line]")
            continue
        }
        $absolutePath = Join-Path $CaseRunDir $parts[0]
        $failure = Assert-FileContains -Path $absolutePath -Needle $parts[1]
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    foreach ($line in Read-TestLines -Path (Join-Path $CaseAssetDir "assert_file_regex.txt")) {
        $assertionCount += 1
        $parts = $line -split '\s*=>\s*', 2
        if ($parts.Count -ne 2) {
            $failures.Add("assert_file_regex: invalid rule [$line]")
            continue
        }
        $absolutePath = Join-Path $CaseRunDir $parts[0]
        $failure = Assert-FileRegex -Path $absolutePath -Pattern $parts[1]
        if ($null -ne $failure) {
            $failures.Add($failure)
        }
    }

    return [pscustomobject]@{
        assertion_count = $assertionCount
        failures = @($failures)
    }
}

function Invoke-RealisticCase {
    param(
        [string]$RepoRoot,
        [string]$SuiteRoot,
        [string]$ExePath,
        [string]$CaseId
    )

    $caseAssetDir = Join-Path $SuiteRoot ("cases\" + $CaseId)
    if (!(Test-Path -LiteralPath $caseAssetDir)) {
        return [pscustomobject]@{
            id = $CaseId
            status = "FAIL"
            assertion_count = 0
            failure_reason = "Case asset directory not found."
            output = ""
            stderr = ""
        }
    }

    $inputFiles = @(Get-CaseInputFiles -CaseAssetDir $caseAssetDir)
    if ($inputFiles.Count -eq 0) {
        return [pscustomobject]@{
            id = $CaseId
            status = "FAIL"
            assertion_count = 0
            failure_reason = "No input*.txt files found."
            output = ""
            stderr = ""
        }
    }

    $runDir = Initialize-CaseWorkspace -RepoRoot $RepoRoot -SuiteRoot $SuiteRoot -CaseId $CaseId -CaseAssetDir $caseAssetDir
    $combinedOutputPath = Join-Path $runDir "output.txt"
    $combinedStderrPath = Join-Path $runDir "stderr.txt"

    try {
        $allFailures = New-Object System.Collections.Generic.List[string]
        $assertionCount = 0
        $combinedOutputText = ""
        $combinedStderrText = ""

        foreach ($inputFile in $inputFiles) {
            $stepSuffix = Get-StepSuffix -InputFileName $inputFile.Name
            $stepLabel = if ([string]::IsNullOrWhiteSpace($stepSuffix)) { "01" } else { $stepSuffix.TrimStart(".") }
            $stepOutputPath = Join-Path $runDir ("output." + $stepLabel + ".txt")
            $stepStderrPath = Join-Path $runDir ("stderr." + $stepLabel + ".txt")

            $runResult = Invoke-ConsoleCase `
                -ExePath $ExePath `
                -CaseRunDir $runDir `
                -InputFile $inputFile.FullName `
                -OutputFile $stepOutputPath `
                -StderrFile $stepStderrPath

            $stepOutputText = Read-Utf8Text -Path $stepOutputPath
            $stepStderrText = Read-Utf8Text -Path $stepStderrPath
            if (-not [string]::IsNullOrWhiteSpace($combinedOutputText) -and -not [string]::IsNullOrWhiteSpace($stepOutputText)) {
                $combinedOutputText += "`r`n"
            }
            $combinedOutputText += $stepOutputText
            if (-not [string]::IsNullOrWhiteSpace($combinedStderrText) -and -not [string]::IsNullOrWhiteSpace($stepStderrText)) {
                $combinedStderrText += "`r`n"
            }
            $combinedStderrText += $stepStderrText

            if ($runResult.exit_code -ne 0) {
                $allFailures.Add("step $stepLabel process exit code was $($runResult.exit_code).")
                break
            }

            $assertionResult = Invoke-Assertions `
                -CaseAssetDir $caseAssetDir `
                -CaseRunDir $runDir `
                -OutputPath $stepOutputPath `
                -StderrPath $stepStderrPath `
                -StepSuffix $stepSuffix

            $assertionCount += $assertionResult.assertion_count
            foreach ($failure in $assertionResult.failures) {
                $allFailures.Add("step $stepLabel $failure")
            }

            $runtimeIntegrityScript = Join-Path $caseAssetDir "assert_runtime_integrity.ps1"
            if (Test-Path -LiteralPath $runtimeIntegrityScript) {
                $scriptOutput = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $runtimeIntegrityScript -CaseRunDir $runDir -OutputPath $stepOutputPath -StderrPath $stepStderrPath 2>&1
                if ($LASTEXITCODE -ne 0) {
                    $allFailures.Add("step $stepLabel runtime integrity script failed: $($scriptOutput -join '; ')")
                }
            }
        }

        Write-Utf8Text -Path $combinedOutputPath -Text $combinedOutputText
        Write-Utf8Text -Path $combinedStderrPath -Text $combinedStderrText

        foreach ($relativePath in Read-TestLines -Path (Join-Path $caseAssetDir "assert_files_exist.txt")) {
            $assertionCount += 1
            $absolutePath = Join-Path $runDir $relativePath
            $failure = Assert-FileExists -Path $absolutePath
            if ($null -ne $failure) {
                $allFailures.Add($failure)
            }
        }

        foreach ($relativePath in Read-TestLines -Path (Join-Path $caseAssetDir "assert_files_nonempty.txt")) {
            $assertionCount += 1
            $absolutePath = Join-Path $runDir $relativePath
            $failure = Assert-FileNonEmpty -Path $absolutePath
            if ($null -ne $failure) {
                $allFailures.Add($failure)
            }
        }

        $failures = New-Object System.Collections.Generic.List[string]
        foreach ($failure in $allFailures) {
            $failures.Add($failure)
        }

        return [pscustomobject]@{
            id = $CaseId
            status = if ($failures.Count -eq 0) { "PASS" } else { "FAIL" }
            assertion_count = $assertionCount
            failure_reason = if ($failures.Count -eq 0) { "" } else { ($failures -join "; ") }
            output = Get-RelativeSuitePath -SuiteRoot $SuiteRoot -Path $combinedOutputPath
            stderr = Get-RelativeSuitePath -SuiteRoot $SuiteRoot -Path $combinedStderrPath
        }
    } catch {
        return [pscustomobject]@{
            id = $CaseId
            status = "FAIL"
            assertion_count = 0
            failure_reason = $_.Exception.Message
            output = if (Test-Path -LiteralPath $combinedOutputPath) { Get-RelativeSuitePath -SuiteRoot $SuiteRoot -Path $combinedOutputPath } else { "" }
            stderr = if (Test-Path -LiteralPath $combinedStderrPath) { Get-RelativeSuitePath -SuiteRoot $SuiteRoot -Path $combinedStderrPath } else { "" }
        }
    }
}
