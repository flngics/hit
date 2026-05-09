param(
    [string]$SeedDir = (Join-Path (Split-Path -Parent $PSScriptRoot) "data\seed"),
    [string]$ReportPath = (Join-Path $PSScriptRoot "seed_validation_report.json")
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Read-SeedRows {
    param([string]$Path)
    if (!(Test-Path -LiteralPath $Path)) { throw "missing seed file: $Path" }
    $lines = [System.IO.File]::ReadAllLines($Path, [System.Text.Encoding]::UTF8)
    if ($lines.Count -eq 0) { throw "empty seed file: $Path" }
    $header = $lines[0].Trim()
    $rows = New-Object System.Collections.Generic.List[string]
    for ($i = 1; $i -lt $lines.Count; $i++) {
        $line = $lines[$i].Trim()
        if ([string]::IsNullOrWhiteSpace($line) -or $line.StartsWith("#")) { continue }
        $rows.Add($line)
    }
    return [pscustomobject]@{ header = $header; rows = @($rows) }
}

function Split-Fields { param([string]$Line) return @($Line -split '\|', -1) }
function Parse-Int { param([string]$Text) $value = 0; if ([int]::TryParse($Text, [ref]$value)) { return $value } return $null }
function Parse-Bool { param([string]$Text) if ($Text -in @('1','true','TRUE')) { return $true } if ($Text -in @('0','false','FALSE')) { return $false } return $null }
function Parse-WardType { param([string]$Text) if ($Text -in @('GENERAL','SINGLE','ICU')) { return $Text } return $null }
function Ward-Capacity { param([string]$WardType) switch ($WardType) { 'GENERAL' { return 2 } 'SINGLE' { return 1 } 'ICU' { return 1 } } return 1 }
function Build-DoctorScheduleKey { param([string]$DoctorId,[string]$Date,[string]$StartHour,[string]$EndHour) return "$DoctorId|$Date|$StartHour|$EndHour" }
function Add-Error { param([System.Collections.Generic.List[string]]$List, [string]$Message) $List.Add($Message) | Out-Null }
function Add-Warning { param([System.Collections.Generic.List[string]]$List, [string]$Message) $List.Add($Message) | Out-Null }
function Is-ValidDate { param([string]$Text) return $Text -match '^\d{4}-\d{2}-\d{2}$' }
function Is-SecondTimestamp { param([string]$Text) return $Text -match '^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$' }

$errors = [System.Collections.Generic.List[string]]::new()
$warnings = [System.Collections.Generic.List[string]]::new()

$departmentsData = Read-SeedRows (Join-Path $SeedDir 'departments.txt')
$doctorsData = Read-SeedRows (Join-Path $SeedDir 'doctors.txt')
$patientsData = Read-SeedRows (Join-Path $SeedDir 'patients.txt')
$drugsData = Read-SeedRows (Join-Path $SeedDir 'drugs.txt')
$wardsData = Read-SeedRows (Join-Path $SeedDir 'wards.txt')
$bedsData = Read-SeedRows (Join-Path $SeedDir 'beds.txt')
$doctorScheduleData = Read-SeedRows (Join-Path $SeedDir 'doctor_schedule_slots.txt')
$registrationsData = Read-SeedRows (Join-Path $SeedDir 'registrations.txt')
$consultationsData = Read-SeedRows (Join-Path $SeedDir 'consultations.txt')
$examsData = Read-SeedRows (Join-Path $SeedDir 'exams.txt')
$prescriptionsData = Read-SeedRows (Join-Path $SeedDir 'prescriptions.txt')
$stockInsData = Read-SeedRows (Join-Path $SeedDir 'stock_ins.txt')
$drugReturnsData = Read-SeedRows (Join-Path $SeedDir 'drug_returns.txt')
$inpatientsData = Read-SeedRows (Join-Path $SeedDir 'inpatients.txt')

$departments = @{}
foreach ($row in $departmentsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 2) { Add-Error $errors "departments.txt invalid field count: $row"; continue }
    $departments[$parts[0]] = $parts[1]
}

