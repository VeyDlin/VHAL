#pragma once
#include "AdapterHelpers.h"


namespace AdapterRules {


template<typename Fixture>
void TestParameters() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::notReady);

	parameters.endpointCount = 0;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::notReady);

	parameters.endpointCount = Fixture::HardwareEndpointCount + 1;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::invalidParameter);

	parameters.endpointCount = Fixture::HardwareEndpointCount;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.GetParameters().endpointCount, Fixture::HardwareEndpointCount);

	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	SIM_EXPECT(sim.IsConnected());
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::busy);
}


template<typename Fixture>
void TestEndpointZeroAndBusReset() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	EventLog<Sim> log;
	Attach(sim, log);
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);

	SIM_EXPECT(sim.FindEndpoint(0x80) == nullptr);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, std::span<const uint8>(), false), ResultStatus::notExist);

	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::ok);
	sim.InjectBusReset(USBSpeed::Full);

	SIM_EXPECT_EQ(log.busResets, 1);
	SIM_EXPECT_EQ(sim.GetAddress(), 0);
	SIM_EXPECT(sim.FindEndpoint(0x81) == nullptr);
	SIM_EXPECT_EQ(MaxPacketSize(sim, 0x80), 64);
	SIM_EXPECT_EQ(MaxPacketSize(sim, 0x00), 64);
	SIM_EXPECT(sim.FindEndpoint(0x80)->type == USBEndpointType::Control);

	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(), false), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x80, std::span<const uint8>(), false), ResultStatus::ok);
	sim.InjectBusReset();
	SIM_EXPECT(!sim.HasArmedTransfer(0x80));
	SIM_EXPECT(!sim.HasArmedTransfer(0x81));
	SIM_EXPECT_EQ(log.completionCounts.count, 0);
}


template<typename Fixture>
void TestOpenRules() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::notReady);
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	sim.InjectBusReset();

	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x80, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x00, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x88, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x91, 64)), ResultStatus::invalidParameter);
	// Bits 5 and 6 are reserved too (USB 2.0 section 9.6.6), in both directions, not only bit 4.
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x21, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x41, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0xA1, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0xC1, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 10)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 0)), ResultStatus::invalidParameter);

	// Isochronous: up to 1023 bytes, and no doubleBuffer flag, because the port always gives an isochronous endpoint its two buffers.
	// Excluded where the port has no isochronous endpoints (Fixture::SupportsIsochronous).
	if constexpr (Fixture::SupportsIsochronous) {
		USBDeviceAdapter::EndpointConfig isochronous = Bulk(0x83, 64);
		isochronous.type = USBEndpointType::Isochronous;
		isochronous.maxPacketSize = 1024;
		SIM_EXPECT_EQ(sim.OpenEndpoint(isochronous), ResultStatus::invalidParameter);
		isochronous.maxPacketSize = 64;
		isochronous.doubleBuffer = true;
		SIM_EXPECT_EQ(sim.OpenEndpoint(isochronous), ResultStatus::invalidParameter);
		isochronous.doubleBuffer = false;
		SIM_EXPECT_EQ(sim.OpenEndpoint(isochronous), ResultStatus::ok);
		SIM_EXPECT(sim.IsDoubleBuffered(0x83));
	}

	USBDeviceAdapter::EndpointConfig interrupt = Bulk(0x82, 0);
	interrupt.type = USBEndpointType::Interrupt;
	SIM_EXPECT_EQ(sim.OpenEndpoint(interrupt), ResultStatus::invalidParameter);
	interrupt.maxPacketSize = 65;
	SIM_EXPECT_EQ(sim.OpenEndpoint(interrupt), ResultStatus::invalidParameter);
	interrupt.maxPacketSize = 64;
	SIM_EXPECT_EQ(sim.OpenEndpoint(interrupt), ResultStatus::ok);

	USBDeviceAdapter::EndpointConfig doubleInterrupt = Bulk(0x83, 8);
	doubleInterrupt.type = USBEndpointType::Interrupt;
	doubleInterrupt.doubleBuffer = true;
	SIM_EXPECT_EQ(sim.OpenEndpoint(doubleInterrupt), ResultStatus::invalidParameter);

	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 32)), ResultStatus::ok);
	SIM_EXPECT_EQ(MaxPacketSize(sim, 0x81), 32);
}


// The fsdev rule for the two directions of one number, which share an endpoint register (see SimUSBDeviceAdapter::OpenEndpoint).
// Double buffering needs the number to itself. A single open beside a double-buffered direction is a conflict the caller made.
template<typename Fixture>
void TestSharedNumberRules() {
	using Sim = typename Fixture::Adapter;
	Sim sim;
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::ok);
	sim.InjectBusReset();

	// Both directions single-buffered: the pair opens. A double request for either one is refused as a capability, and the
	// refusal leaves the open endpoints as they were.
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x01, 64)), ResultStatus::ok);
	SIM_EXPECT(!sim.IsDoubleBuffered(0x81));
	SIM_EXPECT(!sim.IsDoubleBuffered(0x01));
	SIM_EXPECT_EQ(sim.OpenEndpoint(DoubleBulk(0x81, 64)), ResultStatus::notSupported);
	SIM_EXPECT_EQ(sim.OpenEndpoint(DoubleBulk(0x01, 64)), ResultStatus::notSupported);
	SIM_EXPECT(!sim.IsDoubleBuffered(0x81));
	SIM_EXPECT(!sim.IsDoubleBuffered(0x01));
	SIM_EXPECT(sim.FindEndpoint(0x81) != nullptr);
	SIM_EXPECT(sim.FindEndpoint(0x01) != nullptr);

	// The type bits are shared as well: an interrupt OUT beside a bulk IN is a mismatch.
	USBDeviceAdapter::EndpointConfig interruptOut = Bulk(0x01, 8);
	interruptOut.type = USBEndpointType::Interrupt;
	SIM_EXPECT_EQ(sim.OpenEndpoint(interruptOut), ResultStatus::invalidParameter);
	SIM_EXPECT(!sim.IsDoubleBuffered(0x01));

	// Closing the OUT direction frees the number, so the IN can take double buffering. Then the OUT is a conflict again.
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x01), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(DoubleBulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT(sim.IsDoubleBuffered(0x81));
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x01, 64)), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(sim.OpenEndpoint(DoubleBulk(0x01, 64)), ResultStatus::notSupported);
	SIM_EXPECT(sim.FindEndpoint(0x01) == nullptr);
	SIM_EXPECT(sim.IsDoubleBuffered(0x81));

	// Another number is independent: a double-buffered OUT on 0x02 is granted beside the double-buffered 0x81.
	SIM_EXPECT_EQ(sim.OpenEndpoint(DoubleBulk(0x02, 64)), ResultStatus::ok);
	SIM_EXPECT(sim.IsDoubleBuffered(0x02));
	SIM_EXPECT(sim.IsDoubleBuffered(0x81));

	// A single IN reopen on a double-buffered number drops the double buffering when nothing else holds the number.
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x02), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT(!sim.IsDoubleBuffered(0x81));
	SIM_EXPECT_EQ(sim.OpenEndpoint(Bulk(0x01, 64)), ResultStatus::ok);
	SIM_EXPECT(!sim.IsDoubleBuffered(0x01));
}


}
