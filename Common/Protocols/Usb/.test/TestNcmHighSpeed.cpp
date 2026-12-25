#include <VHAL.h>
#include "NcmTestDevices.h"
#include "SimAssert.h"
#include "SimHost.h"
#include "SimUsbDeviceAdapter.h"
#include <Protocols/Usb/Class/Cdc/NcmFunction.h>
#include <Protocols/Usb/Device/UsbDevice.h>
#include <array>
#include <cstddef>
#include <span>


// The CDC-NCM function on the device with HighSpeed(), on the scripted host. The high-speed configuration has 512-byte bulk endpoints and
// the notification interval 2^7 microframes (16 ms, USB 2.0 section 9.6.6). The adapter here enforces the rule of USB 2.0 section 5.8.3
// that the simulator leaves open: a bulk endpoint is 512 bytes at high speed and 64 bytes at full speed, and it records the packet size
// each endpoint was opened with. The descriptor bytes are written here by hand, from the explicit layout of TestNcmDescriptors.cpp and
// the rules of USB 2.0 section 9.6.
//
// The data path at high speed is not run here. Two 512-byte bulk endpoints and the notification endpoint need more packet memory than the
// simulator's 1 KB (the G431 fsdev model), so the high-speed blocks, frames and speed change are tested on the ESP32-P4 register model
// (Periphery/Adapter/Port/ESP32/.test/TestNcmHighSpeedP4.cpp). The full-speed data path runs here.
namespace {


// The explicit configuration at full speed (94 bytes): notification 0x83, bulk IN 0x81, bulk OUT 0x02, 64-byte bulk, 16 ms interval.
constexpr uint8 FullSpeedConfigurationBytes[94] = {
	0x09, 0x02, 0x5E, 0x00, 0x02, 0x01, 0x00, 0x80, 0x32,
	0x08, 0x0B, 0x00, 0x02, 0x02, 0x0D, 0x00, 0x00,
	0x09, 0x04, 0x00, 0x00, 0x01, 0x02, 0x0D, 0x00, 0x04,
	0x05, 0x24, 0x00, 0x10, 0x01,
	0x05, 0x24, 0x06, 0x00, 0x01,
	0x0D, 0x24, 0x0F, 0x05, 0x00, 0x00, 0x00, 0x00, 0xEA, 0x05, 0x00, 0x00, 0x00,
	0x06, 0x24, 0x1A, 0x00, 0x01, 0x21,
	0x07, 0x05, 0x83, 0x03, 0x10, 0x00, 0x10,
	0x09, 0x04, 0x01, 0x00, 0x00, 0x0A, 0x00, 0x01, 0x00,
	0x09, 0x04, 0x01, 0x01, 0x02, 0x0A, 0x00, 0x01, 0x00,
	0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00,
	0x07, 0x05, 0x02, 0x02, 0x40, 0x00, 0x00
};


// The same configuration at high speed: the bulk endpoints are 512 bytes, and the interrupt bInterval is 8, the exponent of 128
// microframes (2^(8-1)), which is the 16 ms of the full-speed form.
constexpr uint8 HighSpeedConfigurationBytes[94] = {
	0x09, 0x02, 0x5E, 0x00, 0x02, 0x01, 0x00, 0x80, 0x32,
	0x08, 0x0B, 0x00, 0x02, 0x02, 0x0D, 0x00, 0x00,
	0x09, 0x04, 0x00, 0x00, 0x01, 0x02, 0x0D, 0x00, 0x04,
	0x05, 0x24, 0x00, 0x10, 0x01,
	0x05, 0x24, 0x06, 0x00, 0x01,
	0x0D, 0x24, 0x0F, 0x05, 0x00, 0x00, 0x00, 0x00, 0xEA, 0x05, 0x00, 0x00, 0x00,
	0x06, 0x24, 0x1A, 0x00, 0x01, 0x21,
	0x07, 0x05, 0x83, 0x03, 0x10, 0x00, 0x08,
	0x09, 0x04, 0x01, 0x00, 0x00, 0x0A, 0x00, 0x01, 0x00,
	0x09, 0x04, 0x01, 0x01, 0x02, 0x0A, 0x00, 0x01, 0x00,
	0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0x00,
	0x07, 0x05, 0x02, 0x02, 0x00, 0x02, 0x00
};


// The device qualifier (USB 2.0 section 9.6.2): bcdUSB 2.00, the interface association class, one configuration.
constexpr uint8 QualifierBytes[10] = {
	0x0A, 0x06, 0x00, 0x02, 0xEF, 0x02, 0x01, 0x40, 0x01, 0x00
};


// CONNECTION_SPEED_CHANGE (NCM 1.0 section 6.3.2) at 12 000 000 bit/s, both directions, as the full-speed test of TestNcmDescriptors has it.
constexpr uint8 FullSpeedChangeBytes[16] = {
	0xA1, 0x2A, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00,
	0x00, 0x1B, 0xB7, 0x00,
	0x00, 0x1B, 0xB7, 0x00
};


// NETWORK_CONNECTION(1) (NCM 1.0 section 6.3.1).
constexpr uint8 ConnectedBytes[8] = {
	0xA1, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00
};


// The addresses of the explicit layout.
constexpr uint8 NotifyAddress = 0x83;
constexpr uint8 BulkInAddress = 0x81;
constexpr uint8 BulkOutAddress = 0x02;


// The scripted host's view of the adapter: a bulk endpoint must have the packet size of the speed of the last bus reset, and the size
// each endpoint was opened with is kept.
class HighSpeedRuleAdapter : public SimUsbDeviceAdapter {
public:
	ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		if (config.type == UsbEndpointType::Bulk) {
			uint16 required = BusSpeed() == UsbSpeed::High ? 512 : 64;
			if (config.maxPacketSize != required) {
				return ResultStatus::invalidParameter;
			}
		}