$doctors = @{}
$doctorDeptCounts = @{}
foreach ($row in $doctorsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 5) { Add-Error $errors "doctors.txt invalid field count: $row"; continue }
    if (-not $departments.ContainsKey($parts[2])) { Add-Error $errors "doctor department not found: $row" }
    if ([string]::IsNullOrWhiteSpace($parts[1]) -or $parts[1] -match '^\?+$') { Add-Error $errors "doctor name invalid placeholder: $row" }
    $doctors[$parts[0]] = [pscustomobject]@{ id=$parts[0]; name=$parts[1]; department=$parts[2]; title=$parts[3]; schedule=$parts[4] }
    if (-not $doctorDeptCounts.ContainsKey($parts[2])) { $doctorDeptCounts[$parts[2]] = 0 }
    $doctorDeptCounts[$parts[2]]++
}

$patients = @{}
$patientIdSet = @{}
$idCardSet = @{}
$phoneSet = @{}
$nameCounts = @{}
foreach ($row in $patientsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 5) { Add-Error $errors "patients.txt invalid field count: $row"; continue }
    $patientId = $parts[0]; $name = $parts[1]; $idCard = $parts[2]; $phone = $parts[3]
    if ($patientIdSet.ContainsKey($patientId)) { Add-Error $errors "duplicate patient_id: $patientId" }
    if ($idCardSet.ContainsKey($idCard)) { Add-Error $errors "duplicate id_card: $idCard" }
    if ($phoneSet.ContainsKey($phone)) { Add-Error $errors "duplicate phone: $phone" }
    $patientIdSet[$patientId] = $true; $idCardSet[$idCard] = $true; $phoneSet[$phone] = $true
    if (-not $nameCounts.ContainsKey($name)) { $nameCounts[$name] = 0 }
    $nameCounts[$name]++
    $patients[$patientId] = [pscustomobject]@{ id=$patientId; name=$name; id_card=$idCard; phone=$phone; active=$parts[4] }
}

$drugs = @{}
foreach ($row in $drugsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 12) { Add-Error $errors "drugs.txt invalid field count: $row"; continue }
    $unitPrice = Parse-Int $parts[7]; $stock = Parse-Int $parts[8]; $threshold = Parse-Int $parts[9]
    if ($null -eq $unitPrice -or $null -eq $stock -or $null -eq $threshold) { Add-Error $errors "invalid drug money field: $row"; continue }
    if ($unitPrice -lt 0 -or $stock -lt 0 -or $threshold -lt 0) { Add-Error $errors "negative drug numeric field: $row" }
    foreach ($dept in ($parts[10] -split '[,;]')) {
        $trimmed = $dept.Trim()
        if ([string]::IsNullOrWhiteSpace($trimmed)) { continue }
        if (-not $departments.ContainsKey($trimmed)) { Add-Error $errors "drug department not found: $($parts[0]) -> $trimmed" }
    }
    $drugs[$parts[0]] = [pscustomobject]@{ id=$parts[0]; generic_name=$parts[1]; trade_name=$parts[2]; unit_price_cents=$unitPrice; stock=$stock; low_stock_threshold=$threshold; departments=$parts[10] }
}

$wards = @{}
$wardTypes = @{}
foreach ($row in $wardsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 4) { Add-Error $errors "wards.txt invalid field count: $row"; continue }
    $wardType = Parse-WardType $parts[1]
    if ($null -eq $wardType) { Add-Error $errors "invalid ward type: $row"; continue }
    if (-not $departments.ContainsKey($parts[2])) { Add-Error $errors "ward department not found: $row" }
    $wards[$parts[0]] = [pscustomobject]@{ id=$parts[0]; type=$wardType; department=$parts[2]; daily_rate_cents=(Parse-Int $parts[3]) }
    $wardTypes[$wardType] = $true
}

