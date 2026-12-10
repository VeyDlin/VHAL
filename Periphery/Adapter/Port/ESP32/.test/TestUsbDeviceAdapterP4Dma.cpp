#include <SimTick.h>
#include "SimDwc2P4Adapter.h"
#include <VhalCheck.h>
#include <cstdio>
#include <span>
#include <vector>


// Host tests of the buffer DMA family of the ESP32-P4 USB device adapter (USBDwc2FamilyP4BufferDma) on the register model of
// SimDwc2P4Controller.h, at full and at high speed. The core moves the packets to and from memory at the endpoint's DMA address, and the
// cache calls are recorded in the model. Each case starts from a power-up of the model and of the stubs, and a new adapter.


static_assert(SimDwc2P4BufferDmaFamily::BufferDma, "the buffer DMA family must set BufferDma");
static_assert(!SimDwc2P4Family::BufferDma, "the slave family must not set BufferDma");
static_assert(USBDwc2ESPBounce::Bytes(USBDwc2P4Limits::EndpointCount) == 7360, "the bounce store of the P4 is 192 + 7 x 2 x 512 bytes");


namespace {


uint32 setupCount = 0;
uint8 lastSetup[USBSetupBytes::Size] = {};
uint32 completeCount = 0;
uint8 lastCompleteAddress = 0;
uint32 lastCompleteBytes = 0;
uint32 dmaErrorCount = 0;
USBDeviceAdapter::Error lastDmaError = USBDeviceAdapter::Error::Crc;


#define EXPECT(condition) VHAL_CHECK(condition)
#define EXPECT_EQ(actual, expected) VHAL_CHECK_EQ(actual, expected)


void OnSetupCount(const USBSetupBytes& setup) {
	setupCount++;
	for (uint8 i = 0; i < USBSetupBytes::Size; i++) {
		lastSetup[i] = setup.bytes[i];
	}
}


void OnCompleteCount(uint8 address, uint32 byteCount) {
	completeCount++;
	lastCompleteAddress = address;
	lastCompleteBytes = byteCount;
}


void OnErrorCount(USBDeviceAdapter::Error error) {
	dmaErrorCount++;
	lastDmaError = error;
}


void BindDmaEvents(SimDwc2P4BufferDmaAdapter& adapter) {
	adapter.onSetup = Callback::Delegate<void(const USBSetupBytes& setup)>::Bind<&OnSetupCount>();
	adapter.onTransferComplete = Callback::Delegate<void(uint8 address, uint32 byteCount)>::Bind<&OnCompleteCount>();
	adapter.onError = Callback::Delegate<void(USBDeviceAdapter::Error error)>::Bind<&OnErrorCount>();
}


// Starts each case from a power-up of the model and of the stubs, the family's PHY handle, and the counters of this file.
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
	setupCount = 0;
	completeCount = 0;
	lastCompleteAddress = 0;
	lastCompleteBytes = 0;
	dmaErrorCount = 0;
	lastDmaError = USBDeviceAdapter::Error::Crc;
}


// Serves the port's interrupt while the model has a flag its mask lets through, as the vector would.
void ServeDma(SimDwc2P4BufferDmaAdapter& adapter) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	for (uint32 i = 0; i < 8 && sim.InterruptPending(); i++) {
		adapter.IrqHandler();
	}
}


// Connects the device and lets the host reset it at the given speed.
void Attach(SimDwc2P4BufferDmaAdapter& adapter, bool highSpeed) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	USBDeviceAdapter::Parameters parameters;
	parameters.highSpeed = highSpeed;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	sim.HostBusReset(highSpeed ? 0 : 1);
	ServeDma(adapter);
}


USBDeviceAdapter::EndpointConfig BulkConfig(uint8 address, uint16 size) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = address;
	config.type = USBEndpointType::Bulk;
	config.maxPacketSize = size;
	return config;
}


