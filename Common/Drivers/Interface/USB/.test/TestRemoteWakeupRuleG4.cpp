#include <VHAL.h>
#include "RemoteWakeupRules.h"
#include "ScriptedFsdevAdapter.h"


// The G4 port needs SystemCoreClock for its delay loops (see TestAdapterRulesG4.cpp).
uint32 SystemCoreClock = 0;


int main() {
	return RemoteWakeupRules::Run<ScriptedFsdevAdapter>("TestRemoteWakeupRuleG4");
}
