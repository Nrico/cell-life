#pragma once
#define WIFI_OFF 0
struct HostWiFi { void mode(int) {} void forceSleepBegin() {} };
extern HostWiFi WiFi;