// Host IN tokens on an endpoint until its completion is reported. Returns the number of tokens that were acknowledged.
uint32 DrainIn(SimDwc2P4BufferDmaAdapter& adapter, uint32 endpoint, uint32 limit) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	uint32 acked = 0;
	const uint32 before = completeCount;
	for (uint32 i = 0; i < limit && completeCount == before; i++) {
		if (sim.HostIn(endpoint) == SimDwc2P4Handshake::Ack) {
			acked++;
		}

		ServeDma(adapter);
	}

	return acked;
}


// Host OUT tokens with the given packets, one per token, until the completion is reported. An empty span is one zero-length packet. Returns
// the number of tokens acknowledged.
uint32 DrainOut(SimDwc2P4BufferDmaAdapter& adapter, uint32 endpoint, std::span<const uint8> data, uint32 packetBytes) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	uint32 acked = 0;
	const uint32 before = completeCount;
	const std::size_t total = data.empty() ? 1 : data.size();
	for (std::size_t offset = 0; offset < total && completeCount == before; offset += packetBytes) {
		const std::size_t length = data.size() - offset < packetBytes ? data.size() - offset : packetBytes;
		if (sim.HostOut(endpoint, data.subspan(offset, length)) == SimDwc2P4Handshake::Ack) {
			acked++;
		}

		ServeDma(adapter);
	}

	return acked;
}


// The index of the first cache event of a kind on a host pointer, or -1 when there is none.
int64 CacheIndex(SimDwc2P4CacheEventKind kind, const void* pointer) {
	const std::vector<SimDwc2P4CacheEvent>& events = SimDwc2P4Controller::Current().cacheEvents;
	for (std::size_t i = 0; i < events.size(); i++) {
		if (events[i].kind == kind && events[i].pointer == reinterpret_cast<uintptr_t>(pointer)) {
			return static_cast<int64>(i);
		}
	}

	return -1;
}


// The number of arms of an endpoint's direction in the cache log.
uint32 ArmCount(SimDwc2P4CacheEventKind kind, uint32 endpoint) {
	const std::vector<SimDwc2P4CacheEvent>& events = SimDwc2P4Controller::Current().cacheEvents;
	uint32 count = 0;
	for (const SimDwc2P4CacheEvent& event : events) {
		if (event.kind == kind && event.endpoint == endpoint) {
			count++;
		}
	}

	return count;
}


// The DMA address register of an endpoint, read without side effects.
uint32 DmaRegisterOf(bool input, uint32 endpoint) {
	const uint32 base = input ? SimDwc2P4Register::InBase : SimDwc2P4Register::OutBase;
	return SimDwc2P4Controller::Current().Peek(base + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Dma);
}


// A descriptor request of the host (GET_DESCRIPTOR, device, 18 bytes), and the SET_ADDRESS and SET_CONFIGURATION requests.
const uint8 getDeviceDescriptor[USBSetupBytes::Size] = { 0x80, 0x06, 0x00, 0x01, 0x00, 0x00, 0x12, 0x00 };
const uint8 setAddressSeven[USBSetupBytes::Size] = { 0x00, 0x05, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00 };
const uint8 setConfigurationOne[USBSetupBytes::Size] = { 0x00, 0x09, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 };
const uint8 setLineCodingSeven[USBSetupBytes::Size] = { 0x21, 0x20, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00 };
const uint8 deviceDescriptor[18] = { 0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x34, 0x12, 0x78, 0x56, 0x00, 0x01, 0x01, 0x02, 0x03, 0x01 };


// The host sends a SETUP packet, and the port serves it.
void HostSetupAndServe(SimDwc2P4BufferDmaAdapter& adapter, const uint8* setup) {
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	EXPECT(sim.HostSetup(std::span<const uint8, 8>(setup, 8)) == SimDwc2P4Handshake::Ack);
	ServeDma(adapter);
}


