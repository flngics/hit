#include <iostream>
#include <string>

#include "core/id_generator.h"
#include "domain/entities.h"
#include "modules/inpatient/inpatient_service.h"

using namespace std;
using hospital::core::BedStatus;
using hospital::core::WardType;

namespace {

bool Expect(bool condition, const string& message) {
    if (!condition) {
        cerr << message << endl;
    }
    return condition;
}

hospital::domain::Consultation MakeConsultation(const string& id, const string& patient_id, const string& doctor_id) {
    hospital::domain::Consultation consultation;
    consultation.id = id;
    consultation.registration_id = "REG-" + id;
    consultation.patient_id = patient_id;
    consultation.doctor_id = doctor_id;
    consultation.created_at = "2026-05-08 08:00:00";
    consultation.chief_complaint = "住院评估";
    consultation.diagnosis = "待进一步观察";
    consultation.advice = "监测生命体征";
    consultation.active = true;
    return consultation;
}

hospital::domain::Ward MakeWard(const string& id, WardType type, const string& department) {
    hospital::domain::Ward ward;
    ward.id = id;
    ward.type = type;
    ward.department_code = department;
    ward.daily_rate_cents = 20000;
    return ward;
}

hospital::domain::Bed MakeBed(const string& id, const string& ward_id, WardType type, BedStatus status, const string& patient_id) {
    hospital::domain::Bed bed;
    bed.id = id;
    bed.ward_id = ward_id;
    bed.type = type;
    bed.status = status;
    bed.current_patient_id = patient_id;
    return bed;
}

hospital::modules::inpatient::AdmitRequest MakeRequest(const string& consultation_id,
                                                       const string& patient_id,
                                                       const string& department_code,
                                                       WardType ward_type,
                                                       const string& preferred_bed_id = "") {
    hospital::modules::inpatient::AdmitRequest request;
    request.consultation_id = consultation_id;
    request.patient_id = patient_id;
    request.department_code = department_code;
    request.ward_type = ward_type;
    request.preferred_bed_id = preferred_bed_id;
    request.expected_discharge_date = "2026-05-12";
    request.deposit_cents = 30000;
    request.admit_timestamp = "2026-05-08 08:00:00";
    return request;
}

}  // namespace

int main() {
    hospital::core::IdGenerator id_generator;
    hospital::modules::inpatient::InpatientService service(&id_generator);
    service.SetTimestampProvider([] { return string("2026-05-08 08:00:00"); });

    hospital::core::LinkedList<hospital::domain::Consultation> consultations;
    consultations.push_back(MakeConsultation("CONS-G1", "P000001", "D001"));
    consultations.push_back(MakeConsultation("CONS-S1", "P000002", "D002"));
    consultations.push_back(MakeConsultation("CONS-I1", "P000003", "D003"));
    consultations.push_back(MakeConsultation("CONS-G2", "P000004", "D001"));
    consultations.push_back(MakeConsultation("CONS-G3", "P000005", "D001"));
    service.SetConsultations(&consultations);

    hospital::core::LinkedList<hospital::domain::Ward> wards;
    wards.push_back(MakeWard("WARD-G-01", WardType::kGeneral, "INTERNAL"));
    wards.push_back(MakeWard("WARD-S-01", WardType::kSingle, "SURGERY"));
    wards.push_back(MakeWard("WARD-I-01", WardType::kIcu, "EMERGENCY"));

    hospital::core::LinkedList<hospital::domain::Bed> beds;
    beds.push_back(MakeBed("G01-A", "WARD-G-01", WardType::kGeneral, BedStatus::kOccupied, "P000101"));
    beds.push_back(MakeBed("G01-B", "WARD-G-01", WardType::kGeneral, BedStatus::kOccupied, "P000102"));
    beds.push_back(MakeBed("G01-C", "WARD-G-01", WardType::kGeneral, BedStatus::kAvailable, ""));
    beds.push_back(MakeBed("S01-A", "WARD-S-01", WardType::kSingle, BedStatus::kOccupied, "P000103"));
    beds.push_back(MakeBed("S01-B", "WARD-S-01", WardType::kSingle, BedStatus::kAvailable, ""));
    beds.push_back(MakeBed("I01-A", "WARD-I-01", WardType::kIcu, BedStatus::kOccupied, "P000104"));
    beds.push_back(MakeBed("I01-B", "WARD-I-01", WardType::kIcu, BedStatus::kAvailable, ""));

    hospital::core::LinkedList<hospital::domain::InpatientRecord> records;

    auto admit_fail_general = service.Admit(MakeRequest("CONS-G1", "P000001", "INTERNAL", WardType::kGeneral), wards, &beds, &records);
    auto admit_fail_single = service.Admit(MakeRequest("CONS-S1", "P000002", "SURGERY", WardType::kSingle), wards, &beds, &records);
    auto admit_fail_icu = service.Admit(MakeRequest("CONS-I1", "P000003", "EMERGENCY", WardType::kIcu), wards, &beds, &records);
    bool ok = true;
    ok = Expect(!admit_fail_general.Ok(), "GENERAL ward should be full") && ok;
    ok = Expect(!admit_fail_single.Ok(), "SINGLE ward should be full") && ok;
    ok = Expect(!admit_fail_icu.Ok(), "ICU ward should be full") && ok;

    hospital::core::LinkedList<hospital::domain::Ward> wards2;
    wards2.push_back(MakeWard("WARD-G-02", WardType::kGeneral, "INTERNAL"));
    wards2.push_back(MakeWard("WARD-G-03", WardType::kGeneral, "INTERNAL"));
    hospital::core::LinkedList<hospital::domain::Bed> beds2;
    beds2.push_back(MakeBed("G02-A", "WARD-G-02", WardType::kGeneral, BedStatus::kOccupied, "P000105"));
    beds2.push_back(MakeBed("G02-B", "WARD-G-02", WardType::kGeneral, BedStatus::kAvailable, ""));
    beds2.push_back(MakeBed("G03-A", "WARD-G-03", WardType::kGeneral, BedStatus::kOccupied, "P000106"));
    beds2.push_back(MakeBed("G03-B", "WARD-G-03", WardType::kGeneral, BedStatus::kOccupied, "P000107"));
    hospital::core::LinkedList<hospital::domain::InpatientRecord> records2;
    service.SetConsultations(&consultations);
    auto admit_success_general = service.Admit(MakeRequest("CONS-G3", "P000005", "INTERNAL", WardType::kGeneral), wards2, &beds2, &records2);
    ok = Expect(admit_success_general.Ok(), "GENERAL ward with one occupied bed should admit") && ok;
    ok = Expect(records2.size() == 1, "successful admit should create one inpatient record") && ok;
    ok = Expect(beds2[1].status == BedStatus::kOccupied, "successful admit should occupy available bed") && ok;
    ok = Expect(beds2[1].current_patient_id == "P000005", "occupied bed should point to admitted patient") && ok;

    return ok ? 0 : 1;
}
