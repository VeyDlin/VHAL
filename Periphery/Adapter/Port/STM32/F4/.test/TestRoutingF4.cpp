#include <VHAL.h>
#include <Protocols/Usb/.test/RoutingRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return RoutingRules::Run<ScriptedF4Adapter>("TestRoutingF4");
}
