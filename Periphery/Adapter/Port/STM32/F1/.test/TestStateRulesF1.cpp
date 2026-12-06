#include <VHAL.h>
#include "ScriptedF1Adapter.h"
#include <Protocols/USB/.test/StateRules.h>


// The F1 port needs SystemCoreClock for its delay loops (see TestAdapterRulesF1.cpp).
uint32 SystemCoreClock = 0;


int main() {
	return StateRules::Run<ScriptedF1Adapter>("TestStateRulesF1");
}
