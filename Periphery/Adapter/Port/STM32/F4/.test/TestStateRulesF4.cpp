#include <VHAL.h>
#include <Drivers/Interface/USB/.test/StateRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return StateRules::Run<ScriptedF4Adapter>("TestStateRulesF4");
}