$beds = @{}
foreach ($row in $bedsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 5) { Add-Error $errors "beds.txt invalid field count: $row"; continue }
    if (-not $wards.ContainsKey($parts[1])) { Add-Error $errors "bed ward_id not found: $row"; continue }
    $ward = $wards[$parts[1]]
    if ($ward.type -ne $parts[2]) { Add-Error $errors "bed type mismatch: $row" }
    if ($parts[3] -notin @('AVAILABLE','OCCUPIED','MAINTENANCE','CLEANING')) { Add-Error $errors "bed status invalid: $row" }
    if (($parts[3] -in @('AVAILABLE','MAINTENANCE','CLEANING')) -and -not [string]::IsNullOrWhiteSpace($parts[4])) { Add-Error $errors "bed current_patient_id must be empty for non-occupied bed: $row" }
    if ($parts[3] -eq 'OCCUPIED' -and [string]::IsNullOrWhiteSpace($parts[4])) { Add-Error $errors "occupied bed missing current_patient_id: $row" }
    $beds[$parts[0]] = [pscustomobject]@{ id=$parts[0]; ward_id=$parts[1]; type=$parts[2]; status=$parts[3]; current_patient_id=$parts[4] }
}

$doctorSchedules = @{}
$emergencyDates = [System.Collections.Generic.HashSet[string]]::new()
foreach ($row in $doctorScheduleData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 7) { Add-Error $errors "doctor_schedule_slots.txt invalid field count: $row"; continue }
    if (-not $doctors.ContainsKey($parts[0])) { Add-Error $errors "doctor schedule doctor_id not found: $row"; continue }
    if (-not $departments.ContainsKey($parts[1])) { Add-Error $errors "doctor schedule department not found: $row" }
    $doctor = $doctors[$parts[0]]
    if ($doctor.department -ne $parts[1]) { Add-Error $errors "doctor schedule department mismatch: $row" }
    if (-not (Is-ValidDate $parts[2])) { Add-Error $errors "doctor schedule invalid date: $row" }
    $startHour = Parse-Int $parts[3]; $endHour = Parse-Int $parts[4]; $capacity = Parse-Int $parts[5]; $active = Parse-Bool $parts[6]
    if ($null -eq $startHour -or $null -eq $endHour) { Add-Error $errors "doctor schedule hour invalid: $row" }
    elseif ($startHour -lt 0 -or $endHour -gt 24 -or $endHour -ne ($startHour + 1)) { Add-Error $errors "doctor schedule hour slot invalid: $row" }
    if ($null -eq $capacity -or $capacity -le 0) { Add-Error $errors "doctor schedule capacity invalid: $row" }
    if ($null -eq $active) { Add-Error $errors "doctor schedule active flag invalid: $row" }
    if ($parts[1] -ne 'EMERGENCY' -and $startHour -notin @(8,9,10,14,15,16)) { Add-Error $errors "normal doctor schedule hour must be outpatient slot: $row" }
    if ($parts[1] -eq 'EMERGENCY' -and ($startHour -lt 0 -or $startHour -gt 23)) { Add-Error $errors "emergency doctor schedule hour invalid: $row" }
    $key = Build-DoctorScheduleKey -DoctorId $parts[0] -Date $parts[2] -StartHour $parts[3] -EndHour $parts[4]
    if ($doctorSchedules.ContainsKey($key)) { Add-Error $errors "duplicate doctor schedule slot: $row"; continue }
    $doctorSchedules[$key] = [pscustomobject]@{ doctor_id=$parts[0]; department_code=$parts[1]; date=$parts[2]; start_hour=$startHour; end_hour=$endHour; capacity=$capacity; active=$active }
    if ($parts[1] -eq 'EMERGENCY') { $null = $emergencyDates.Add($parts[2]) }
}

