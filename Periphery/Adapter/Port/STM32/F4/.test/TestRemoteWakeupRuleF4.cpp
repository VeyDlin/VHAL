#include <VHAL.h>
#include <Protocols/USB/.test/RemoteWakeupRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return RemoteWakeupRules::Run<ScriptedF4Adapter>("TestRemoteWakeupRuleF4");
}
