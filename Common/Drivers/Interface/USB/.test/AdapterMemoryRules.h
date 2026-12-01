#pragma once
#include "AdapterHelpers.h"


namespace AdapterRules {


template<typename Fixture>
void TestPacketMemory() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	USBDeviceAdapter::Parameters parameters;
	parameters.endpointCount = Fixture::HardwareEndpointCount;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	sim.InjectBusReset();

	// The buffer table (64 bytes) and endpoint 0 (two 64-byte buffers) take 192 of the 1024, which leaves 832 for the endpoints. Six
	// double-buffered 64-byte IN endpoints take 768 of them. The seventh needs 128 more and only 64 are left, so it is outOfMemory. The port
	// refuses it the same way: its second buffer finds no 64-byte block above the sixth endpoint's (FindPmaBlock()).
	for (uint8 number = 1; number <= 6; number++) {
		USBDeviceAdapter::EndpointConfig config = Bulk(USBEndpoint::MakeIn(number), 64);
		config.doubleBuffer = true;
		SIM_EXPECT_EQ(sim.OpenEndpoint(config), ResultStatus::ok);
	}

	USBDeviceAdapter::EndpointConfig seventh = Bulk(0x87, 64);
	seventh.doubleBuffer = true;
	SIM_EXPECT_EQ(sim.OpenEndpoint(seventh), ResultStatus::outOfMemory);
	SIM_EXPECT(sim.FindEndpoint(0x87) == nullptr);

	// The OUT on number 1 shares its register with the double-buffered IN, so the shared-number rule refuses it before packet
	// memory is looked at.
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x01, 64)), ResultStatus::invalidParameter);

	// Closing number 1 gives back 128 bytes, and the single-buffered OUT fits beside the other five.
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x81), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x01, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x81), ResultStatus::notExist);
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x00), ResultStatus::invalidParameter);
}


// The isochronous packet memory beside the buffer table and endpoint 0. An isochronous endpoint takes two blocks of its packet size, so 416 bytes
// take 2 * 416 = 832 for an IN endpoint, which is the whole budget: the port places them at 192 and 608. An OUT block is rounded to 32 bytes above
// 62, so a 417-byte OUT packet needs two blocks of 448, and the port refuses it with outOfMemory (TestIsoLargestPacketBesideEndpointZero() in
// TestFsdevPort.cpp). The adapter contract is the same on both.
template<typename Fixture>
void TestIsochronousPacketMemoryLimit() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	USBDeviceAdapter::Parameters parameters;
	parameters.endpointCount = Fixture::HardwareEndpointCount;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	sim.InjectBusReset();

	USBDeviceAdapter::EndpointConfig largest;
	largest.address = 0x81;
	largest.type = USBEndpointType::Isochronous;
	largest.maxPacketSize = 416;
	SIM_EXPECT_EQ(sim.OpenEndpoint(largest), ResultStatus::ok);
	SIM_EXPECT(sim.FindEndpoint(0x81) != nullptr);

	USBDeviceAdapter::EndpointConfig tooLarge = largest;
	tooLarge.address = 0x82;
	tooLarge.maxPacketSize = 417;
	SIM_EXPECT_EQ(sim.OpenEndpoint(tooLarge), ResultStatus::outOfMemory);
	SIM_EXPECT(sim.FindEndpoint(0x82) == nullptr);
	SIM_EXPECT(sim.FindEndpoint(0x81) != nullptr);
}


// The port places every block at a 4-byte boundary, so a block of 62 bytes takes 64 with its gap. Six isochronous IN endpoints of 62 bytes take two
// blocks each: the first at 192, 256, 320, 384, 448, 512, 576, 640, 704, 768, 832 and 896, and the last one ends at 958. A 44-byte endpoint then
// needs two blocks of 44: the first fits at 960, but the second would end at 1048, past the 1024 bytes. The port refuses it with outOfMemory, and
// so does the simulator. The sum of the sizes is 6 * 124 + 88 = 832, so a budget that only adds sizes would wrongly accept it. The same endpoint
// fits when only five of the 62-byte ones are open, so the refusal is the placement and not the size.
template<typename Fixture>
void TestIsochronousBlockAlignmentLimit() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	USBDeviceAdapter::Parameters parameters;
	parameters.endpointCount = Fixture::HardwareEndpointCount;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	sim.InjectBusReset();

	for (uint8 number = 1; number <= 6; number++) {
		USBDeviceAdapter::EndpointConfig config;
		config.address = USBEndpoint::MakeIn(number);
		config.type = USBEndpointType::Isochronous;
		config.maxPacketSize = 62;
		SIM_EXPECT_EQ(sim.OpenEndpoint(config), ResultStatus::ok);
	}

	USBDeviceAdapter::EndpointConfig fortyFour;
	fortyFour.address = 0x87;
	fortyFour.type = USBEndpointType::Isochronous;
	fortyFour.maxPacketSize = 44;
	SIM_EXPECT_EQ(sim.OpenEndpoint(fortyFour), ResultStatus::outOfMemory);
	SIM_EXPECT(sim.FindEndpoint(0x87) == nullptr);

	// Closing one of the 62-byte endpoints frees its two blocks, and the 44-byte endpoint then fits in the first gap that holds both.
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x86), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(fortyFour), ResultStatus::ok);
	SIM_EXPECT(sim.FindEndpoint(0x87) != nullptr);
}


