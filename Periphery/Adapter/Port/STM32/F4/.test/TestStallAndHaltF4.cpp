#include <VHAL.h>
#include <Protocols/USB/.test/StallAndHaltRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return StallAndHaltRules::Run<ScriptedF4Adapter>("TestStallAndHaltF4");
}