$registrations = @{}
foreach ($row in $registrationsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 15) { Add-Error $errors "registrations.txt invalid field count: $row"; continue }
    if (-not $patients.ContainsKey($parts[1])) { Add-Error $errors "registration patient_id not found: $row" }
    if (-not $doctors.ContainsKey($parts[2])) { Add-Error $errors "registration doctor_id not found: $row" }
    if (-not $departments.ContainsKey($parts[9])) { Add-Error $errors "registration department not found: $row" }
    $doctor = if ($doctors.ContainsKey($parts[2])) { $doctors[$parts[2]] } else { $null }
    if ($null -ne $doctor -and $doctor.department -ne $parts[9]) { Add-Error $errors "registration department mismatch: $row" }
    if (-not (Is-ValidDate $parts[3])) { Add-Error $errors "registration invalid date: $row" }
    $startHour = Parse-Int $parts[5]; $endHour = Parse-Int $parts[6]
    if ($null -eq $startHour -or $null -eq $endHour -or $startHour -lt 0 -or $endHour -gt 24 -or $endHour -ne ($startHour + 1)) { Add-Error $errors "registration hour slot invalid: $row" }
    $scheduleKey = Build-DoctorScheduleKey -DoctorId $parts[2] -Date $parts[3] -StartHour $parts[5] -EndHour $parts[6]
    if (-not $doctorSchedules.ContainsKey($scheduleKey)) { Add-Error $errors "registration doctor schedule not found: $row" }
    if (-not (Is-SecondTimestamp $parts[10]) -or $parts[10].Substring(0, 10) -ne $parts[3]) { Add-Error $errors "registration created_at date mismatch: $row" }
    if (-not (Is-SecondTimestamp $parts[11]) -or $parts[11].Substring(0, 10) -ne $parts[3]) { Add-Error $errors "registration registered_at date mismatch: $row" }
    $registrationIsEmergency = Parse-Bool $parts[7]
    if ($null -eq $registrationIsEmergency) { Add-Error $errors "registration emergency flag invalid: $row" }
    $doctorIsEmergency = ($null -ne $doctor -and $doctor.department -eq 'EMERGENCY')
    if ($doctorIsEmergency -and $registrationIsEmergency -ne $true) { Add-Error $errors "EMERGENCY doctor registration must set emergency=1: $row" }
    if ((-not $doctorIsEmergency) -and $registrationIsEmergency -eq $true) { Add-Error $errors "normal doctor registration must set emergency=0: $row" }
    if ($doctorIsEmergency) { $null = $emergencyDates.Add($parts[3]) }
    $registrations[$parts[0]] = [pscustomobject]@{ id=$parts[0]; patient_id=$parts[1]; doctor_id=$parts[2]; department=$parts[9]; date=$parts[3]; registered_at=$parts[11] }
}

foreach ($date in $emergencyDates) {
    for ($hour = 0; $hour -lt 24; $hour++) {
        $found = $false
        foreach ($schedule in $doctorSchedules.Values) {
            if ($schedule.department_code -eq 'EMERGENCY' -and $schedule.date -eq $date -and $schedule.start_hour -eq $hour -and $schedule.end_hour -eq ($hour + 1) -and $schedule.active) { $found = $true; break }
        }
        if (-not $found) { Add-Error $errors "emergency 24h coverage missing: date=$date hour=$hour" }
    }
}

$consultations = @{}
foreach ($row in $consultationsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 13) { Add-Error $errors "consultations.txt invalid field count: $row"; continue }
    if (-not $registrations.ContainsKey($parts[1])) { Add-Error $errors "consultation registration_id not found: $row" }
    else {
        $registration = $registrations[$parts[1]]
        if ($registration.patient_id -ne $parts[2]) { Add-Error $errors "consultation patient mismatch: $row" }
        if ($registration.doctor_id -ne $parts[3]) { Add-Error $errors "consultation doctor mismatch: $row" }
        if ($parts[4] -lt $registration.registered_at) { Add-Error $errors "consultation created_at earlier than registration: $row" }
    }
    $consultations[$parts[0]] = [pscustomobject]@{ id=$parts[0]; consultation_id=$parts[0]; registration_id=$parts[1]; patient_id=$parts[2]; doctor_id=$parts[3]; created_at=$parts[4]; prescription_id=$parts[9] }
}

$examRows = @{}
foreach ($row in $examsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 9) { Add-Error $errors "exams.txt invalid field count: $row"; continue }
    if (-not $consultations.ContainsKey($parts[1])) { Add-Error $errors "exam consultation_id not found: $row" }
    else {
        $consultation = $consultations[$parts[1]]
        if ($consultation.patient_id -ne $parts[2]) { Add-Error $errors "exam patient mismatch: $row" }
        if ($consultation.doctor_id -ne $parts[3]) { Add-Error $errors "exam doctor mismatch: $row" }
        if ($parts[4] -lt $consultation.created_at) { Add-Error $errors "exam created_at earlier than consultation: $row" }
    }
    $sum = 0
    if (-not [string]::IsNullOrWhiteSpace($parts[5])) {
        foreach ($token in $parts[5] -split ',') {
            if ($token -notmatch '^(.*):(\d+)$') { Add-Error $errors "exam item parse failed: $row"; continue }
            $sum += [int]$Matches[2]
        }
    }
    $total = Parse-Int $parts[6]
    if ($null -eq $total) { Add-Error $errors "exam total parse failed: $row" }
    elseif ($sum -ne $total) { Add-Error $errors "exam total mismatch: $row" }
    $examRows[$parts[0]] = [pscustomobject]@{ id=$parts[0]; consultation_id=$parts[1]; patient_id=$parts[2]; doctor_id=$parts[3] }
}

