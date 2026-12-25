#include "SimDwc2P4Adapter.h"
#include <Protocols/Usb/Class/Cdc/NcmFunction.h>
#include <Protocols/Usb/Class/Cdc/UsbCdcNcmBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Usb/Descriptor/UsbHexStringDescriptor.h>
#include <Protocols/Usb/Device/UsbDevice.h>
#include <VhalCheck.h>
#include <array>
#include <cstdio>
#include <span>
#include <vector>


// The CDC-NCM function with the high-speed set, on the ESP32-P4 register model (SimDwc2P4Controller.h), through the device core. The
// host is the model's host side: SETUP tokens and the data stages of the control transfers, IN and OUT tokens on the bulk pair and the
// notification endpoint. The bulk endpoints of the high-speed device are 512 bytes, which the model checks in its packet size rule
// (USB 2.0 section 5.8.3), and the blocks are 512 and 1024 bytes with the zero-length packet the NCM 1.0 specification asks for.
// Every case runs on the slave adapter and on the buffer DMA adapter, the one the demo's board uses. The expected bytes are written here by
// hand.


namespace {


using NcmTestUsb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0002)
		.DeviceRelease(0x0100)
		.HighSpeed()
		.Manufacturer("Sim")
		.Product("NCM")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbCdcNcmBuilder().Name("Ethernet").NotificationIn(0x83).BulkIn(0x81).BulkOut(0x02)));
}>;


using NcmFunctionUnderTest = NcmFunction<2048, 2048, 4, 4>;


// The host's MAC address for the run-time string, as 26 bytes of string descriptor. Static, since the device keeps its span.
constexpr std::array<uint8, 6> MacBytes = { 0x02, 0x00, 0x00, 0xAB, 0xCD, 0xEF };


inline constexpr std::array<uint8, 26> MacDescriptor = []() {
	std::array<uint8, 26> descriptor{};
	MakeUsbHexStringDescriptor(MacBytes, descriptor);
	return descriptor;
}();


constexpr uint8 NotifyEndpoint = 3;
constexpr uint8 BulkInEndpoint = 1;
constexpr uint8 BulkOutEndpoint = 2;

const uint8 SetAddressSeven[UsbSetupBytes::Size] = { 0x00, 0x05, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00 };
const uint8 SetConfigurationOne[UsbSetupBytes::Size] = { 0x00, 0x09, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 };
const uint8 SetInterfaceOne[UsbSetupBytes::Size] = { 0x01, 0x0B, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00 };
const uint8 GetConfiguration[UsbSetupBytes::Size] = { 0x80, 0x06, 0x00, 0x02, 0x00, 0x00, 0xFF, 0x00 };


#define EXPECT(condition) VHAL_CHECK(condition)
#define EXPECT_EQ(actual, expected) VHAL_CHECK_EQ(actual, expected)


// Serves the port's interrupt while the model has a flag its mask lets through, as the vector would.
template<typename TAdapter>
void ServeAll(TAdapter& adapter) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	for (uint32 i = 0; i < 16 && sim.InterruptPending(); i++) {
		adapter.IrqHandler();
	}
}


// Starts each case from a power-up of the model and of the stubs, as the adapter cases do.
void ResetCase() {
	SimDwc2P4Controller::Current().Reset();
	SimDwc2P4Family::phyHandle = nullptr;
	espStubCallLog.clear();
	espStubFailCall.clear();
	usbPhyLastConfig = {};
	usbPhyLastCreated = nullptr;
	usbPhyLastDeleted = nullptr;
	espIntrLastSource = -1;
	espIntrLastFlags = 0;
	espIntrLastHandler = nullptr;
	espIntrLastArg = nullptr;
	espIntrLastCreated = nullptr;
	espIntrLastEnabled = nullptr;
	espIntrLastFreed = nullptr;
}


// One case: a device with the NCM function on the register model, not yet started.
template<typename TAdapter>
struct P4NcmCaseOf {
	TAdapter adapter;
	NcmFunctionUnderTest function;
	std::array<UsbFunction*, 1> functions;
	UsbDevice device;