void RunEnumeration(bool highSpeed) {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, highSpeed);

	// GET_DESCRIPTOR from constant data: the EP0 IN bounce carries the 18 bytes, and the status stage is an OUT packet of no data.
	HostSetupAndServe(adapter, getDeviceDescriptor);
	EXPECT_EQ(setupCount, 1);
	EXPECT(lastSetup[1] == 0x06);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>(deviceDescriptor), false) == ResultStatus::ok);
	EXPECT_EQ(DrainIn(adapter, 0, 4), 1);
	EXPECT_EQ(lastCompleteAddress, 0x80);
	EXPECT_EQ(lastCompleteBytes, 18);
	EXPECT(adapter.StartOutTransfer(0x00, std::span<uint8>()) == ResultStatus::ok);
	EXPECT_EQ(DrainOut(adapter, 0, std::span<const uint8>(), 64), 1);
	EXPECT_EQ(completeCount, 2);

	// SET_ADDRESS: the port keeps answering at 0 until the status stage, which is an IN packet of no data.
	HostSetupAndServe(adapter, setAddressSeven);
	EXPECT(lastSetup[1] == 0x05);
	EXPECT(adapter.SetAddress(7) == ResultStatus::ok);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>(), false) == ResultStatus::ok);
	EXPECT_EQ(DrainIn(adapter, 0, 4), 1);
	EXPECT_EQ(sim.MatchedAddress(), 7);

	// SET_CONFIGURATION, at the new address.
	sim.SetHostAddress(7);
	HostSetupAndServe(adapter, setConfigurationOne);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>(), false) == ResultStatus::ok);
	EXPECT_EQ(DrainIn(adapter, 0, 4), 1);
	EXPECT_EQ(setupCount, 3);
	EXPECT_EQ(dmaErrorCount, 0);
}


void TestDmaEnumerationFullSpeed() {
	RunEnumeration(false);
}


void TestDmaEnumerationHighSpeed() {
	RunEnumeration(true);
}


// The control OUT data stage of the case below. The stack arms it from the setup callback, as ST's setup handler does (the SETUP arm is
// re-armed after the callback, so a data stage armed later would find that arm enabled).
SimDwc2P4BufferDmaAdapter* controlAdapter = nullptr;
uint8* controlBuffer = nullptr;


void OnSetupArmDataStage(const USBSetupBytes& setup) {
	OnSetupCount(setup);
	if (controlAdapter != nullptr && controlBuffer != nullptr && setup.bytes[6] == 7 && (setup.bytes[0] & 0x80) == 0) {
		EXPECT(controlAdapter->StartOutTransfer(0x00, std::span<uint8>(controlBuffer, 7)) == ResultStatus::ok);
	}
}


// A control OUT data stage: the host sends 7 bytes to EP0 OUT, the bounce slot carries them, and the status stage is an IN packet of no data.
void TestDmaControlOutDataStage() {
	ResetCase();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	adapter.onSetup = Callback::Delegate<void(const USBSetupBytes& setup)>::Bind<&OnSetupArmDataStage>();
	uint8 buffer[7] = {};
	controlAdapter = &adapter;
	controlBuffer = buffer;
	Attach(adapter, true);

	HostSetupAndServe(adapter, setLineCodingSeven);
	EXPECT(lastSetup[6] == 7);
	const uint8 payload[7] = { 1, 2, 3, 4, 5, 6, 7 };
	EXPECT_EQ(DrainOut(adapter, 0, std::span<const uint8>(payload), 64), 1);
	controlAdapter = nullptr;
	controlBuffer = nullptr;
	EXPECT_EQ(lastCompleteAddress, 0x00);
	EXPECT_EQ(lastCompleteBytes, 7);
	bool same = true;
	for (uint8 i = 0; i < 7; i++) {
		same = same && buffer[i] == payload[i];
	}

	EXPECT(same);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>(), false) == ResultStatus::ok);
	EXPECT_EQ(DrainIn(adapter, 0, 4), 1);
	EXPECT_EQ(dmaErrorCount, 0);
	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// GET_DESCRIPTOR, its IN data, the zero-length status OUT that lands on the still-enabled SETUP arm, and then SET_ADDRESS. The board showed
