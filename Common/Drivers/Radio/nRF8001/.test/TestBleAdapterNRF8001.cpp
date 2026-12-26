#include "BleAdapterNRF8001.h"
#include "FakeNrf8001.h"
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// Host tests of the adapter over the simulated chip: the start and its timeout, the advertising commands and their bytes, the
// link events and addresses, subscription and notification with the data credits, writes from the link, the value pushed for a
// read, the bond saved at a disconnect and written back at the next start, the transmit power levels, the refusals, and the ready
// line's interrupt: its mode at the start and the restart, the handler the edge calls, and Process() with the line low.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char *expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestBLEAdapterNRF8001.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectFrame(const std::vector<uint8> &actual, const std::vector<uint8> &expected, const char *expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestBLEAdapterNRF8001.cpp:%d: %s differs (%zu bytes, expected %zu)\n", line, expression, actual.size(), expected.size());
	}
}


#define ADAPTER_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define ADAPTER_FRAME(actual, expected) ExpectFrame(actual, expected, #actual, __LINE__)


// The bond store of the tests: a byte vector, with the interface's Read and Write.
class MemoryBondStorage : public INrf8001BondStorage {
public:
	std::vector<uint8> stored;


	ResultStatus Write(std::span<const uint8> data) override {
		stored.assign(data.begin(), data.end());
		return ResultStatus::ok;
	}


	ResultStatus Read(std::span<uint8> data, uint16 &length) override {
		length = static_cast<uint16>(stored.size());
		if (stored.size() > data.size()) {
			return ResultStatus::outOfRange;
		}

		if (!stored.empty()) {
			std::memcpy(data.data(), stored.data(), stored.size());
		}
		return ResultStatus::ok;
	}
};


BleAdapter::Properties Only(bool read, bool write, bool notify) {
	BleAdapter::Properties properties;
	properties.read = read;
	properties.write = write;
	properties.notify = notify;
	return properties;
}


// One service with three characteristics: notify (pipe 1, 20 bytes), write (pipe 2, 20 bytes) and read (pipe 3, one byte, 5Ah).
struct Table {
	uint8 notifyValue[20] = {};
	uint8 writeValue[20] = {};
	uint8 readValue[1] = { 0x5A };
	BleAdapter::Characteristic notify;
	BleAdapter::Characteristic write;
	BleAdapter::Characteristic read;
	BleAdapter::Service service;


	Table()
		: notify(BleAdapter::Uuid(0x2A1C), Only(false, false, true), notifyValue, 20),
		write(BleAdapter::Uuid(0x2A3D), Only(false, true, false), writeValue, 20),
		read(BleAdapter::Uuid(0x2A19), Only(true, false, false), readValue, 1),
		service(BleAdapter::Uuid(0x180F)) {
		read.SetValue(readValue, 1);
		service.AddCharacteristic(notify);
		service.AddCharacteristic(write);
		service.AddCharacteristic(read);
	}
};


// One read characteristic more than the command queue holds, one byte each, values 40h, 41h, ... The characteristics are reserved
// before they are added, so the addresses the service keeps do not move.
struct ReadTable {
	static constexpr uint8 readCount = AciTransport::queueDepth + 1;
	uint8 values[readCount] = {};
	std::vector<BleAdapter::Characteristic> characteristics;
	BleAdapter::Service service;


	ReadTable()
		: service(BleAdapter::Uuid(0x180F)) {
		characteristics.reserve(readCount);
		for (uint8 index = 0; index < readCount; index++) {
			values[index] = static_cast<uint8>(0x40 + index);
			characteristics.emplace_back(BleAdapter::Uuid(static_cast<uint16>(0x2B00 + index)), Only(true, false, false), &values[index], 1);
			characteristics[index].SetValue(&values[index], 1);
		}

		for (uint8 index = 0; index < readCount; index++) {
			service.AddCharacteristic(characteristics[index]);
		}
	}
};


// The peer and the chip's own address, least significant byte first. Printed, both are 11:22:33:44:55:66.
const uint8 wireAddress[6] = { 0x66, 0x55, 0x44, 0x33, 0x22, 0x11 };


void Pump(BleAdapterNRF8001 &adapter, int count) {
	for (int index = 0; index < count; index++) {
		adapter.Process();
	}
}


void TestStartSendsSetupAndReachesStandby() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);

	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::ok);
	ADAPTER_EQ(adapter.IsStarted(), true);
	ADAPTER_EQ(chip.IsSetupMode(), false);

	// Seven base messages, the stack's twelve attribute messages (AciSetup.h), the service, the characteristic declaration, its
	// value declaration and value, the notification configuration, the terminator, six local pipes (three of the stack and one
	// per characteristic of the table), and the CRC: 38 messages.
	ADAPTER_EQ(chip.setupMessages.size(), 38);
}


void TestSilentChipTimesOut() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	chip.silent = true;

	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::timeout);
	ADAPTER_EQ(adapter.IsStarted(), false);
}