	P4NcmCaseOf()
		: function(NcmTestUsb::Function(0)),
		  functions{ &function },
		  device(adapter, NcmTestUsb::Set, functions) {
	}


	// Gives the MAC string and starts the device on the port: high speed when asked, full speed on the high-speed PHY otherwise.
	void Start(bool highSpeed) {
		EXPECT_EQ(device.SetRuntimeString(function.MacStringIndex(), MacDescriptor), ResultStatus::ok);
		UsbDeviceAdapter::Parameters parameters;
		parameters.highSpeed = highSpeed;
		EXPECT_EQ(device.Start(parameters), ResultStatus::ok);
	}
};


// A control transfer with no data stage: the SETUP token, and the status stage, an IN token of no data.
template<typename TAdapter>
void ControlNoData(P4NcmCaseOf<TAdapter>& test, const uint8* setup) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	EXPECT(sim.HostSetup(std::span<const uint8, 8>(setup, 8)) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
	EXPECT(sim.HostIn(0) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
}


// A control transfer with an IN data stage: the SETUP token, the IN tokens until the data is in, and the status stage, an OUT token of no
// data. Returns the bytes the host received.
template<typename TAdapter>
std::vector<uint8> ControlIn(P4NcmCaseOf<TAdapter>& test, const uint8* setup) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	sim.hostReceived[0].clear();
	EXPECT(sim.HostSetup(std::span<const uint8, 8>(setup, 8)) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
	for (uint32 i = 0; i < 8; i++) {
		if (sim.HostIn(0) != SimDwc2P4Handshake::Ack) {
			break;
		}

		ServeAll(test.adapter);
	}

	EXPECT(sim.HostOut(0, std::span<const uint8>()) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
	return sim.hostReceived[0];
}


// Enumerates the device at the speed the model's bus reset gives (0 is high speed, 1 full speed on the high-speed PHY), and configures it.
template<typename TAdapter>
void Enumerate(P4NcmCaseOf<TAdapter>& test, uint32 enumeratedSpeed) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	sim.HostBusReset(enumeratedSpeed);
	ServeAll(test.adapter);
	ControlNoData(test, SetAddressSeven);
	sim.SetHostAddress(7);
	ControlNoData(test, SetConfigurationOne);
	EXPECT(test.device.GetState() == UsbDeviceState::Configured);
}


// The packet size the register model has in the control register of an IN or OUT endpoint (MPSIZ, 11 bits).
uint32 PacketSizeOf(bool input, uint32 endpoint) {
	const uint32 base = input ? SimDwc2P4Register::InBase : SimDwc2P4Register::OutBase;
	return SimDwc2P4Controller::Current().Peek(base + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl) & 0x7FFU;
}


// Host IN tokens on the bulk IN endpoint: returns how many were acknowledged. A block of N full packets and a zero-length packet is N + 1.
template<typename TAdapter>
uint32 DrainBulkIn(P4NcmCaseOf<TAdapter>& test, uint32 limit) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	uint32 acked = 0;
	for (uint32 i = 0; i < limit; i++) {
		if (sim.HostIn(BulkInEndpoint) == SimDwc2P4Handshake::Ack) {
			acked++;
		}

		ServeAll(test.adapter);
	}

	return acked;
}


// Sends one NTB on the bulk OUT endpoint: its packets of the packet size, and the zero-length packet after a whole number of packets.
template<typename TAdapter>
void HostSendBlock(P4NcmCaseOf<TAdapter>& test, std::span<const uint8> block, uint32 packetSize) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	for (std::size_t offset = 0; offset < block.size(); offset += packetSize) {
		const std::size_t length = block.size() - offset < packetSize ? block.size() - offset : packetSize;
		EXPECT(sim.HostOut(BulkOutEndpoint, block.subspan(offset, length)) == SimDwc2P4Handshake::Ack);
		ServeAll(test.adapter);
	}

	if (block.size() % packetSize == 0) {
		EXPECT(sim.HostOut(BulkOutEndpoint, std::span<const uint8>()) == SimDwc2P4Handshake::Ack);
		ServeAll(test.adapter);
	}

	test.device.Process();
}


