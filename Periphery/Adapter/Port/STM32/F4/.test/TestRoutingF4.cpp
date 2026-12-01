#include <VHAL.h>
#include <Drivers/Interface/USB/.test/RoutingRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return RoutingRules::Run<ScriptedF4Adapter>("TestRoutingF4");
}
