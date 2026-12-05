#include <VHAL.h>
#include <Protocols/USB/.test/PowerStateRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return PowerStateRules::Run<ScriptedF4Adapter>("TestPowerStateF4");
}
