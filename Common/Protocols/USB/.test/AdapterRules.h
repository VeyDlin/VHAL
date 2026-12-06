#pragma once
#include "AdapterHelpers.h"
#include "AdapterMemoryRules.h"
#include "AdapterOpenRules.h"
#include "AdapterSessionRules.h"
#include "AdapterStallSetupRules.h"
#include "AdapterTransferRules.h"


// The USBDeviceAdapter contract rules, written once and run on every port. The helpers are in AdapterHelpers.h, and the rules in the
// topic headers they include: open and endpoint numbers (AdapterOpenRules.h), packet memory and the isochronous and buffer-table
// limits (AdapterMemoryRules.h), transfers (AdapterTransferRules.h), stalls and SETUP (AdapterStallSetupRules.h), and close, suspend,
// frames and host requests (AdapterSessionRules.h).

namespace AdapterRules {


// The isochronous packet memory rules (TestIsochronousPacketMemoryLimit and the ones after it) are written for the 1024 bytes of the G4
// packet memory, with byte counts that come from that size. A fixture whose packet memory is another size declares
// `static constexpr bool SupportsIsochronousBudget = false;` and states why; its budget is then tested by its own tests. Every
// other fixture runs the rules, as before.
template<typename Fixture, typename = void>
struct IsochronousBudgetTrait {
	static constexpr bool value = true;
};


template<typename Fixture>
struct IsochronousBudgetTrait<Fixture, std::void_t<decltype(Fixture::SupportsIsochronousBudget)>> {
	static constexpr bool value = Fixture::SupportsIsochronousBudget;
};


// Runs every rule on the fixture. The name is the label of the test program's summary.
template<typename Fixture>
int Run(const char* testName) {
	TestParameters<Fixture>();
	TestEndpointZeroAndBusReset<Fixture>();
	TestOpenRules<Fixture>();
	// The rules below are excluded on a port whose hardware lacks the feature they test. Each trait states its reason in the fixture.
	if constexpr (Fixture::SharesNumberRegister) {
		TestSharedNumberRules<Fixture>();
	}
	if constexpr (Fixture::SupportsDoubleBuffer) {
		TestPacketMemory<Fixture>();
	}
	if constexpr (Fixture::SupportsIsochronous && IsochronousBudgetTrait<Fixture>::value) {
		TestIsochronousPacketMemoryLimit<Fixture>();
		TestIsochronousBlockAlignmentLimit<Fixture>();
	}
	if constexpr (Fixture::SupportsIsochronous && Fixture::HasHighestEndpointTable && IsochronousBudgetTrait<Fixture>::value) {
		TestHighestEndpointSizesTable<Fixture>();
	}
	if constexpr (Fixture::HasHighestEndpointTable) {
		TestHighestEndpointCallRules<Fixture>();
		TestHighestEndpointAppliesAtSetParameters<Fixture>();
	}
	if constexpr (Fixture::SupportsIsochronous && IsochronousBudgetTrait<Fixture>::value) {
		TestIsochronousInBlocksAreExact<Fixture>();
		TestIsochronousOutBlocksAreRounded<Fixture>();
		TestStereoPairFitsWithSmallTable<Fixture>();
	}
	TestTransferRules<Fixture>();
	TestZeroLengthPacketRule<Fixture>();
	TestOverrunDropsWholePacket<Fixture>();
	TestBufferFullAndZeroLengthPacket<Fixture>();
	TestShortOutPacketCompletes<Fixture>();
	TestStallRules<Fixture>();
	if constexpr (Fixture::SupportsIsochronous) {
		TestIsochronousHaltRules<Fixture>();
	}
	TestSetupRules<Fixture>();
	TestEp0StallAbandonsStageRules<Fixture>();
	TestCloseAbandonsTransfers<Fixture>();
	TestSuspendResumeAndFrames<Fixture>();
	TestHostRequestsUnarmedEndpoint<Fixture>();
	return SimTest::Finish(testName);
}


}