		ResultStatus status = SimUsbDeviceAdapter::OpenEndpoint(config);
		if (status == ResultStatus::ok) {
			openedPacketSize[config.address] = config.maxPacketSize;
		}

		return status;
	}


	// The packet size of the last endpoint opened on address, 0 when none was.
	uint16 OpenedPacketSize(uint8 address) const {
		return openedPacketSize[address];
	}


private:
	std::array<uint16, 256> openedPacketSize{};
};


// The scripted host and the device, with the high-speed set. Start() gives the MAC string and starts the device with highSpeed set, as
// the application does on a port that enumerates at high speed. Enumerate() resets the bus at the given speed and configures the device.
struct HighSpeedNcmFixture {
	HighSpeedRuleAdapter sim;
	NcmTest::Function function;
	std::array<UsbFunction*, 1> functions;
	UsbDevice device;


	HighSpeedNcmFixture()
		: function(NcmTest::HighSpeedUsb::Function(0)),
		  functions{ &function },
		  device(sim, NcmTest::HighSpeedUsb::Set, functions) {
	}


	ResultStatus Start() {
		ResultStatus status = device.SetRuntimeString(function.MacStringIndex(), NcmTest::MacDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		UsbDeviceAdapter::Parameters parameters;
		parameters.highSpeed = true;
		return device.Start(parameters);
	}


	void Enumerate(UsbSpeed speed) {
		sim.InjectBusReset(speed);
		SIM_EXPECT_EQ(SimHost::Control(sim, SimHost::MakeSetup(0x00, 5, 5, 0x0000, 0)), ResultStatus::ok);
		SIM_EXPECT_EQ(SimHost::Control(sim, SimHost::MakeSetup(0x00, 9, 1, 0x0000, 0)), ResultStatus::ok);
		SIM_EXPECT_EQ(device.GetState(), UsbDeviceState::Configured);
	}


	void Configure(UsbSpeed speed) {
		SIM_EXPECT_EQ(Start(), ResultStatus::ok);
		Enumerate(speed);
	}


	ResultStatus SelectAlternate(uint16 alternate) {
		return SimHost::Control(sim, SimHost::MakeSetup(0x01, 11, alternate, 0x0001, 0));
	}
};


// A frame of the given length with a pattern that depends on the seed, so a wrong byte or a shifted frame shows.
std::array<uint8, 1514> MakeFrame(uint32 length, uint32 seed) {
	std::array<uint8, 1514> frame = {};
	for (uint32 index = 0; index < length; index++) {
		frame[index] = static_cast<uint8>((seed * 31 + index * 7 + 3) & 0xFF);
	}

	return frame;
}


// An NTB of one datagram, written from NCM 1.0 section 3.2 and 3.3: the NTH16 at 0 (signature NCMH, header length 12, the sequence, the
// block length and the NDP index), the frame at 12, and the NDP16 at the first multiple of 4 after the frame (signature NCM0, length 16,
// one entry and the (0, 0) terminator). The expected bytes are built here, not with the function's builder.
struct ExpectedNtb {
	std::array<uint8, 2048> bytes = {};
	uint32 length = 0;
};


ExpectedNtb ExpectedNtbOf(std::span<const uint8> frame, uint16 sequence) {
	ExpectedNtb ntb;
	const uint32 frameLength = static_cast<uint32>(frame.size());
	const uint32 ndpIndex = (12 + frameLength + 3) / 4 * 4;
	ntb.length = ndpIndex + 16;
	std::array<uint8, 2048>& bytes = ntb.bytes;
	const uint8 header[12] = {
		0x4E, 0x43, 0x4D, 0x48,
		0x0C, 0x00,
		static_cast<uint8>(sequence & 0xFF), static_cast<uint8>(sequence >> 8),
		static_cast<uint8>(ntb.length & 0xFF), static_cast<uint8>(ntb.length >> 8),
		static_cast<uint8>(ndpIndex & 0xFF), static_cast<uint8>(ndpIndex >> 8)
	};
	for (std::size_t index = 0; index < 12; index++) {
		bytes[index] = header[index];
	}

	for (uint32 index = 0; index < frameLength; index++) {
		bytes[12 + index] = frame[index];
	}

	const uint8 ndp[16] = {
		0x4E, 0x43, 0x4D, 0x30,
		0x10, 0x00,
		0x00, 0x00,
		0x0C, 0x00,
		static_cast<uint8>(frameLength & 0xFF), static_cast<uint8>(frameLength >> 8),
		0x00, 0x00,
		0x00, 0x00
	};
	for (std::size_t index = 0; index < 16; index++) {
		bytes[ndpIndex + index] = ndp[index];
	}

	return ntb;
}


void ExpectDescriptor(HighSpeedNcmFixture& fixture, const UsbSetupBytes& setup, std::span<const uint8> expected) {
	std::array<uint8, 256> in = {};
	uint32 received = 0;
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, setup, std::span<const uint8>(), in, received), ResultStatus::ok);
	SIM_EXPECT_EQ(received, expected.size());
	if (received == expected.size()) {
		SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(in).first(received), expected));
	}
}


