#include <VHAL.h>
#include <Drivers/Interface/USB/.test/SetFeatureRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return SetFeatureRules::Run<ScriptedF4Adapter>("TestSetFeatureRequestF4");
}
