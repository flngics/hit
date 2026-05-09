#include "core/clock.h"

#include "core/time_utils.h"

namespace hospital::core {

using namespace std;

string ClockProvider::NowSecond() const {
    return BuildCurrentSecondTimestamp();
}

string ClockProvider::Today() const {
    return BuildCurrentSecondTimestamp().substr(0, 10);
}

TimeSlot ClockProvider::CurrentSlot() const {
    const string timestamp = BuildCurrentSecondTimestamp();
    if (timestamp.size() < 13) {
        return TimeSlot::kMorning;
    }
    const int hour = stoi(timestamp.substr(11, 2));
    return hour < 12 ? TimeSlot::kMorning : TimeSlot::kAfternoon;
}

}  // namespace hospital::core