// Takes the armed IN transfer of the bulk IN endpoint and checks it against the expected NTB, byte for byte. A block that is a whole
// number of packets is followed by a zero-length packet, which the host's read takes in the same call, so the transfer is complete after.
void ExpectInNtb(HighSpeedNcmFixture& fixture, const ExpectedNtb& expected) {
	SIM_EXPECT(fixture.sim.HasArmedTransfer(BulkInAddress));
	std::array<uint8, 2048> in = {};
	uint32 received = 0;
	SIM_EXPECT_EQ(fixture.sim.HostIn(BulkInAddress, in, received), ResultStatus::ok);
	SIM_EXPECT_EQ(received, expected.length);
	if (received == expected.length) {
		for (uint32 index = 0; index < expected.length; index++) {
			SIM_EXPECT_EQ(in[index], expected.bytes[index]);
		}
	}

	SIM_EXPECT(!fixture.sim.HasArmedTransfer(BulkInAddress));
}


// The host sends one NTB on the bulk OUT endpoint: its packets of the packet size, and the zero-length packet after a whole number of
// packets (NCM 1.0 section 3.2.2). The device parses the block in Process().
void HostSendNtb(HighSpeedNcmFixture& fixture, const ExpectedNtb& ntb, uint32 packetSize) {
	SIM_EXPECT(fixture.sim.HasArmedTransfer(BulkOutAddress));
	SIM_EXPECT(fixture.sim.HostOut(BulkOutAddress, std::span<const uint8>(ntb.bytes).first(ntb.length)).IsOk());
	if (ntb.length % packetSize == 0) {
		SIM_EXPECT(fixture.sim.HostOut(BulkOutAddress, std::span<const uint8>()).IsOk());
	}

	fixture.device.Process();
}