void TestConnectableAdvertisingUsesConnect() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	BleAdapter::AdvertisingConfig config;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	Pump(adapter, 8);

	// 100 ms is 160 units of 0.625 ms (nRF8001.h:1385), little-endian; a duration of 0 is forever (nRF8001.h:1389).
	ADAPTER_FRAME(chip.commandFrames.back(), (std::vector<uint8>{ 0x05, 0x0F, 0x00, 0x00, 0xA0, 0x00 }));
}


void TestBondingWithoutStoredBondUsesBond() {
	FakeNrf8001 chip;
	Table table;
	MemoryBondStorage storage;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin, &storage);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	BleAdapter::AdvertisingConfig config;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	Pump(adapter, 8);

	// No stored bond: the bond command with its 180 s timeout (nRF8001.h:1388 to :1391).
	ADAPTER_FRAME(chip.commandFrames.back(), (std::vector<uint8>{ 0x05, 0x10, 0xB4, 0x00, 0xA0, 0x00 }));
}


void TestNonConnectableUsesBroadcastWithSeconds() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	BleAdapter::AdvertisingConfig config;
	config.connectable = false;
	config.durationMs = 2500;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	Pump(adapter, 8);

	// 2.5 s rounds up to 3 s.
	ADAPTER_FRAME(chip.commandFrames.back(), (std::vector<uint8>{ 0x05, 0x1C, 0x03, 0x00, 0xA0, 0x00 }));
}


void TestLinkEventsAndAddresses() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	std::vector<BleAdapter::Event> events;
	adapter.onEvent = [&events](BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
		(void)connection;
		events.push_back(event);
	};

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	ADAPTER_EQ(events.size(), 1);
	ADAPTER_EQ(events.empty() ? -1 : static_cast<int>(events[0]), static_cast<int>(BleAdapter::Event::Connected));

	Result<BleAdapter::Address> peer = adapter.GetPeerAddress(0);
	ADAPTER_EQ(peer.IsOk(), true);
	if (peer.IsOk()) {
		ADAPTER_EQ(peer.Value().address.bytes[0], 0x11);
		ADAPTER_EQ(peer.Value().address.bytes[5], 0x66);
		ADAPTER_EQ(peer.Value().type == BleAdapter::AddressType::Public, true);
	}

	Result<uint16> mtu = adapter.GetMtu(0);
	ADAPTER_EQ(mtu.IsOk(), true);
	ADAPTER_EQ(mtu.ValueOr(0), 23);

	Result<BleAdapter::Address> own = adapter.GetAddress();
	ADAPTER_EQ(own.IsOk(), true);
	if (own.IsOk()) {
		ADAPTER_EQ(own.Value().address.bytes[0], 0x11);
	}

	ADAPTER_EQ(adapter.Disconnect(0), ResultStatus::ok);
	Pump(adapter, 4);
	ADAPTER_EQ(chip.IsLinked(), false);
	ADAPTER_EQ(events.size(), 2);
	ADAPTER_EQ(adapter.Disconnect(0), ResultStatus::noConnection);
}


void TestSubscriptionAndNotify() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	bool subscribedNotify = false;
	table.notify.onSubscribe = [&subscribedNotify](BleAdapter::ConnectionHandle connection, bool notify, bool indicate) {
		(void)connection;
		(void)indicate;
		subscribedNotify = notify;
	};

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.SetPipeOpen(4, true);
	Pump(adapter, 4);
	ADAPTER_EQ(subscribedNotify, true);

	const uint8 value[3] = { 1, 2, 3 };
	table.notify.SetValue(value, 3);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
	Pump(adapter, 4);
	ADAPTER_FRAME(chip.sentPackets.back(), (std::vector<uint8>{ 4, 1, 2, 3 }));
}


void TestDataCreditRunsOut() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.SetPipeOpen(4, true);
	Pump(adapter, 4);

	// The device started with three credits (FakeNrf8001::totalCredit): the fourth send is refused until a credit comes back.
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);

	chip.GiveCredit(1);
	Pump(adapter, 4);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
}


void TestWriteFromLink() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	int writes = 0;
	table.write.onWrite = [&writes](BleAdapter::ConnectionHandle connection) {
		(void)connection;
		writes++;
	};

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.ReceiveWrite(5, std::vector<uint8>{ 0x12, 0x34 });
	Pump(adapter, 4);

	ADAPTER_EQ(writes, 1);
	ADAPTER_EQ(table.write.GetLength(), 2);
	ADAPTER_EQ(table.write.GetStorage()[0], 0x12);
	ADAPTER_EQ(table.write.GetStorage()[1], 0x34);
}


void TestReadValuePushedAtAdvertising() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	BleAdapter::AdvertisingConfig config;
	adapter.StartAdvertising(config);
	Pump(adapter, 8);

	// Set local data of the read pipe (6): pipe then value.
	ADAPTER_FRAME(chip.setLocalData.back(), (std::vector<uint8>{ 6, 0x5A }));
}


