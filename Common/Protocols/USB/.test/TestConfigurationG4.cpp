#include <VHAL.h>
#include "ConfigurationRules.h"
#include "ScriptedFsdevAdapter.h"


// The G4 port needs SystemCoreClock for its delay loops (see TestAdapterRulesG4.cpp).
uint32 SystemCoreClock = 0;


int main() {
	return ConfigurationRules::Run<ScriptedFsdevAdapter>("TestConfigurationG4");
}
