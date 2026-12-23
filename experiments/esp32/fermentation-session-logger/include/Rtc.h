#pragma once

#include <time.h>

// DS3231 facoltativo: tiene l'ora quando manca il Wi-Fi. Sempre in UTC.
bool rtcRead(time_t& out);  // false se manca o se ha perso l'ora
bool rtcWrite(time_t now);
