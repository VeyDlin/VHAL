#include <VHAL.h>
#include "SetFeatureRules.h"
#include "ScriptedFsdevAdapter.h"


// The G4 port needs SystemCoreClock for its delay loops (see TestAdapterRulesG4.cpp).
uint32 SystemCoreClock = 0;


int main() {
	return SetFeatureRules::Run<ScriptedFsdevAdapter>("TestSetFeatureRequestG4");
}
