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
	if constexpr (Fixture::SupportsIsochronous) {
		TestIsochronousPacketMemoryLimit<Fixture>();
		TestIsochronousBlockAlignmentLimit<Fixture>();
	}
	if constexpr (Fixture::SupportsIsochronous && Fixture::HasHighestEndpointTable) {
		TestHighestEndpointSizesTable<Fixture>();
	}
	if constexpr (Fixture::HasHighestEndpointTable) {
		TestHighestEndpointCallRules<Fixture>();
		TestHighestEndpointAppliesAtSetParameters<Fixture>();
	}
	if constexpr (Fixture::SupportsIsochronous) {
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