$prescriptions = @{}
foreach ($row in $prescriptionsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 10) { Add-Error $errors "prescriptions.txt invalid field count: $row"; continue }
    if (-not $consultations.ContainsKey($parts[1])) { Add-Error $errors "prescription consultation_id not found: $row" }
    else {
        $consultation = $consultations[$parts[1]]
        if ($parts[4] -lt $consultation.created_at) { Add-Error $errors "prescription created_at earlier than consultation: $row" }
    }
    $total = Parse-Int $parts[7]
    if ($null -eq $total) { Add-Error $errors "prescription total parse failed: $row" }
    $sum = 0
    if (-not [string]::IsNullOrWhiteSpace($parts[3])) {
        foreach ($token in $parts[3] -split ',') {
            $itemParts = $token -split '\^'
            if ($itemParts.Count -ne 5) { Add-Error $errors "prescription item parse failed: $row"; continue }
            if (-not $drugs.ContainsKey($itemParts[0])) { Add-Error $errors "prescription item drug_id not found: $row" }
            $qty = Parse-Int $itemParts[2]; $unit = Parse-Int $itemParts[3]; $subtotal = Parse-Int $itemParts[4]
            if ($null -eq $qty -or $null -eq $unit -or $null -eq $subtotal) { Add-Error $errors "prescription item money parse failed: $row"; continue }
            if (($qty * $unit) -ne $subtotal) { Add-Error $errors "prescription item subtotal mismatch: $row" }
            $sum += $subtotal
        }
    }
    if ($null -ne $total -and $sum -ne $total) { Add-Error $errors "prescription total mismatch: $row" }
    $prescriptions[$parts[0]] = [pscustomobject]@{ id=$parts[0]; consultation_id=$parts[1]; status=$parts[2]; created_at=$parts[4] }
}

foreach ($consultation in $consultations.Values) {
    if ([string]::IsNullOrWhiteSpace($consultation.prescription_id)) { continue }
    if (-not $prescriptions.ContainsKey($consultation.prescription_id)) { Add-Error $errors "consultation prescription_id not found: $($consultation.id) -> $($consultation.prescription_id)"; continue }
    $prescription = $prescriptions[$consultation.prescription_id]
    if ($prescription.consultation_id -ne $consultation.id) { Add-Error $errors "consultation prescription mismatch: $($consultation.id) -> $($consultation.prescription_id)" }
}

foreach ($row in $stockInsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 6) { Add-Error $errors "stock_ins.txt invalid field count: $row"; continue }
    if (-not $drugs.ContainsKey($parts[1])) { Add-Error $errors "stock_in drug_id not found: $row" }
}

foreach ($row in $drugReturnsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 6) { Add-Error $errors "drug_returns.txt invalid field count: $row"; continue }
    if (-not $prescriptions.ContainsKey($parts[1])) { Add-Error $errors "drug_return prescription_id not found: $row" }
    if (-not $patients.ContainsKey($parts[2])) { Add-Error $errors "drug_return patient_id not found: $row" }
}

