#include <VHAL.h>
#include <Drivers/Interface/USB/.test/StallAndHaltRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return StallAndHaltRules::Run<ScriptedF4Adapter>("TestStallAndHaltF4");
}