// that the status packet leaves EPENA set on the setup arm, so the next SETUP must still go to the setup area and be decoded, and
// SET_ADDRESS must write DCFG.DAD. A port that parks the EP0 OUT address at its bounce slot decodes a stale SETUP here.
void TestDmaStatusStageThenSetAddress() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, false);

	HostSetupAndServe(adapter, getDeviceDescriptor);
	EXPECT_EQ(setupCount, 1);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>(deviceDescriptor), false) == ResultStatus::ok);
	EXPECT_EQ(DrainIn(adapter, 0, 4), 1);
	EXPECT(adapter.StartOutTransfer(0x00, std::span<uint8>()) == ResultStatus::ok);
	EXPECT_EQ(DrainOut(adapter, 0, std::span<const uint8>(), 64), 1);
	EXPECT_EQ(completeCount, 2);

	HostSetupAndServe(adapter, setAddressSeven);
	EXPECT_EQ(setupCount, 2);
	EXPECT(lastSetup[1] == 0x05);
	EXPECT(adapter.SetAddress(7) == ResultStatus::ok);
	EXPECT_EQ((sim.Peek(SimDwc2P4Register::Dcfg) & SimDwc2P4Bit::DcfgDad) >> 4, 7);
	EXPECT(adapter.StartInTransfer(0x80, std::span<const uint8>(), false) == ResultStatus::ok);
	EXPECT_EQ(DrainIn(adapter, 0, 4), 1);
	EXPECT_EQ(sim.MatchedAddress(), 7);
	EXPECT_EQ(dmaErrorCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// Back-to-back SETUP packets: each one is served, and the setup area holds the last one when the port reads it.
void TestDmaBackToBackSetup() {
	ResetCase();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, false);

	HostSetupAndServe(adapter, getDeviceDescriptor);
	HostSetupAndServe(adapter, setLineCodingSeven);
	EXPECT_EQ(setupCount, 2);
	EXPECT(lastSetup[1] == 0x20);
	EXPECT(lastSetup[6] == 7);
	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// Bulk IN from an aligned span: the core reads the span, the span is written back once before the arm, and the completion comes at the last
// packet. With a zero-length packet asked for (a whole number of packets), the zero-length packet is armed after the completion of the data.
void RunBulkInZeroCopy(bool highSpeed, bool zeroLength) {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, highSpeed);
	const uint16 size = highSpeed ? 512 : 64;
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x81, size)) == ResultStatus::ok);

	alignas(64) uint8 data[1024] = {};
	for (uint32 i = 0; i < sizeof(data); i++) {
		data[i] = static_cast<uint8>(i * 3 + 1);
	}

	EXPECT(adapter.StartInTransfer(0x81, std::span<const uint8>(data), zeroLength) == ResultStatus::ok);
	const uint32 dataPackets = sizeof(data) / size;
	const uint32 expectedTokens = zeroLength ? dataPackets + 1 : dataPackets;
	EXPECT_EQ(DrainIn(adapter, 1, 64), expectedTokens);
	EXPECT_EQ(completeCount, 1);
	EXPECT_EQ(lastCompleteAddress, 0x81);
	EXPECT_EQ(lastCompleteBytes, sizeof(data));

	bool same = sim.hostReceived[1].size() == sizeof(data);
	for (uint32 i = 0; same && i < sizeof(data); i++) {
		same = sim.hostReceived[1][i] == data[i];
	}

	EXPECT(same);
	// One write-back of the span, before its arm (the cache is synced before the core reads the buffer).
	const int64 writeBack = CacheIndex(SimDwc2P4CacheEventKind::WriteBack, data);
	const int64 arm = CacheIndex(SimDwc2P4CacheEventKind::ArmIn, data);
	EXPECT(writeBack >= 0);
	EXPECT(arm > writeBack);
	EXPECT_EQ(ArmCount(SimDwc2P4CacheEventKind::ArmIn, 1), zeroLength ? 2 : 1);
	EXPECT_EQ(dmaErrorCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestDmaBulkInZeroCopyFullSpeed() {
	RunBulkInZeroCopy(false, false);
}


void TestDmaBulkInZeroCopyHighSpeed() {
	RunBulkInZeroCopy(true, false);
}


void TestDmaBulkInWholePacketsWithZeroLengthPacket() {
	RunBulkInZeroCopy(true, true);
}


void TestDmaBulkInZeroLengthPacketFullSpeed() {
	RunBulkInZeroCopy(false, true);
}


// Bulk IN from an unaligned span: the span does not qualify, so each packet is copied into the endpoint's bounce slot and armed on its own.
void TestDmaBulkInUnalignedSpanUsesTheBounce() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, false);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x81, 64)) == ResultStatus::ok);

	alignas(64) uint8 backing[512] = {};
	for (uint32 i = 0; i < sizeof(backing); i++) {
		backing[i] = static_cast<uint8>(i * 5 + 2);
	}

	const std::span<const uint8> span(backing + 1, 300);
	EXPECT(adapter.StartInTransfer(0x81, span, false) == ResultStatus::ok);
	EXPECT_EQ(DrainIn(adapter, 1, 16), 5);
	EXPECT_EQ(lastCompleteBytes, 300);
	EXPECT_EQ(ArmCount(SimDwc2P4CacheEventKind::ArmIn, 1), 5);
	EXPECT_EQ(CacheIndex(SimDwc2P4CacheEventKind::WriteBack, backing + 1), -1);
	bool same = sim.hostReceived[1].size() == 300;
	for (uint32 i = 0; same && i < 300; i++) {
		same = sim.hostReceived[1][i] == backing[i + 1];
	}

	EXPECT(same);
	EXPECT_EQ(dmaErrorCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// Bulk OUT into an aligned span: the core writes the packets into the span, the span is written back before the arm and invalidated after
// the completion, and the received length comes from the transfer size left.
void TestDmaBulkOutZeroCopyFullPacketsAndShortPacket() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, true);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x01, 512)) == ResultStatus::ok);

	alignas(64) uint8 packetSource[1024] = {};
	for (uint32 i = 0; i < sizeof(packetSource); i++) {
		packetSource[i] = static_cast<uint8>(i * 7 + 3);
	}

	// Full: two full packets end the transfer of 1024 bytes.
	alignas(64) uint8 full[1024] = {};
	EXPECT(adapter.StartOutTransfer(0x01, std::span<uint8>(full)) == ResultStatus::ok);
	EXPECT_EQ(DrainOut(adapter, 1, std::span<const uint8>(packetSource, 1024), 512), 2);
	EXPECT_EQ(completeCount, 1);
	EXPECT_EQ(lastCompleteBytes, 1024);
	bool same = true;
	for (uint32 i = 0; i < 1024; i++) {
		same = same && full[i] == packetSource[i];
	}

	EXPECT(same);
	const int64 writeBack = CacheIndex(SimDwc2P4CacheEventKind::WriteBack, full);
	const int64 arm = CacheIndex(SimDwc2P4CacheEventKind::ArmOut, full);
	const int64 invalidate = CacheIndex(SimDwc2P4CacheEventKind::Invalidate, full);
	EXPECT(writeBack >= 0 && arm > writeBack);
	EXPECT(invalidate > arm);

	// Short: a 100-byte packet after one full packet ends the 1024-byte transfer early, with 612 bytes stored.
	alignas(64) uint8 shortBuffer[1024] = {};
	EXPECT(adapter.StartOutTransfer(0x01, std::span<uint8>(shortBuffer)) == ResultStatus::ok);
	EXPECT(sim.HostOut(1, std::span<const uint8>(packetSource, 512)) == SimDwc2P4Handshake::Ack);
	ServeDma(adapter);
	EXPECT(sim.HostOut(1, std::span<const uint8>(packetSource + 512, 100)) == SimDwc2P4Handshake::Ack);
	ServeDma(adapter);
	EXPECT_EQ(completeCount, 2);
	EXPECT_EQ(lastCompleteBytes, 612);
	same = true;
	for (uint32 i = 0; i < 612; i++) {
		same = same && shortBuffer[i] == packetSource[i];
	}

	EXPECT(same);
	EXPECT_EQ(dmaErrorCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// Bulk OUT through the bounce: the span is unaligned, so each packet goes through the 512-byte slot. A 400-byte packet does not fit the 300
// bytes of room, so it is dropped with DataOverrun, and the transfer ends with nothing stored.
void TestDmaBulkOutThroughBounceWithOverrun() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, true);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x01, 512)) == ResultStatus::ok);

	alignas(64) uint8 backing[512] = {};
	uint8 packet[400] = {};
	for (uint32 i = 0; i < sizeof(packet); i++) {
		packet[i] = static_cast<uint8>(i + 9);
	}

	EXPECT(adapter.StartOutTransfer(0x01, std::span<uint8>(backing + 1, 300)) == ResultStatus::ok);
	EXPECT(sim.HostOut(1, std::span<const uint8>(packet, sizeof(packet))) == SimDwc2P4Handshake::Ack);
	ServeDma(adapter);
	EXPECT_EQ(dmaErrorCount, 1);
	EXPECT(lastDmaError == USBDeviceAdapter::Error::DataOverrun);
	EXPECT_EQ(completeCount, 1);
	EXPECT_EQ(lastCompleteBytes, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// A stalled endpoint answers STALL, and the clear lets the host get a NAK again (no data is ready).
void TestDmaStallAndClearStall() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, true);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x81, 512)) == ResultStatus::ok);

	EXPECT(adapter.Stall(0x81) == ResultStatus::ok);
	EXPECT(adapter.IsStalled(0x81));
	EXPECT(sim.HostIn(1) == SimDwc2P4Handshake::Stall);
	EXPECT(adapter.ClearStall(0x81) == ResultStatus::ok);
	EXPECT(!adapter.IsStalled(0x81));
	// Nothing is armed, so the cleared endpoint gives no answer at all.
	EXPECT(sim.HostIn(1) == SimDwc2P4Handshake::None);
	EXPECT_EQ(sim.errorCount, 0);
}