// More read values than the queue holds: StartAdvertising() drains the queue while it pushes them, so the chip gets one set-local-data
// per read pipe, in order, and then the connect command. The first read pipe is 4: the stack has pipes 1 to 3 (AciSetup.h, AssignPipes).
void TestMoreReadValuesThanQueueDepth() {
	FakeNrf8001 chip;
	ReadTable table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::ok);
	chip.setLocalData.clear();
	chip.commandFrames.clear();

	BleAdapter::AdvertisingConfig config;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	Pump(adapter, 64);

	ADAPTER_EQ(chip.setLocalData.size(), ReadTable::readCount);
	if (chip.setLocalData.size() == ReadTable::readCount) {
		for (uint8 index = 0; index < ReadTable::readCount; index++) {
			ADAPTER_FRAME(chip.setLocalData[index], (std::vector<uint8>{ static_cast<uint8>(4 + index), static_cast<uint8>(0x40 + index) }));
		}
	}

	// The set-local-data commands (opcode 0Dh) come first, then the connect command with 100 ms, as in TestConnectableAdvertisingUsesConnect.
	ADAPTER_EQ(chip.commandFrames.size(), ReadTable::readCount + 1);
	if (chip.commandFrames.size() == ReadTable::readCount + 1) {
		for (uint8 index = 0; index < ReadTable::readCount; index++) {
			ADAPTER_EQ(chip.commandFrames[index][1], 0x0D);
		}

		ADAPTER_FRAME(chip.commandFrames.back(), (std::vector<uint8>{ 0x05, 0x0F, 0x00, 0x00, 0xA0, 0x00 }));
	}
}


void TestBondSavedAtDisconnectAndRestoredAtStart() {
	FakeNrf8001 chip;
	Table table;
	MemoryBondStorage storage;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin, &storage);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	chip.dynamicChunks = { { 1, 2, 3 }, { 4, 5 } };
	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.ReportBond(0x00);
	Pump(adapter, 4);
	adapter.Disconnect(0);
	Pump(adapter, 8);

	// Each chunk is stored with its length byte in front (nRF8001.h:876 to :882).
	ADAPTER_FRAME(storage.stored, (std::vector<uint8>{ 3, 1, 2, 3, 2, 4, 5 }));

	// The next start writes the bond back, one chunk per command, and the chip completes after two.
	chip.writeChunksBeforeComplete = 2;
	ADAPTER_EQ(adapter.Deinitialization(), ResultStatus::ok);
	ADAPTER_EQ(adapter.IsStarted(), false);
	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::ok);
	ADAPTER_EQ(chip.writtenChunks.size(), 2);
	if (chip.writtenChunks.size() == 2) {
		ADAPTER_FRAME(chip.writtenChunks[0], (std::vector<uint8>{ 1, 2, 3 }));
		ADAPTER_FRAME(chip.writtenChunks[1], (std::vector<uint8>{ 4, 5 }));
	}
}


// A bond that succeeded and one that failed raise different events, so an application cannot take a failed pairing for a protected link.
void TestBondStatusRaisesItsOwnEvent() {
	for (const auto& [status, expected] : { std::pair<uint8, BleAdapter::Event>{ 0x00, BleAdapter::Event::SecurityChanged }, { 0x81, BleAdapter::Event::PairingFailed } }) {
		FakeNrf8001 chip;
		Table table;
		MemoryBondStorage storage;
		BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin, &storage);
		adapter.AddService(table.service);
		adapter.SetParameters(BleAdapter::Parameters{});
		chip.Connect(wireAddress);
		Pump(adapter, 4);

		std::vector<BleAdapter::Event> events;
		adapter.onEvent = [&events](BleAdapter::Event event, BleAdapter::ConnectionHandle) {
			events.push_back(event);
		};
		chip.ReportBond(status);
		Pump(adapter, 4);
		ADAPTER_EQ(events.size(), 1);
		ADAPTER_EQ(!events.empty() && events[0] == expected, true);
	}
}


// A protection that the chip's driver cannot give is refused before the chip is started, and is never replaced by a weaker one.
void TestProtectionAgainstManInTheMiddleIsRefused() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	ADAPTER_EQ(adapter.SetParameters({ .mitm = true }), ResultStatus::invalidParameter);
	ADAPTER_EQ(adapter.SetParameters({ .mitm = true, .ioCapability = BleAdapter::IoCapability::DisplayOnly }), ResultStatus::notSupported);
	ADAPTER_EQ(chip.commandFrames.size(), 0);
	ADAPTER_EQ(adapter.IsStarted(), false);
	ADAPTER_EQ(adapter.SetParameters({}), ResultStatus::ok);
}


