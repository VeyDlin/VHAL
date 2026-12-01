#include <VHAL.h>
#include "AdapterRules.h"
#include "ScriptedFsdevAdapter.h"


// The fixture of the G4 port: the adapter, the endpoints the hardware has, and what the port does not support. Each false trait states
// the reason; the rules it guards are skipped on this port, and the rest run.
struct G4Fixture {
	using Adapter = ScriptedFsdevAdapter;
	static constexpr uint8 HardwareEndpointCount = SimFsdevFamily::HardwareEndpointCount;
	// The fsdev ERR flag of ISTR is one bit for every bus error (RM0440, USB chapter), so the port cannot tell a CRC error from the rest and
	// reports Unknown. The CRC rule is not run on this port.
	static constexpr bool ScriptsBusErrors = false;
	static constexpr bool SupportsIsochronous = true;
	static constexpr bool SupportsDoubleBuffer = true;
	static constexpr bool SharesNumberRegister = true;
	static constexpr bool HasHighestEndpointTable = true;
	// A second RemoteWakeup() during the signalling returns notReady (USBFsdev.h, RemoteWakeup(): resumeTicksLeft != 0).
	static constexpr bool RefusesRepeatedWakeup = true;
	static constexpr bool ControlToggleVisible = true;
};


// WaitMicroseconds() of the port multiplies SystemCoreClock. Zero makes its delay loops empty on the PC. The declaration in
// System/System.h gives it C linkage, and this definition keeps that linkage.
uint32 SystemCoreClock = 0;


int main() {
	return AdapterRules::Run<G4Fixture>("TestAdapterRulesG4");
}
