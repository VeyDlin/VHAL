#include <VHAL.h>
#include "ControlStageRules.h"
#include "ScriptedFsdevAdapter.h"


// The fixture of the G4 port: the scripted host of its fsdev register model. The rules are the same as the simulator's.
struct G4ControlStageFixture {
	using Adapter = ScriptedFsdevAdapter;
	// The fsdev DTOG_TX and DTOG_RX bits of endpoint 0 show the control data toggle (RM0440, USB_EPnR).
	static constexpr bool ControlToggleVisible = true;
	// The fsdev model arms the new stage in the SETUP itself.
	static constexpr bool DefersStageArm = false;
};


// The G4 port needs SystemCoreClock for its delay loops (see TestAdapterRulesG4.cpp).
uint32 SystemCoreClock = 0;


int main() {
	return ControlStageRules::Run<G4ControlStageFixture>("TestControlStagesG4");
}