void TestTxPowerLevels() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	// The greatest level at or below the request (aci.h:146 to :149): -7 gives -12, 5 gives 0, below -18 is refused.
	ADAPTER_EQ(adapter.SetTxPower(-7), ResultStatus::ok);
	ADAPTER_EQ(adapter.SetTxPower(5), ResultStatus::ok);
	ADAPTER_EQ(adapter.SetTxPower(-19), ResultStatus::outOfRange);
	Pump(adapter, 8);
	ADAPTER_FRAME(chip.commandFrames[chip.commandFrames.size() - 2], (std::vector<uint8>{ 2, 0x12, 0x01 }));
	ADAPTER_FRAME(chip.commandFrames.back(), (std::vector<uint8>{ 2, 0x12, 0x03 }));
}


void TestUnsupportedFeaturesAreRefused() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);

	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::noInit);

	adapter.SetParameters(BleAdapter::Parameters{});
	BleAdapter::ScanConfig scan;
	ADAPTER_EQ(adapter.StartScan(scan, nullptr), ResultStatus::notSupported);
	ADAPTER_EQ(adapter.GetRssi(0).IsOk(), false);

	BleAdapter::AdvertisingConfig withUuid;
	BleAdapter::Uuid uuid(0x180D);
	withUuid.serviceUuids = &uuid;
	withUuid.serviceUuidCount = 1;
	ADAPTER_EQ(adapter.StartAdvertising(withUuid), ResultStatus::notSupported);

	uint8 stray[1] = { 0 };
	BleAdapter::Characteristic other(BleAdapter::Uuid(0x2A00), Only(true, false, false), stray, 1);
	ADAPTER_EQ(adapter.Notify(other), ResultStatus::notExist);
}


// Message 5 of the setup with no advertising element: the block of the old table, all zeros after its header (nRF8001.h:62 to :67).
void TestSetupWithoutElementHasNoUuid() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	ADAPTER_FRAME(chip.setupMessages[5], (std::vector<uint8>{
		0x19, 0x06, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00 }));
}


// The first StartAdvertising() with a UUID restarts the chip once, and the setup then carries the element (message 5 with the
// 128-bit UUID, nRF8001.h:302 to :305 at d693b65). The same UUID again sends no setup. A different UUID sends the setup again
// with its own element.
void TestAdvertisingUuidRestartsChipOnce() {
	FakeNrf8001 chip;
	Table table;
	BleAdapter::Service custom("6E400001-B5A3-F393-E0A9-EB0E24DCCA9E");
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.AddService(custom);
	adapter.SetParameters(BleAdapter::Parameters{});

	BleAdapter::Uuid customUuid = custom.uuid;
	BleAdapter::AdvertisingConfig config;
	config.serviceUuids = &customUuid;
	config.serviceUuidCount = 1;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	Pump(adapter, 8);

	ADAPTER_FRAME(chip.setupMessages[5], (std::vector<uint8>{
		0x19, 0x06, 0x70, 0x00, 0x06, 0x10, 0x9E, 0xCA,
		0xDC, 0x24, 0x0E, 0xEB, 0xA9, 0xE0, 0x93, 0xF3,
		0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E, 0x00, 0x00,
		0x00, 0x00 }));

	chip.EndAdvertising(0x0F);
	Pump(adapter, 8);
	chip.setupMessages.clear();
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	ADAPTER_EQ(chip.setupMessages.size(), 0);

	chip.EndAdvertising(0x0F);
	Pump(adapter, 8);
	BleAdapter::Uuid shortUuid = table.service.uuid;
	BleAdapter::AdvertisingConfig shortConfig;
	shortConfig.serviceUuids = &shortUuid;
	shortConfig.serviceUuidCount = 1;
	ADAPTER_EQ(adapter.StartAdvertising(shortConfig), ResultStatus::ok);
	Pump(adapter, 8);

	ADAPTER_FRAME(chip.setupMessages[5], (std::vector<uint8>{
		0x19, 0x06, 0x70, 0x00, 0x02, 0x02, 0x0F, 0x18,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00 }));
}


void TestAdvertisingWithoutUuidSendsNoSetup() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});
	chip.setupMessages.clear();

	BleAdapter::AdvertisingConfig config;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	ADAPTER_EQ(chip.setupMessages.size(), 0);
}