// The buffer table covers the numbers 0 to the highest one set. With the numbers 0 to 2 (24 bytes), endpoint 0 ends at 152, and two 436-byte IN
// blocks fit, at 152 and 588. With the full table (64 bytes) endpoint 0 ends at 192, and the second block would end at 1064.
template<typename Fixture>
void TestHighestEndpointSizesTable() {
	using Sim = typename Fixture::Adapter;
	Sim small;
	StartSim<Fixture>(small, true, 2);
	SIM_EXPECT_EQ(small.OpenEndpoint(IsoEndpoint(0x81, 436)), ResultStatus::ok);

	Sim full;
	StartSim<Fixture>(full, false, 0);
	SIM_EXPECT_EQ(full.OpenEndpoint(IsoEndpoint(0x81, 436)), ResultStatus::outOfMemory);
	SIM_EXPECT(full.FindEndpoint(0x81) == nullptr);
}


// The call is refused for a number the hardware does not have, while connected, and while an endpoint is open even when detached. An endpoint
// above the highest number is invalidParameter.
template<typename Fixture>
void TestHighestEndpointCallRules() {
	using Sim = typename Fixture::Adapter;
	Sim tooHigh;
	SIM_EXPECT_EQ(tooHigh.SetHighestEndpointNumber(8), ResultStatus::invalidParameter);

	Sim started;
	StartSim<Fixture>(started, true, 2);
	SIM_EXPECT_EQ(started.SetHighestEndpointNumber(7), ResultStatus::busy);
	SIM_EXPECT_EQ(started.OpenEndpoint(Bulk(0x83, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(started.OpenEndpoint(Bulk(0x82, 64)), ResultStatus::ok);

	Sim detached;
	StartSim<Fixture>(detached, false, 0);
	SIM_EXPECT_EQ(detached.OpenEndpoint(Bulk(0x85, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(detached.Disconnect(), ResultStatus::ok);
	SIM_EXPECT_EQ(detached.SetHighestEndpointNumber(2), ResultStatus::busy);
}


// The table is sized when SetParameters() places endpoint 0, so a call after that waits for the next SetParameters(). Here the call asks for 7
// once endpoint 0 sits above a table of the numbers 0 to 2: endpoint 3 is still refused. The next SetParameters() applies 7, and endpoint 3 opens.
template<typename Fixture>
void TestHighestEndpointAppliesAtSetParameters() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	SIM_EXPECT_EQ(sim.SetHighestEndpointNumber(2), ResultStatus::ok);
	USBDeviceAdapter::Parameters parameters;
	parameters.endpointCount = Fixture::HardwareEndpointCount;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.SetHighestEndpointNumber(7), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x83, 64)), ResultStatus::invalidParameter);

	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x83, 64)), ResultStatus::ok);
}


// The IN blocks are their byte lengths: two 196-byte IN endpoints take 2 * 196 each, at 192 to 584 and 584 to 976. A third one does not fit.
template<typename Fixture>
void TestIsochronousInBlocksAreExact() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	StartSim<Fixture>(sim, false, 0);
	SIM_EXPECT_EQ(sim.OpenEndpoint(IsoEndpoint(0x81, 196)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(IsoEndpoint(0x83, 196)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(IsoEndpoint(0x85, 196)), ResultStatus::outOfMemory);
	SIM_EXPECT(sim.FindEndpoint(0x85) == nullptr);
}


// An OUT block is 224 bytes for a 196-byte packet, so an OUT endpoint of 196 bytes takes 2 * 224 = 448. Two of them, 896 bytes, do not fit beside
// the full table and endpoint 0.
// A 100-byte OUT endpoint takes 128-byte blocks, and it does fit after the first.
template<typename Fixture>
void TestIsochronousOutBlocksAreRounded() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	StartSim<Fixture>(sim, false, 0);
	SIM_EXPECT_EQ(sim.OpenEndpoint(IsoEndpoint(0x02, 196)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(IsoEndpoint(0x04, 196)), ResultStatus::outOfMemory);
	SIM_EXPECT_EQ(sim.OpenEndpoint(IsoEndpoint(0x04, 100)), ResultStatus::ok);
}


// The stereo pair, a 196-byte microphone and a 196-byte speaker, needs 24 + 128 + 392 + 448 = 992 bytes. The full table makes it 1032, so the
// speaker is refused there, and the table of the numbers 0 to 2 makes the pair fit.
template<typename Fixture>
void TestStereoPairFitsWithSmallTable() {
	using Sim = typename Fixture::Adapter;
	Sim small;
	StartSim<Fixture>(small, true, 2);
	SIM_EXPECT_EQ(small.OpenEndpoint(IsoEndpoint(0x81, 196)), ResultStatus::ok);
	SIM_EXPECT_EQ(small.OpenEndpoint(IsoEndpoint(0x02, 196)), ResultStatus::ok);

	Sim full;
	StartSim<Fixture>(full, false, 0);
	SIM_EXPECT_EQ(full.OpenEndpoint(IsoEndpoint(0x81, 196)), ResultStatus::ok);
	SIM_EXPECT_EQ(full.OpenEndpoint(IsoEndpoint(0x02, 196)), ResultStatus::outOfMemory);
}


}