// Takes the oldest received frame and checks its bytes against the expected frame.
void ExpectReceivedFrame(HighSpeedNcmFixture& fixture, std::span<const uint8> expected) {
	SIM_EXPECT_EQ(fixture.function.NextFrameLength(), expected.size());
	std::array<uint8, 1514> frame = {};
	SIM_EXPECT_EQ(fixture.function.ReceiveFrame(frame), expected.size());
	for (std::size_t index = 0; index < expected.size(); index++) {
		SIM_EXPECT_EQ(frame[index], expected[index]);
	}
}


// The descriptors of the device at high speed: the high-speed configuration, the full-speed one as the other-speed configuration, and
// the qualifier.
void TestDescriptorsAtHighSpeed() {
	HighSpeedNcmFixture fixture;
	SIM_EXPECT_EQ(fixture.Start(), ResultStatus::ok);
	fixture.sim.InjectBusReset(UsbSpeed::High);

	std::array<uint8, 94> otherSpeed = {};
	for (std::size_t index = 0; index < 94; index++) {
		otherSpeed[index] = FullSpeedConfigurationBytes[index];
	}

	otherSpeed[1] = 0x07;
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0200, 0x0000, 255), HighSpeedConfigurationBytes);
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0700, 0x0000, 255), otherSpeed);
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0600, 0x0000, 255), QualifierBytes);
}


// The descriptors of the same device at full speed: the explicit configuration, the high-speed one as the other-speed configuration,
// and the same qualifier.
void TestDescriptorsAtFullSpeed() {
	HighSpeedNcmFixture fixture;
	SIM_EXPECT_EQ(fixture.Start(), ResultStatus::ok);
	fixture.sim.InjectBusReset(UsbSpeed::Full);

	std::array<uint8, 94> otherSpeed = {};
	for (std::size_t index = 0; index < 94; index++) {
		otherSpeed[index] = HighSpeedConfigurationBytes[index];
	}

	otherSpeed[1] = 0x07;
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0200, 0x0000, 255), FullSpeedConfigurationBytes);
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0700, 0x0000, 255), otherSpeed);
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0600, 0x0000, 255), QualifierBytes);
}


// Enumeration at both speeds: the device is configured and reports no error.
void TestEnumerationAtBothSpeeds() {
	HighSpeedNcmFixture high;
	high.Configure(UsbSpeed::High);
	SIM_EXPECT_EQ(high.device.GetErrorCount(), 0);

	HighSpeedNcmFixture full;
	full.Configure(UsbSpeed::Full);
	SIM_EXPECT_EQ(full.device.GetErrorCount(), 0);
}


// The data interface at full speed opens its bulk pair with 64-byte packets, and the notification endpoint with its 16 bytes.
void TestAlternateOpensFullSpeedBulk() {
	HighSpeedNcmFixture fixture;
	fixture.Configure(UsbSpeed::Full);
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.sim.OpenedPacketSize(BulkInAddress), 64);
	SIM_EXPECT_EQ(fixture.sim.OpenedPacketSize(BulkOutAddress), 64);
	SIM_EXPECT_EQ(fixture.sim.OpenedPacketSize(NotifyAddress), 16);
}


// The link is reported at 12 Mbit/s at full speed: the speed change, then the connection.
void TestSpeedChangeReportsTheFullSpeedRate() {
	HighSpeedNcmFixture fixture;
	fixture.Configure(UsbSpeed::Full);
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);

	std::array<uint8, 16> notification = {};
	uint32 received = 0;
	SIM_EXPECT_EQ(fixture.sim.HostIn(NotifyAddress, notification, received), ResultStatus::ok);
	SIM_EXPECT_EQ(received, 16);
	if (received == 16) {
		SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(notification), FullSpeedChangeBytes));
	}

	std::array<uint8, 8> connected = {};
	SIM_EXPECT_EQ(fixture.sim.HostIn(NotifyAddress, connected, received), ResultStatus::ok);
	SIM_EXPECT_EQ(received, 8);
	if (received == 8) {
		SIM_EXPECT(SimHost::SameBytes(std::span<const uint8>(connected), ConnectedBytes));
	}
}


