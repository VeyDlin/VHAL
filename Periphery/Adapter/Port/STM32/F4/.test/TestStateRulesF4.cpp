#include <VHAL.h>
#include <Protocols/Usb/.test/StateRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return StateRules::Run<ScriptedF4Adapter>("TestStateRulesF4");
}
