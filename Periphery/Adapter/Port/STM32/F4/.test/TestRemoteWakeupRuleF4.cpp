#include <VHAL.h>
#include <Protocols/Usb/.test/RemoteWakeupRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return RemoteWakeupRules::Run<ScriptedF4Adapter>("TestRemoteWakeupRuleF4");
}