// Closing an endpoint with a span armed: the core disables it, and the disable completion parks the DMA address on the bounce, so the
// caller's span is no longer the core's target.
void TestDmaEndpointCloseWhileArmed() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, true);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x81, 512)) == ResultStatus::ok);

	alignas(64) uint8 data[1024] = {};
	EXPECT(adapter.StartInTransfer(0x81, std::span<const uint8>(data), false) == ResultStatus::ok);
	EXPECT(adapter.CloseEndpoint(0x81) == ResultStatus::ok);
	EXPECT(sim.HostIn(1) == SimDwc2P4Handshake::None);
	ServeDma(adapter);
	EXPECT(DmaRegisterOf(true, 1) != sim.HandleOf(data));
	EXPECT_EQ(completeCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// A bus reset with a span armed: the endpoints are closed, and the armed one is disabled first. Its transfer is dropped without an event.
void TestDmaBusResetWhileArmed() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, true);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x81, 512)) == ResultStatus::ok);

	alignas(64) uint8 data[1024] = {};
	EXPECT(adapter.StartInTransfer(0x81, std::span<const uint8>(data), false) == ResultStatus::ok);
	sim.HostBusReset(0);
	ServeDma(adapter);
	EXPECT(sim.HostIn(1) == SimDwc2P4Handshake::None);
	ServeDma(adapter);
	EXPECT(DmaRegisterOf(true, 1) != sim.HandleOf(data));
	EXPECT_EQ(completeCount, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// The DMA family refuses a packet its bounce slot cannot hold: an interrupt endpoint of 1024 bytes at high speed.
void TestDmaOpenInterruptOf1024IsNotSupported() {
	ResetCase();
	SimDwc2P4BufferDmaAdapter adapter;
	BindDmaEvents(adapter);
	Attach(adapter, true);

	USBDeviceAdapter::EndpointConfig config;
	config.address = 0x82;
	config.type = USBEndpointType::Interrupt;
	config.maxPacketSize = 1024;
	EXPECT(adapter.OpenEndpoint(config) == ResultStatus::notSupported);
	EXPECT(adapter.OpenEndpoint(BulkConfig(0x81, 512)) == ResultStatus::ok);
	EXPECT_EQ(SimDwc2P4Controller::Current().errorCount, 0);
}


// The mode is set at the power-up: GAHBCFG.DMAEN with the single AHB burst, and the receive FIFO interrupt masked (ST, stm32f4xx_ll_usb.c:441).
void TestDmaInitializationSetsDmaAndMasksTheFifo() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4BufferDmaAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT((sim.Peek(SimDwc2P4Register::Gahbcfg) & SimDwc2P4Bit::GahbcfgDmaen) != 0);
	EXPECT((sim.Peek(SimDwc2P4Register::Gahbcfg) & 0x1EU) == 0);
	EXPECT((sim.Peek(SimDwc2P4Register::Gintmsk) & SimDwc2P4Bit::GintstsRxflvl) == 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// The slave family keeps the FIFO mode: no DMA enable, and no cache call at its initialization.
void TestSlaveFamilyHasNoDmaAndNoCacheCalls() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(sim.Peek(SimDwc2P4Register::Gahbcfg) & SimDwc2P4Bit::GahbcfgGint);
	EXPECT((sim.Peek(SimDwc2P4Register::Gahbcfg) & SimDwc2P4Bit::GahbcfgDmaen) == 0);
	EXPECT(sim.cacheEvents.empty());
	EXPECT_EQ(sim.errorCount, 0);
}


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
	RunCase(TestDmaInitializationSetsDmaAndMasksTheFifo, "TestDmaInitializationSetsDmaAndMasksTheFifo");
	RunCase(TestSlaveFamilyHasNoDmaAndNoCacheCalls, "TestSlaveFamilyHasNoDmaAndNoCacheCalls");
	RunCase(TestDmaEnumerationFullSpeed, "TestDmaEnumerationFullSpeed");
	RunCase(TestDmaEnumerationHighSpeed, "TestDmaEnumerationHighSpeed");
	RunCase(TestDmaControlOutDataStage, "TestDmaControlOutDataStage");
	RunCase(TestDmaStatusStageThenSetAddress, "TestDmaStatusStageThenSetAddress");
	RunCase(TestDmaBackToBackSetup, "TestDmaBackToBackSetup");
	RunCase(TestDmaBulkInZeroCopyFullSpeed, "TestDmaBulkInZeroCopyFullSpeed");
	RunCase(TestDmaBulkInZeroCopyHighSpeed, "TestDmaBulkInZeroCopyHighSpeed");
	RunCase(TestDmaBulkInWholePacketsWithZeroLengthPacket, "TestDmaBulkInWholePacketsWithZeroLengthPacket");
	RunCase(TestDmaBulkInZeroLengthPacketFullSpeed, "TestDmaBulkInZeroLengthPacketFullSpeed");
	RunCase(TestDmaBulkInUnalignedSpanUsesTheBounce, "TestDmaBulkInUnalignedSpanUsesTheBounce");
	RunCase(TestDmaBulkOutZeroCopyFullPacketsAndShortPacket, "TestDmaBulkOutZeroCopyFullPacketsAndShortPacket");
	RunCase(TestDmaBulkOutThroughBounceWithOverrun, "TestDmaBulkOutThroughBounceWithOverrun");
	RunCase(TestDmaStallAndClearStall, "TestDmaStallAndClearStall");
	RunCase(TestDmaEndpointCloseWhileArmed, "TestDmaEndpointCloseWhileArmed");
	RunCase(TestDmaBusResetWhileArmed, "TestDmaBusResetWhileArmed");
	RunCase(TestDmaOpenInterruptOf1024IsNotSupported, "TestDmaOpenInterruptOf1024IsNotSupported");
	return VhalCheck::Finish("TestUsbDeviceAdapterP4Dma");
}
