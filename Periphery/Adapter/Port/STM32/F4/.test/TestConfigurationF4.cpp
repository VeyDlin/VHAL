#include <VHAL.h>
#include <Protocols/USB/.test/ConfigurationRules.h>
#include "ScriptedF4Adapter.h"


int main() {
	return ConfigurationRules::Run<ScriptedF4Adapter>("TestConfigurationF4");
}