// Refused advertising leaves the chip as it is: no restart, and the adapter stays started.
void TestAdvertisingUuidRefusalsKeepTheChip() {
	FakeNrf8001 chip;
	Table table;
	BleAdapter::Service custom("6E400001-B5A3-F393-E0A9-EB0E24DCCA9E");
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.AddService(custom);
	adapter.SetParameters(BleAdapter::Parameters{});
	chip.setupMessages.clear();

	BleAdapter::Uuid pair[2] = { table.service.uuid, custom.uuid };
	BleAdapter::AdvertisingConfig twoUuids;
	twoUuids.serviceUuids = pair;
	twoUuids.serviceUuidCount = 2;
	ADAPTER_EQ(adapter.StartAdvertising(twoUuids), ResultStatus::notSupported);

	uint8 manufacturer[2] = { 0x59, 0x00 };
	BleAdapter::AdvertisingConfig withManufacturer;
	withManufacturer.manufacturerData = manufacturer;
	withManufacturer.manufacturerDataSize = 2;
	ADAPTER_EQ(adapter.StartAdvertising(withManufacturer), ResultStatus::notSupported);

	BleAdapter::Uuid notInTable(0x180D);
	BleAdapter::AdvertisingConfig outsideTable;
	outsideTable.serviceUuids = &notInTable;
	outsideTable.serviceUuidCount = 1;
	ADAPTER_EQ(adapter.StartAdvertising(outsideTable), ResultStatus::notSupported);

	uint8 raw[1] = { 0x02 };
	BleAdapter::AdvertisingConfig rawData;
	rawData.advertisingData = std::span<const uint8>(raw, 1);
	ADAPTER_EQ(adapter.StartAdvertising(rawData), ResultStatus::notSupported);

	ADAPTER_EQ(chip.setupMessages.size(), 0);
	ADAPTER_EQ(adapter.IsStarted(), true);
}


// Connects the peer and subscribes it to notifications on pipe 4, the notify pipe of the table's first characteristic.
void ConnectWithNotifyOpen(FakeNrf8001 &chip, BleAdapterNRF8001 &adapter) {
	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.SetPipeOpen(4, true);
	Pump(adapter, 4);
}


// Sends until the chip's credits are spent: each send is ok.
void SpendAllCredits(BleAdapterNRF8001 &adapter, Table &table) {
	for (int index = 0; index < FakeNrf8001::totalCredit; index++) {
		ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
	}
}


// A pipe error with another code gives its credit back: the send after the spent credits waits for the error, then goes.
void TestPipeErrorReturnsTheCredit() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});
	ConnectWithNotifyOpen(chip, adapter);

	SpendAllCredits(adapter, table);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);

	chip.PipeError(4, AciProtocol::statusErrorCreditNotAvailable);
	Pump(adapter, 4);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
}


// A credit is spent only when its command is queued. With the queue full, Notify() returns busy and the credits are all still there:
// the old driver spent the credit before the send, so a full queue lost one (nRF8001.h:1198 to :1200 at d693b65).
void TestFullQueueSpendsNoCredit() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});
	ConnectWithNotifyOpen(chip, adapter);

	// Each Notify() of the read characteristic queues one set-local-data command and spends no credit. Nothing runs the queue
	// between the calls, so the queue fills.
	for (uint8 index = 0; index < AciTransport::queueDepth; index++) {
		ADAPTER_EQ(adapter.Notify(table.read), ResultStatus::ok);
	}

	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);

	// Once the queue has run, every credit is still there: the three sends are ok, and the fourth is busy.
	Pump(adapter, 64);
	SpendAllCredits(adapter, table);
	Pump(adapter, 16);
	ADAPTER_EQ(chip.sentPackets.size(), FakeNrf8001::totalCredit);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);
}


// With the credits spent and no credit event, Notify() returns busy and sends nothing, however long the adapter runs.
void TestSpentCreditSendsNothing() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});
	ConnectWithNotifyOpen(chip, adapter);

	SpendAllCredits(adapter, table);
	Pump(adapter, 16);
	size_t sentBefore = chip.sentPackets.size();
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);
	Pump(adapter, 16);
	ADAPTER_EQ(chip.sentPackets.size(), sentBefore);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);
}


// The peer's attribute error is the peer's answer, not a lost packet: it gives no credit back.
void TestPeerAttErrorKeepsTheCredit() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});
	ConnectWithNotifyOpen(chip, adapter);

	SpendAllCredits(adapter, table);
	chip.PipeError(4, AciProtocol::statusErrorPeerAttError);
	Pump(adapter, 4);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);
}


// With bond storage the same error asks for a bond security request, the command 1Dh with no parameters (nRF8001.h:1140 to :1141).
// It gives no credit back, as in the test above.
void TestPeerAttErrorAsksForBondWithStorage() {
	FakeNrf8001 chip;
	Table table;
	MemoryBondStorage storage;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin, &storage);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});
	ConnectWithNotifyOpen(chip, adapter);

	SpendAllCredits(adapter, table);
	chip.PipeError(4, AciProtocol::statusErrorPeerAttError);
	Pump(adapter, 8);
	ADAPTER_FRAME(chip.commandFrames.back(), (std::vector<uint8>{ 0x01, 0x1D }));
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);
}


// The write responses the chip has received: the SendDataAck commands (opcode 16h), each one with its length byte first.
std::vector<std::vector<uint8>> Acknowledgements(const FakeNrf8001 &chip) {
	std::vector<std::vector<uint8>> acknowledgements;
	for (const std::vector<uint8> &command : chip.commandFrames) {
		if (command.size() > 1 && command[1] == AciProtocol::cmdSendDataAck) {
			acknowledgements.push_back(command);
		}
	}

	return acknowledgements;
}