// The OUT endpoint of a bus reset that found it armed is closed in two steps, as the port does it (UsbDwc2ESP.h): the global OUT NAK is
// requested, and when the core makes it effective the endpoint is disabled. The open of the next session waits for that disable. The
// register model makes the NAK effective when the host says so (HostGlobalNakEffective()), which is what the core does after a bus reset;
// the disable then completes at the next OUT token, which gets no answer. The open is applied with that completion, and the device
// re-arms the endpoint.
template<typename TAdapter>
void CompleteDeferredOpen(P4NcmCaseOf<TAdapter>& test) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	sim.HostGlobalNakEffective();
	ServeAll(test.adapter);
	EXPECT(sim.HostOut(BulkOutEndpoint, std::span<const uint8>()) == SimDwc2P4Handshake::None);
	ServeAll(test.adapter);
	test.device.Process();
}


// An NTB of one datagram, as NCM 1.0 section 3 writes it: the NTH16 (12 bytes), the frame at 12, and the NDP16 at the first multiple of 4
// after the frame, with one entry and the terminator. Returns the length in the block's count.
uint32 BuildOneFrameBlock(std::span<const uint8> frame, uint16 sequence, std::array<uint8, 2048>& block) {
	const uint32 frameLength = static_cast<uint32>(frame.size());
	const uint32 ndpIndex = (12 + frameLength + 3) / 4 * 4;
	const uint32 length = ndpIndex + 16;
	const uint8 header[12] = {
		0x4E, 0x43, 0x4D, 0x48,
		0x0C, 0x00,
		static_cast<uint8>(sequence & 0xFF), static_cast<uint8>(sequence >> 8),
		static_cast<uint8>(length & 0xFF), static_cast<uint8>(length >> 8),
		static_cast<uint8>(ndpIndex & 0xFF), static_cast<uint8>(ndpIndex >> 8)
	};
	for (std::size_t index = 0; index < 12; index++) {
		block[index] = header[index];
	}

	for (uint32 index = 0; index < frameLength; index++) {
		block[12 + index] = frame[index];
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
		block[ndpIndex + index] = ndp[index];
	}

	return length;
}


// A frame with a pattern that depends on the seed.
std::array<uint8, 1514> MakeFrame(uint32 length, uint32 seed) {
	std::array<uint8, 1514> frame = {};
	for (uint32 index = 0; index < length; index++) {
		frame[index] = static_cast<uint8>((seed * 31 + index * 7 + 3) & 0xFF);
	}

	return frame;
}


