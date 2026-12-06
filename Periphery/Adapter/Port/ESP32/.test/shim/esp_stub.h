#pragma once
// Desktop stand-in helpers shared by the ESP-IDF Wi-Fi, event and netif shims. espStubCallLog records each call that changes what
// an adapter holds, with the handle it acts on. espStubFailCall names one call that fails once: the call's name, or
// "name:argument" for a call whose argument is an event base, as in "esp_event_handler_instance_register:IP_EVENT".
#include <string>
#include <vector>


inline std::vector<std::string> espStubCallLog;
inline std::string espStubFailCall;


inline void EspStubLog(const std::string& entry) {
	espStubCallLog.push_back(entry);
}


// Returns true once for the named call, then clears the failure.
inline bool EspStubFails(const std::string& call) {
	if (!espStubFailCall.empty() && espStubFailCall == call) {
		espStubFailCall.clear();
		return true;
	}

	return false;
}