// A write on a write pipe is acknowledged once, with SendDataAck on that pipe (pipe 5 of the table), and the value reaches onWrite.
void TestWriteIsAcknowledgedOnWritePipe() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	int writes = 0;
	table.write.onWrite = [&writes](BleAdapter::ConnectionHandle connection) {
		(void)connection;
		writes++;
	};

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.ReceiveWrite(5, std::vector<uint8>{ 0x12, 0x34 });
	Pump(adapter, 8);

	ADAPTER_EQ(writes, 1);
	ADAPTER_EQ(table.write.GetStorage()[0], 0x12);
	std::vector<std::vector<uint8>> acknowledgements = Acknowledgements(chip);
	ADAPTER_EQ(acknowledgements.size(), 1);
	if (acknowledgements.size() == 1) {
		ADAPTER_FRAME(acknowledgements[0], (std::vector<uint8>{ 0x02, 0x16, 0x05 }));
	}
}


// Two writes on the write pipe give two acknowledgements, one for each write.
void TestEachWriteIsAcknowledged() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	int writes = 0;
	table.write.onWrite = [&writes](BleAdapter::ConnectionHandle connection) {
		(void)connection;
		writes++;
	};

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.ReceiveWrite(5, std::vector<uint8>{ 0x12, 0x34 });
	chip.ReceiveWrite(5, std::vector<uint8>{ 0x56 });
	Pump(adapter, 16);

	ADAPTER_EQ(writes, 2);
	ADAPTER_EQ(table.write.GetLength(), 1);
	ADAPTER_EQ(table.write.GetStorage()[0], 0x56);
	std::vector<std::vector<uint8>> acknowledgements = Acknowledgements(chip);
	ADAPTER_EQ(acknowledgements.size(), 2);
	if (acknowledgements.size() == 2) {
		ADAPTER_FRAME(acknowledgements[0], (std::vector<uint8>{ 0x02, 0x16, 0x05 }));
		ADAPTER_FRAME(acknowledgements[1], (std::vector<uint8>{ 0x02, 0x16, 0x05 }));
	}
}


// A write without response has its own pipe (pipe 4, the only piped characteristic of this service). It gets no SendDataAck, and
// the value still reaches onWrite.
void TestWriteWithoutResponseIsNotAcknowledged() {
	FakeNrf8001 chip;
	uint8 value[20] = {};
	BleAdapter::Properties properties;
	properties.writeWithoutResponse = true;
	BleAdapter::Characteristic characteristic(BleAdapter::Uuid(0x2A3E), properties, value, 20);
	BleAdapter::Service service(BleAdapter::Uuid(0x180F));
	service.AddCharacteristic(characteristic);
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(service);
	adapter.SetParameters(BleAdapter::Parameters{});

	int writes = 0;
	characteristic.onWrite = [&writes](BleAdapter::ConnectionHandle connection) {
		(void)connection;
		writes++;
	};

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	chip.ReceiveWrite(4, std::vector<uint8>{ 0x12, 0x34 });
	Pump(adapter, 8);

	ADAPTER_EQ(writes, 1);
	ADAPTER_EQ(Acknowledgements(chip).size(), 0);
}


// A write longer than the characteristic holds (20 bytes) is still acknowledged on its write pipe, and onWrite does not run.
void TestOversizedWriteIsAcknowledged() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});

	int writes = 0;
	table.write.onWrite = [&writes](BleAdapter::ConnectionHandle connection) {
		(void)connection;
		writes++;
	};

	chip.Connect(wireAddress);
	Pump(adapter, 4);
	std::vector<uint8> oversized(21, 0xABU);
	chip.ReceiveWrite(5, oversized);
	Pump(adapter, 8);

	ADAPTER_EQ(writes, 0);
	std::vector<std::vector<uint8>> acknowledgements = Acknowledgements(chip);
	ADAPTER_EQ(acknowledgements.size(), 1);
	if (acknowledgements.size() == 1) {
		ADAPTER_FRAME(acknowledgements[0], (std::vector<uint8>{ 0x02, 0x16, 0x05 }));
	}
}


// The command queue is full when the write arrives. The acknowledgement is still sent, once, by the Process() calls that follow.
void TestAcknowledgementSurvivesFullQueue() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.SetParameters(BleAdapter::Parameters{});
	ConnectWithNotifyOpen(chip, adapter);

	int writes = 0;
	table.write.onWrite = [&writes](BleAdapter::ConnectionHandle connection) {
		(void)connection;
		writes++;
	};

	// Each Notify() of the read characteristic queues one command, and nothing runs the queue between the calls.
	for (uint8 index = 0; index < AciTransport::queueDepth; index++) {
		ADAPTER_EQ(adapter.Notify(table.read), ResultStatus::ok);
	}

	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::busy);
	chip.ReceiveWrite(5, std::vector<uint8>{ 0x12, 0x34 });
	Pump(adapter, 64);

	ADAPTER_EQ(writes, 1);
	std::vector<std::vector<uint8>> acknowledgements = Acknowledgements(chip);
	ADAPTER_EQ(acknowledgements.size(), 1);
	if (acknowledgements.size() == 1) {
		ADAPTER_FRAME(acknowledgements[0], (std::vector<uint8>{ 0x02, 0x16, 0x05 }));
	}
}


} // namespace