// Many frames each way at full speed: 200 round trips of one frame per NTB, with frame lengths from 14 to 1213 bytes, so the blocks are of
// every size up to the input limit. Each block is checked byte for byte, and the counters agree at the end.
void TestManyFramesEachWayAtFullSpeed() {
	HighSpeedNcmFixture fixture;
	fixture.Configure(UsbSpeed::Full);
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);

	constexpr uint32 Rounds = 200;
	for (uint32 round = 0; round < Rounds; round++) {
		const uint32 length = 14 + (round * 37) % 1200;
		std::array<uint8, 1514> frame = MakeFrame(length, round);
		std::span<const uint8> frameView = std::span<const uint8>(frame).first(length);
		SIM_EXPECT_EQ(fixture.function.SendFrame(frameView), ResultStatus::ok);
		fixture.device.Process();
		ExpectInNtb(fixture, ExpectedNtbOf(frameView, static_cast<uint16>(round)));

		std::array<uint8, 1514> hostFrame = MakeFrame(length, round + 1000);
		std::span<const uint8> hostView = std::span<const uint8>(hostFrame).first(length);
		HostSendNtb(fixture, ExpectedNtbOf(hostView, static_cast<uint16>(round)), 64);
		ExpectReceivedFrame(fixture, hostView);
	}

	NcmTest::Function::Counters counters = fixture.function.GetCounters();
	SIM_EXPECT_EQ(counters.framesSent, Rounds);
	SIM_EXPECT_EQ(counters.ntbsSent, Rounds);
	SIM_EXPECT_EQ(counters.framesReceived, Rounds);
	SIM_EXPECT_EQ(counters.ntbsReceived, Rounds);
	SIM_EXPECT_EQ(counters.framesDroppedSend, 0);
	SIM_EXPECT_EQ(counters.framesDroppedReceive, 0);
	SIM_EXPECT_EQ(counters.ntbsMalformed, 0);
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
}


// A bus reset that changes the speed: the configuration changes with it, and the data path opens with the packet size of the new speed.
// Full speed, with a 44-byte block (the NTB of a 14-byte frame, not a whole packet), then high speed again.
void TestResetChangesSpeed() {
	HighSpeedNcmFixture fixture;
	fixture.Configure(UsbSpeed::High);
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0200, 0x0000, 255), HighSpeedConfigurationBytes);

	fixture.Enumerate(UsbSpeed::Full);
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0200, 0x0000, 255), FullSpeedConfigurationBytes);
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.sim.OpenedPacketSize(BulkInAddress), 64);
	SIM_EXPECT_EQ(fixture.sim.OpenedPacketSize(BulkOutAddress), 64);

	std::array<uint8, 1514> frame = MakeFrame(14, 6);
	std::span<const uint8> view = std::span<const uint8>(frame).first(14);
	ExpectedNtb ntb = ExpectedNtbOf(view, 0);
	SIM_EXPECT_EQ(ntb.length, 44);
	SIM_EXPECT_EQ(fixture.function.SendFrame(view), ResultStatus::ok);
	fixture.device.Process();
	ExpectInNtb(fixture, ntb);

	fixture.Enumerate(UsbSpeed::High);
	ExpectDescriptor(fixture, SimHost::MakeSetup(0x80, 6, 0x0200, 0x0000, 255), HighSpeedConfigurationBytes);
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
}


}


int main() {
	TestDescriptorsAtHighSpeed();
	TestDescriptorsAtFullSpeed();
	TestEnumerationAtBothSpeeds();
	TestAlternateOpensFullSpeedBulk();
	TestSpeedChangeReportsTheFullSpeedRate();
	TestManyFramesEachWayAtFullSpeed();
	TestResetChangesSpeed();
	return SimTest::Finish("TestNcmHighSpeed");
}
