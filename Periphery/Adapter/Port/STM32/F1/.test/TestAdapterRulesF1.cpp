#include <VHAL.h>
#include "ScriptedF1Adapter.h"
#include <Protocols/USB/.test/AdapterRules.h>


// The fixture of the F1 port: the adapter, the endpoints the hardware has, and what the port does not support. Each false trait states
// the reason; the rules it guards are skipped on this port, and the rest run.
struct F1Fixture {
	using Adapter = ScriptedF1Adapter;
	static constexpr uint8 HardwareEndpointCount = SimFsdevF1Family::HardwareEndpointCount;
	// The fsdev ERR flag of ISTR is one bit for every bus error (RM0008 section 23.5.1, USB_ISTR), so the port cannot tell a CRC error
	// from the rest and reports Unknown. The CRC rule is not run on this port.
	static constexpr bool ScriptsBusErrors = false;
	// The packet memory budget rules of AdapterMemoryRules.h are written for the 1024 bytes of the G4 packet memory, with byte counts
	// that come from it. The F1 has 512 bytes, so those rules do not apply: the isochronous and double-buffer budget rules are skipped,
	// and the 512-byte budget is checked in TestUsbF1Port.cpp (TestPacketMemoryBudget). The isochronous model of the F1 is the
	// G4 port's code, so it is not tested here on its own budget.
	static constexpr bool SupportsIsochronous = false;
	static constexpr bool SupportsDoubleBuffer = false;
	static constexpr bool SharesNumberRegister = true;
	static constexpr bool HasHighestEndpointTable = true;
	// A second RemoteWakeup() during the signalling returns notReady, as on the G4 port (USBFsdevF1.h, RemoteWakeup()).
	static constexpr bool RefusesRepeatedWakeup = true;
	static constexpr bool ControlToggleVisible = true;
};


// WaitMicroseconds() of the port multiplies SystemCoreClock. Zero makes its delay loops empty on the PC.
uint32 SystemCoreClock = 0;


int main() {
	return AdapterRules::Run<F1Fixture>("TestAdapterRulesF1");
}