$inpatients = @{}
$activeStatuses = @('ADMITTED', 'PENDING_DISCHARGE')
foreach ($row in $inpatientsData.rows) {
    $parts = Split-Fields $row
    if ($parts.Count -ne 17) { Add-Error $errors "inpatients.txt invalid field count: $row"; continue }
    if (-not $consultations.ContainsKey($parts[1])) { Add-Error $errors "inpatient consultation_id not found: $row" }
    else { $consultation = $consultations[$parts[1]]; if ($consultation.patient_id -ne $parts[2]) { Add-Error $errors "inpatient patient mismatch: $row" } }
    if (-not $patients.ContainsKey($parts[2])) { Add-Error $errors "inpatient patient_id not found: $row" }
    if (-not $wards.ContainsKey($parts[3])) { Add-Error $errors "inpatient ward_id not found: $row" }
    if (-not $beds.ContainsKey($parts[4])) { Add-Error $errors "inpatient bed_id not found: $row" }
    elseif ($beds[$parts[4]].ward_id -ne $parts[3]) { Add-Error $errors "inpatient bed/ward mismatch: $row" }
    $deposit = Parse-Int $parts[5]; $settled = Parse-Int $parts[6]
    if ($null -eq $deposit -or $null -eq $settled) { Add-Error $errors "inpatient money parse failed: $row" }
    elseif ($deposit -le 0) { Add-Error $errors "inpatient deposit must be positive: $row" }
    if ($parts[10] -lt $parts[9].Substring(0, 10)) { Add-Error $errors "inpatient expected_discharge_date earlier than admitted_at: $row" }
    if (-not [string]::IsNullOrWhiteSpace($parts[11]) -and $parts[11] -lt $parts[9]) { Add-Error $errors "inpatient last_settlement_at earlier than admitted_at: $row" }
    if (-not [string]::IsNullOrWhiteSpace($parts[12]) -and $parts[12] -lt $parts[9]) { Add-Error $errors "inpatient actual_discharge_at earlier than admitted_at: $row" }
    $inpatients[$parts[0]] = [pscustomobject]@{ id=$parts[0]; consultation_id=$parts[1]; patient_id=$parts[2]; ward_id=$parts[3]; bed_id=$parts[4]; status=$parts[7]; actual_discharge_at=$parts[12] }
}

$duplicateGroups = @($nameCounts.GetEnumerator() | Where-Object { $_.Value -gt 1 } | Sort-Object Name | ForEach-Object { [pscustomobject]@{ name=$_.Name; count=$_.Value } })
if ($duplicateGroups.Count -lt 1) { Add-Error $errors 'no duplicate-name patient group' }
elseif ($duplicateGroups.Count -lt 3) { Add-Warning $warnings "duplicate-name patient groups below recommendation: $($duplicateGroups.Count)" }

foreach ($ward in $wards.Values) {
    $bedsInWard = @($beds.Values | Where-Object { $_.ward_id -eq $ward.id })
    $expectedBedCount = Ward-Capacity $ward.type
    if ($bedsInWard.Count -ne $expectedBedCount) { Add-Error $errors "ward bed count mismatch: $($ward.id) expected=$expectedBedCount actual=$($bedsInWard.Count)" }
    $occupiedBeds = @($bedsInWard | Where-Object { $_.status -eq 'OCCUPIED' })
    $activeInpatients = @($inpatients.Values | Where-Object { $_.ward_id -eq $ward.id -and $_.status -in $activeStatuses })
    if ($occupiedBeds.Count -gt $expectedBedCount) { Add-Error $errors "ward occupied bed overflow: $($ward.id)" }
    if ($activeInpatients.Count -gt $expectedBedCount) { Add-Error $errors "ward active inpatient overflow: $($ward.id)" }
}

foreach ($bed in $beds.Values) {
    if ($bed.status -eq 'OCCUPIED') {
        $activeMatches = @($inpatients.Values | Where-Object { $_.bed_id -eq $bed.id -and $_.patient_id -eq $bed.current_patient_id -and $_.status -in $activeStatuses })
        if ($activeMatches.Count -ne 1) { Add-Error $errors "occupied bed must map to exactly one active inpatient: $($bed.id)" }
    }
}

foreach ($inpatient in $inpatients.Values) {
    $bed = $beds[$inpatient.bed_id]
    $isActive = $inpatient.status -in $activeStatuses
    if ($isActive) {
        if ($bed.status -ne 'OCCUPIED') { Add-Error $errors "active inpatient bed not occupied: $($inpatient.id)" }
        if ($bed.current_patient_id -ne $inpatient.patient_id) { Add-Error $errors "active inpatient bed patient mismatch: $($inpatient.id)" }
    } else {
        if ($inpatient.status -eq 'DISCHARGED' -and [string]::IsNullOrWhiteSpace($inpatient.actual_discharge_at)) { Add-Error $errors "discharged inpatient missing actual_discharge_at: $($inpatient.id)" }
    }
}