// Without a handler the ready line is an input with a pull-up, and no interrupt callback is set.
void TestReadyLineIsInputWithoutHandler() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);

	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::ok);
	ADAPTER_EQ(static_cast<int>(chip.readyPin.configured.mode), static_cast<int>(AGpio::Mode::Input));
	ADAPTER_EQ(static_cast<int>(chip.readyPin.configured.pull), static_cast<int>(AGpio::Pull::Up));
	ADAPTER_EQ(chip.readyPin.onInterrupt == nullptr, true);
}


// With a handler set before the start, the ready line is an interrupt on its falling edge, and the pin's callback calls the handler.
void TestReadyLineInterruptCallsHandler() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);

	int wakeCount = 0;
	adapter.SetReadyInterrupt([&wakeCount]() {
		wakeCount++;
	});
	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::ok);
	ADAPTER_EQ(static_cast<int>(chip.readyPin.configured.mode), static_cast<int>(AGpio::Mode::InterruptFalling));
	ADAPTER_EQ(static_cast<int>(chip.readyPin.configured.pull), static_cast<int>(AGpio::Pull::Up));
	ADAPTER_EQ(chip.readyPin.onInterrupt != nullptr, true);

	// Start queues the setup commands, and each one lowers REQN, so the chip raises a ready edge for each: the handler has run
	// during the start already. The count is reset so that the one interrupt below is what the test counts.
	wakeCount = 0;
	chip.readyPin.RaiseInterrupt();
	ADAPTER_EQ(wakeCount, 1);
}


// The restart that StartAdvertising() makes for a service UUID starts the chip again, and the interrupt mode stays.
void TestReadyLineInterruptKeptAcrossRestart() {
	FakeNrf8001 chip;
	Table table;
	BleAdapter::Service custom("6E400001-B5A3-F393-E0A9-EB0E24DCCA9E");
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);
	adapter.AddService(custom);

	int wakeCount = 0;
	adapter.SetReadyInterrupt([&wakeCount]() {
		wakeCount++;
	});
	adapter.SetParameters(BleAdapter::Parameters{});

	BleAdapter::Uuid customUuid = custom.uuid;
	BleAdapter::AdvertisingConfig config;
	config.serviceUuids = &customUuid;
	config.serviceUuidCount = 1;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	ADAPTER_EQ(static_cast<int>(chip.readyPin.configured.mode), static_cast<int>(AGpio::Mode::InterruptFalling));
	ADAPTER_EQ(static_cast<int>(chip.readyPin.configured.pull), static_cast<int>(AGpio::Pull::Up));

	wakeCount = 0;
	chip.readyPin.RaiseInterrupt();
	ADAPTER_EQ(wakeCount, 1);
}


// An event that Process() leaves for the next call has no edge, so Process() calls the handler while the line is low. When the
// line is high after Process(), the handler is not called.
void TestProcessSignalsWhileReadyLow() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);

	int wakeCount = 0;
	adapter.SetReadyInterrupt([&wakeCount]() {
		wakeCount++;
	});
	adapter.SetParameters(BleAdapter::Parameters{});

	// One more event than one Process() moves (eventsPerProcess): the line stays low after the first call.
	for (uint8 index = 0; index < BleAdapterNRF8001::eventsPerProcess + 2; index++) {
		chip.GiveCredit(0);
	}

	wakeCount = 0;
	adapter.Process();
	ADAPTER_EQ(chip.readyPin.GetState(), false);
	ADAPTER_EQ(wakeCount, 1);

	wakeCount = 0;
	adapter.Process();
	ADAPTER_EQ(chip.readyPin.GetState(), true);
	ADAPTER_EQ(wakeCount, 0);
}


// The task of the application with the ready interrupt: each wake-up calls Process(). The handler runs again from Process() while
// the line is low, so the task keeps calling Process() until the chip has nothing left. The bound keeps a broken handler from
// looping the test.
void ServeWakeUps(BleAdapterNRF8001 &adapter, int &wakeCount) {
	for (int round = 0; round < 16 && wakeCount > 0; round++) {
		wakeCount--;
		adapter.Process();
	}
}


