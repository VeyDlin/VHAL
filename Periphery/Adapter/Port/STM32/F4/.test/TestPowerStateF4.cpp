#include <VHAL.h>
#include <Protocols/Usb/.test/PowerStateRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return PowerStateRules::Run<ScriptedF4Adapter>("TestPowerStateF4");
}