$counts = [ordered]@{
    departments = $departments.Count
    doctors = $doctors.Count
    patients = $patients.Count
    drugs = $drugs.Count
    wards = $wards.Count
    beds = $beds.Count
    doctor_schedule_slots = $doctorSchedules.Count
    registrations = $registrations.Count
    consultations = $consultations.Count
    exams = $examRows.Count
    prescriptions = $prescriptions.Count
    stock_ins = @($stockInsData.rows).Count
    drug_returns = @($drugReturnsData.rows).Count
    inpatients = $inpatients.Count
}

if ($counts.departments -lt 5) { Add-Error $errors 'departments count < 5' }
if (-not $departments.ContainsKey('EMERGENCY')) { Add-Error $errors 'EMERGENCY department missing' }
if (-not $doctorDeptCounts.ContainsKey('EMERGENCY') -or $doctorDeptCounts['EMERGENCY'] -lt 3) { Add-Error $errors 'EMERGENCY doctor count < 3' }
if ($counts.doctors -lt 20) { Add-Error $errors 'doctors count < 20' }
if ($counts.patients -lt 100) { Add-Error $errors 'patients count < 100' }
if ($counts.drugs -lt 20) { Add-Error $errors 'drugs count < 20' }
if ($counts.wards -lt 30) { Add-Error $errors 'wards count < 30' }
if ($counts.beds -lt 30) { Add-Error $errors 'beds count < 30' }
if ($counts.registrations -lt 30) { Add-Error $errors 'registrations count < 30' }
if ($counts.consultations -lt 30) { Add-Error $errors 'consultations count < 30' }
if ($counts.exams -lt 30) { Add-Error $errors 'exams count < 30' }
if ($counts.prescriptions -lt 30) { Add-Error $errors 'prescriptions count < 30' }
if ($counts.stock_ins -lt 30) { Add-Error $errors 'stock_ins count < 30' }
if ($counts.drug_returns -lt 30) { Add-Error $errors 'drug_returns count < 30' }
if ($counts.inpatients -lt 30) { Add-Error $errors 'inpatients count < 30' }
if ($counts.doctor_schedule_slots -lt 30) { Add-Error $errors 'doctor_schedule_slots count < 30' }

foreach ($requiredWardType in @('GENERAL', 'SINGLE', 'ICU')) { if (-not $wardTypes.ContainsKey($requiredWardType)) { Add-Error $errors "ward type missing: $requiredWardType" } }
foreach ($dept in $departments.Keys) { if (-not $doctorDeptCounts.ContainsKey($dept) -or $doctorDeptCounts[$dept] -lt 3) { Add-Error $errors "department doctor count < 3: $dept" } }
foreach ($ward in $wards.Values) { if (($ward.daily_rate_cents | ForEach-Object { $_ }) -le 0) { Add-Error $errors "ward daily_rate_cents must be positive: $($ward.id)" } }

$wardCapacitySummary = @($wards.Values | Sort-Object id | ForEach-Object {
    $wardItem = $_
    $bedsInWard = @($beds.Values | Where-Object { $_.ward_id -eq $wardItem.id })
    $occupiedBeds = @($bedsInWard | Where-Object { $_.status -eq 'OCCUPIED' })
    $activeInpatients = @($inpatients.Values | Where-Object { $_.ward_id -eq $wardItem.id -and $_.status -in $activeStatuses })
    [pscustomobject]@{ ward_id=$wardItem.id; ward_type=$wardItem.type; bed_count=$bedsInWard.Count; capacity=Ward-Capacity $wardItem.type; occupied_beds=$occupiedBeds.Count; active_inpatients=$activeInpatients.Count }
})

$report = [pscustomobject]@{
    generated_at = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    status = $(if ($errors.Count -eq 0) { 'PASS' } else { 'FAIL' })
    counts = $counts
    duplicate_name_groups = $duplicateGroups
    ward_capacity_summary = $wardCapacitySummary
    errors = @($errors)
    warnings = @($warnings)
}

$report | ConvertTo-Json -Depth 8 | Set-Content -Path $ReportPath -Encoding UTF8
Write-Host "seed validation complete: status=$($report.status) report=$ReportPath"
if ($errors.Count -gt 0) { exit 1 }