// The start, the advertising, a connection, a notification and a write, with the chip raising its edges and the task woken by the
// handler. A command queued by Notify() is sent by the next Process(), which the application calls on its fallback timeout.
void TestReadyInterruptEndToEnd() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);

	int wakeCount = 0;
	adapter.SetReadyInterrupt([&wakeCount]() {
		wakeCount++;
	});
	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::ok);

	int writes = 0;
	table.write.onWrite = [&writes](BleAdapter::ConnectionHandle connection) {
		(void)connection;
		writes++;
	};

	BleAdapter::AdvertisingConfig config;
	ADAPTER_EQ(adapter.StartAdvertising(config), ResultStatus::ok);
	adapter.Process();
	ServeWakeUps(adapter, wakeCount);
	ADAPTER_FRAME(chip.commandFrames.back(), (std::vector<uint8>{ 0x05, 0x0F, 0x00, 0x00, 0xA0, 0x00 }));

	chip.Connect(wireAddress);
	chip.readyPin.RaiseInterrupt();
	ServeWakeUps(adapter, wakeCount);
	ADAPTER_EQ(adapter.GetPeerAddress(0).IsOk(), true);

	chip.SetPipeOpen(4, true);
	chip.readyPin.RaiseInterrupt();
	ServeWakeUps(adapter, wakeCount);

	const uint8 value[3] = { 1, 2, 3 };
	table.notify.SetValue(value, 3);
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
	adapter.Process();
	ServeWakeUps(adapter, wakeCount);
	ADAPTER_FRAME(chip.sentPackets.back(), (std::vector<uint8>{ 4, 1, 2, 3 }));

	chip.ReceiveWrite(5, std::vector<uint8>{ 0x12, 0x34 });
	chip.readyPin.RaiseInterrupt();
	ServeWakeUps(adapter, wakeCount);
	ADAPTER_EQ(writes, 1);
	ADAPTER_EQ(table.write.GetLength(), 2);
}


// A queued send lowers REQN at once: the chip answers by lowering RDYN, and the handler wakes the task before any Process() call.
void TestQueuedSendWakesTaskWithoutProcess() {
	FakeNrf8001 chip;
	Table table;
	BleAdapterNRF8001 adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin);
	adapter.AddService(table.service);

	int wakeCount = 0;
	adapter.SetReadyInterrupt([&wakeCount]() {
		wakeCount++;
	});
	ADAPTER_EQ(adapter.SetParameters(BleAdapter::Parameters{}), ResultStatus::ok);

	chip.Connect(wireAddress);
	chip.readyPin.RaiseInterrupt();
	ServeWakeUps(adapter, wakeCount);
	chip.SetPipeOpen(4, true);
	chip.readyPin.RaiseInterrupt();
	ServeWakeUps(adapter, wakeCount);

	const uint8 value[3] = { 1, 2, 3 };
	table.notify.SetValue(value, 3);
	wakeCount = 0;
	ADAPTER_EQ(adapter.Notify(table.notify), ResultStatus::ok);
	ADAPTER_EQ(chip.IsRequestLow(), true);
	ADAPTER_EQ(wakeCount, 1);
	ADAPTER_EQ(chip.sentPackets.size(), 0);

	ServeWakeUps(adapter, wakeCount);
	ADAPTER_FRAME(chip.sentPackets.back(), (std::vector<uint8>{ 4, 1, 2, 3 }));
}


int main() {
	TestStartSendsSetupAndReachesStandby();
	TestSilentChipTimesOut();
	TestConnectableAdvertisingUsesConnect();
	TestBondingWithoutStoredBondUsesBond();
	TestNonConnectableUsesBroadcastWithSeconds();
	TestLinkEventsAndAddresses();
	TestSubscriptionAndNotify();
	TestDataCreditRunsOut();
	TestWriteFromLink();
	TestReadValuePushedAtAdvertising();
	TestMoreReadValuesThanQueueDepth();
	TestBondSavedAtDisconnectAndRestoredAtStart();
	TestBondStatusRaisesItsOwnEvent();
	TestProtectionAgainstManInTheMiddleIsRefused();
	TestTxPowerLevels();
	TestUnsupportedFeaturesAreRefused();
	TestSetupWithoutElementHasNoUuid();
	TestAdvertisingUuidRestartsChipOnce();
	TestAdvertisingWithoutUuidSendsNoSetup();
	TestAdvertisingUuidRefusalsKeepTheChip();
	TestPipeErrorReturnsTheCredit();
	TestFullQueueSpendsNoCredit();
	TestSpentCreditSendsNothing();
	TestPeerAttErrorKeepsTheCredit();
	TestPeerAttErrorAsksForBondWithStorage();
	TestWriteIsAcknowledgedOnWritePipe();
	TestEachWriteIsAcknowledged();
	TestWriteWithoutResponseIsNotAcknowledged();
	TestOversizedWriteIsAcknowledged();
	TestAcknowledgementSurvivesFullQueue();
	TestReadyLineIsInputWithoutHandler();
	TestReadyLineInterruptCallsHandler();
	TestReadyLineInterruptKeptAcrossRestart();
	TestProcessSignalsWhileReadyLow();
	TestReadyInterruptEndToEnd();
	TestQueuedSendWakesTaskWithoutProcess();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLEAdapterNRF8001: %d failure(s)\n", failureCount);
		return 1;
	}

	std::printf("TestBLEAdapterNRF8001: all checks passed\n");
	return 0;
}