// The notifications of the data path, read by the host's IN tokens: CONNECTION_SPEED_CHANGE with both rates set to bitRate (NCM 1.0 section
// 6.3.2), then NETWORK_CONNECTION(1) (section 6.3.1). The rates are little-endian 32-bit fields at 8 and 12.
template<typename TAdapter>
void ExpectNotifications(P4NcmCaseOf<TAdapter>& test, uint32 bitRate) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	sim.hostReceived[NotifyEndpoint].clear();
	EXPECT(sim.HostIn(NotifyEndpoint) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
	const std::vector<uint8> speed = sim.hostReceived[NotifyEndpoint];
	EXPECT_EQ(speed.size(), 16);
	if (speed.size() == 16) {
		EXPECT_EQ(speed[1], 0x2A);
		for (uint32 index = 0; index < 4; index++) {
			EXPECT_EQ(speed[8 + index], static_cast<uint8>((bitRate >> (8 * index)) & 0xFF));
			EXPECT_EQ(speed[12 + index], static_cast<uint8>((bitRate >> (8 * index)) & 0xFF));
		}
	}

	sim.hostReceived[NotifyEndpoint].clear();
	EXPECT(sim.HostIn(NotifyEndpoint) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
	const std::vector<uint8> connected = sim.hostReceived[NotifyEndpoint];
	EXPECT_EQ(connected.size(), 8);
	if (connected.size() == 8) {
		EXPECT_EQ(connected[1], 0x00);
		EXPECT_EQ(connected[2], 0x01);
	}
}


// High speed through the register model: the configuration the host reads has 512-byte bulk endpoints and the 16 ms interval of
// bInterval 8, and the bulk pair is opened with 512 bytes.
template<typename TAdapter>
void TestHighSpeedEnumerationAndPacketSizes() {
	ResetCase();
	P4NcmCaseOf<TAdapter> test;
	test.Start(true);
	Enumerate(test, 0);
	EXPECT(test.device.GetState() == UsbDeviceState::Configured);

	std::vector<uint8> configuration = ControlIn(test, GetConfiguration);
	EXPECT_EQ(configuration.size(), 94);
	if (configuration.size() == 94) {
		EXPECT_EQ(configuration[2], 0x5E);
		EXPECT_EQ(configuration[61], 0x08);
		EXPECT_EQ(configuration[84], 0x00);
		EXPECT_EQ(configuration[85], 0x02);
		EXPECT_EQ(configuration[91], 0x00);
		EXPECT_EQ(configuration[92], 0x02);
	}

	ControlNoData(test, SetInterfaceOne);
	EXPECT_EQ(PacketSizeOf(true, BulkInEndpoint), 512);
	EXPECT_EQ(PacketSizeOf(false, BulkOutEndpoint), 512);
	EXPECT_EQ(PacketSizeOf(true, NotifyEndpoint), 16);
	ExpectNotifications(test, 480000000);
	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// A 512-byte block each way, with the zero-length packet: the device sends 512 bytes and then a zero-length packet, which the host takes
// as two acknowledged IN tokens. The host's 512-byte block waits for its zero-length packet before the device parses it.
template<typename TAdapter>
void TestHighSpeedBlockOf512BothWays() {
	ResetCase();
	P4NcmCaseOf<TAdapter> test;
	test.Start(true);
	Enumerate(test, 0);
	ControlNoData(test, SetInterfaceOne);
	ExpectNotifications(test, 480000000);

	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	std::array<uint8, 1514> frame = MakeFrame(484, 1);
	std::array<uint8, 2048> block = {};
	EXPECT_EQ(BuildOneFrameBlock(std::span<const uint8>(frame).first(484), 0, block), 512);
	sim.hostReceived[BulkInEndpoint].clear();
	EXPECT_EQ(test.function.SendFrame(std::span<const uint8>(frame).first(484)), ResultStatus::ok);
	test.device.Process();
	EXPECT_EQ(DrainBulkIn(test, 4), 2);
	EXPECT_EQ(sim.hostReceived[BulkInEndpoint].size(), 512);
	if (sim.hostReceived[BulkInEndpoint].size() == 512) {
		for (std::size_t index = 0; index < 512; index++) {
			EXPECT_EQ(sim.hostReceived[BulkInEndpoint][index], block[index]);
		}
	}

	std::array<uint8, 1514> hostFrame = MakeFrame(484, 2);
	std::array<uint8, 2048> hostBlock = {};
	BuildOneFrameBlock(std::span<const uint8>(hostFrame).first(484), 0, hostBlock);
	EXPECT(sim.HostOut(BulkOutEndpoint, std::span<const uint8>(hostBlock).first(512)) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
	test.device.Process();
	EXPECT_EQ(test.function.NextFrameLength(), 0);
	EXPECT(sim.HostOut(BulkOutEndpoint, std::span<const uint8>()) == SimDwc2P4Handshake::Ack);
	ServeAll(test.adapter);
	test.device.Process();
	EXPECT_EQ(test.function.NextFrameLength(), 484);
	std::array<uint8, 1514> received = {};
	EXPECT_EQ(test.function.ReceiveFrame(received), 484);
	for (std::size_t index = 0; index < 484; index++) {
		EXPECT_EQ(received[index], hostFrame[index]);
	}

	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// A 1024-byte block each way: two full packets and the zero-length packet, three acknowledged IN tokens.
template<typename TAdapter>
void TestHighSpeedBlockOf1024BothWays() {
	ResetCase();
	P4NcmCaseOf<TAdapter> test;
	test.Start(true);
	Enumerate(test, 0);
	ControlNoData(test, SetInterfaceOne);
	ExpectNotifications(test, 480000000);

	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	std::array<uint8, 1514> frame = MakeFrame(996, 3);
	std::array<uint8, 2048> block = {};
	EXPECT_EQ(BuildOneFrameBlock(std::span<const uint8>(frame).first(996), 0, block), 1024);
	sim.hostReceived[BulkInEndpoint].clear();
	EXPECT_EQ(test.function.SendFrame(std::span<const uint8>(frame).first(996)), ResultStatus::ok);
	test.device.Process();
	EXPECT_EQ(DrainBulkIn(test, 5), 3);
	EXPECT_EQ(sim.hostReceived[BulkInEndpoint].size(), 1024);
	if (sim.hostReceived[BulkInEndpoint].size() == 1024) {
		for (std::size_t index = 0; index < 1024; index++) {
			EXPECT_EQ(sim.hostReceived[BulkInEndpoint][index], block[index]);
		}
	}

	std::array<uint8, 1514> hostFrame = MakeFrame(996, 4);
	std::array<uint8, 2048> hostBlock = {};
	BuildOneFrameBlock(std::span<const uint8>(hostFrame).first(996), 0, hostBlock);
	HostSendBlock(test, std::span<const uint8>(hostBlock).first(1024), 512);
	EXPECT_EQ(test.function.NextFrameLength(), 996);
	std::array<uint8, 1514> received = {};
	EXPECT_EQ(test.function.ReceiveFrame(received), 996);
	for (std::size_t index = 0; index < 996; index++) {
		EXPECT_EQ(received[index], hostFrame[index]);
	}

	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// Full speed on the same device: the full-speed configuration with 64-byte bulk endpoints and the 16 ms interval, the bulk pair opened with
// 64 bytes, and a 44-byte NTB with no zero-length packet, since it is not a whole packet.
template<typename TAdapter>
void TestFullSpeedEnumerationAndPacketSizes() {
	ResetCase();
	P4NcmCaseOf<TAdapter> test;
	test.Start(true);
	Enumerate(test, 1);

	std::vector<uint8> configuration = ControlIn(test, GetConfiguration);
	EXPECT_EQ(configuration.size(), 94);
	if (configuration.size() == 94) {
		EXPECT_EQ(configuration[61], 0x10);
		EXPECT_EQ(configuration[84], 0x40);
		EXPECT_EQ(configuration[85], 0x00);
		EXPECT_EQ(configuration[91], 0x40);
		EXPECT_EQ(configuration[92], 0x00);
	}

	ControlNoData(test, SetInterfaceOne);
	EXPECT_EQ(PacketSizeOf(true, BulkInEndpoint), 64);
	EXPECT_EQ(PacketSizeOf(false, BulkOutEndpoint), 64);
	ExpectNotifications(test, 12000000);

	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	std::array<uint8, 1514> frame = MakeFrame(14, 5);
	EXPECT_EQ(test.function.SendFrame(std::span<const uint8>(frame).first(14)), ResultStatus::ok);
	test.device.Process();
	sim.hostReceived[BulkInEndpoint].clear();
	EXPECT_EQ(DrainBulkIn(test, 3), 1);
	EXPECT_EQ(sim.hostReceived[BulkInEndpoint].size(), 44);
	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// Many frames each way at high speed: 60 round trips of one frame per NTB, with frame lengths from 14 to 1213 bytes, so the blocks are of
// every size up to the input limit. Each block the host reads is checked byte for byte, and each block the device parses is checked
// frame by frame.
template<typename TAdapter>
void TestHighSpeedManyFramesEachWay() {
	ResetCase();
	P4NcmCaseOf<TAdapter> test;
	test.Start(true);
	Enumerate(test, 0);
	ControlNoData(test, SetInterfaceOne);
	ExpectNotifications(test, 480000000);

	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	constexpr uint32 Rounds = 60;
	for (uint32 round = 0; round < Rounds; round++) {
		const uint32 length = 14 + (round * 37) % 1200;
		std::array<uint8, 1514> frame = MakeFrame(length, round);
		std::span<const uint8> frameView = std::span<const uint8>(frame).first(length);
		std::array<uint8, 2048> block = {};
		const uint32 blockLength = BuildOneFrameBlock(frameView, static_cast<uint16>(round), block);
		sim.hostReceived[BulkInEndpoint].clear();
		EXPECT_EQ(test.function.SendFrame(frameView), ResultStatus::ok);
		test.device.Process();
		DrainBulkIn(test, 6);
		EXPECT_EQ(sim.hostReceived[BulkInEndpoint].size(), blockLength);
		if (sim.hostReceived[BulkInEndpoint].size() == blockLength) {
			for (uint32 index = 0; index < blockLength; index++) {
				EXPECT_EQ(sim.hostReceived[BulkInEndpoint][index], block[index]);
			}
		}

		std::array<uint8, 1514> hostFrame = MakeFrame(length, round + 1000);
		std::span<const uint8> hostView = std::span<const uint8>(hostFrame).first(length);
		std::array<uint8, 2048> hostBlock = {};
		const uint32 hostLength = BuildOneFrameBlock(hostView, static_cast<uint16>(round), hostBlock);
		HostSendBlock(test, std::span<const uint8>(hostBlock).first(hostLength), 512);
		EXPECT_EQ(test.function.NextFrameLength(), length);
		std::array<uint8, 1514> received = {};
		EXPECT_EQ(test.function.ReceiveFrame(received), length);
		for (uint32 index = 0; index < length; index++) {
			EXPECT_EQ(received[index], hostFrame[index]);
		}
	}

	NcmFunctionUnderTest::Counters counters = test.function.GetCounters();
	EXPECT_EQ(counters.framesSent, Rounds);
	EXPECT_EQ(counters.framesReceived, Rounds);
	EXPECT_EQ(counters.ntbsMalformed, 0);
	EXPECT_EQ(counters.framesDroppedSend, 0);
	EXPECT_EQ(counters.framesDroppedReceive, 0);
	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// A bus reset that changes the speed on the register model: high speed, then full speed on the high-speed PHY, then high speed again.
// Each enumeration opens the bulk pair with the packet size of its speed, and a block goes through at each.
template<typename TAdapter>
void TestHighSpeedResetChangesSpeed() {
	ResetCase();
	P4NcmCaseOf<TAdapter> test;
	test.Start(true);
	Enumerate(test, 0);
	ControlNoData(test, SetInterfaceOne);
	EXPECT_EQ(PacketSizeOf(true, BulkInEndpoint), 512);
	EXPECT_EQ(PacketSizeOf(false, BulkOutEndpoint), 512);

	Enumerate(test, 1);
	ControlNoData(test, SetInterfaceOne);
	CompleteDeferredOpen(test);
	EXPECT_EQ(PacketSizeOf(true, BulkInEndpoint), 64);
	EXPECT_EQ(PacketSizeOf(false, BulkOutEndpoint), 64);
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	std::array<uint8, 1514> shortFrame = MakeFrame(14, 6);
	std::array<uint8, 2048> shortBlock = {};
	EXPECT_EQ(BuildOneFrameBlock(std::span<const uint8>(shortFrame).first(14), 0, shortBlock), 44);
	sim.hostReceived[BulkInEndpoint].clear();
	EXPECT_EQ(test.function.SendFrame(std::span<const uint8>(shortFrame).first(14)), ResultStatus::ok);
	test.device.Process();
	EXPECT_EQ(DrainBulkIn(test, 3), 1);
	EXPECT_EQ(sim.hostReceived[BulkInEndpoint].size(), 44);

	Enumerate(test, 0);
	ControlNoData(test, SetInterfaceOne);
	CompleteDeferredOpen(test);
	EXPECT_EQ(PacketSizeOf(true, BulkInEndpoint), 512);
	EXPECT_EQ(PacketSizeOf(false, BulkOutEndpoint), 512);
	std::array<uint8, 1514> frame = MakeFrame(484, 7);
	std::array<uint8, 2048> block = {};
	EXPECT_EQ(BuildOneFrameBlock(std::span<const uint8>(frame).first(484), 0, block), 512);
	sim.hostReceived[BulkInEndpoint].clear();
	EXPECT_EQ(test.function.SendFrame(std::span<const uint8>(frame).first(484)), ResultStatus::ok);
	test.device.Process();
	EXPECT_EQ(DrainBulkIn(test, 4), 2);
	EXPECT_EQ(sim.hostReceived[BulkInEndpoint].size(), 512);
	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// Runs one case from a power-up of the model, and reports it when a check failed or the model counted a rule error.
void RunCase(void (*testCase)(), const char* name) {
	const int before = VhalCheck::failCount;
	testCase();
	const SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	if (sim.errorCount != 0) {
		std::fprintf(stderr, "%s: the register model counted %u rule errors, the first: %s\n", name, static_cast<unsigned>(sim.errorCount), sim.firstError);
	}

	if (VhalCheck::failCount != before) {
		std::fprintf(stderr, "case failed: %s\n", name);
	}
}


}


int main() {
	RunCase(TestHighSpeedEnumerationAndPacketSizes<SimDwc2P4Adapter>, "TestHighSpeedEnumerationAndPacketSizes (slave)");
	RunCase(TestHighSpeedEnumerationAndPacketSizes<SimDwc2P4BufferDmaAdapter>, "TestHighSpeedEnumerationAndPacketSizes (buffer DMA)");
	RunCase(TestHighSpeedBlockOf512BothWays<SimDwc2P4Adapter>, "TestHighSpeedBlockOf512BothWays (slave)");
	RunCase(TestHighSpeedBlockOf512BothWays<SimDwc2P4BufferDmaAdapter>, "TestHighSpeedBlockOf512BothWays (buffer DMA)");
	RunCase(TestHighSpeedBlockOf1024BothWays<SimDwc2P4Adapter>, "TestHighSpeedBlockOf1024BothWays (slave)");
	RunCase(TestHighSpeedBlockOf1024BothWays<SimDwc2P4BufferDmaAdapter>, "TestHighSpeedBlockOf1024BothWays (buffer DMA)");
	RunCase(TestFullSpeedEnumerationAndPacketSizes<SimDwc2P4Adapter>, "TestFullSpeedEnumerationAndPacketSizes (slave)");
	RunCase(TestFullSpeedEnumerationAndPacketSizes<SimDwc2P4BufferDmaAdapter>, "TestFullSpeedEnumerationAndPacketSizes (buffer DMA)");
	RunCase(TestHighSpeedManyFramesEachWay<SimDwc2P4Adapter>, "TestHighSpeedManyFramesEachWay (slave)");
	RunCase(TestHighSpeedManyFramesEachWay<SimDwc2P4BufferDmaAdapter>, "TestHighSpeedManyFramesEachWay (buffer DMA)");
	RunCase(TestHighSpeedResetChangesSpeed<SimDwc2P4Adapter>, "TestHighSpeedResetChangesSpeed (slave)");
	RunCase(TestHighSpeedResetChangesSpeed<SimDwc2P4BufferDmaAdapter>, "TestHighSpeedResetChangesSpeed (buffer DMA)");
	return VhalCheck::Finish("TestNcmHighSpeedP4");
}
