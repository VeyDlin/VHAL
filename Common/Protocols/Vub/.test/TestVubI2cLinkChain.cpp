#include "SimCheck.h"
#include "I2cDoubles.h"
#include <Protocols/Vub/Address/Address.h>
#include <Protocols/Vub/Builder.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Link/I2cMasterBus.h>
#include <Protocols/Vub/Link/I2cMasterLink.h>
#include <Protocols/Vub/Link/I2cSlaveLink.h>
#include <Protocols/Vub/Meta.h>
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The VUB I2C links end to end: the Reliable and CRC layers over a master link and a slave link on the fake bus, and a router with two
// master links reaching two slaves. Each test runs its stacks by PumpChain, which is the same in every test: each stack is processed, the
// bus runs its one transfer, and the time advances by 1 ms in both clocks (System::tickLow, read by the links, and the stacks' clock in
// microseconds, which the stacks' timeouts use). A test pumps at most chainPumpBound times.


// The MaxPacketBytes of the links of the chain: 61, the smallest value the builder's static check accepts (60 is refused with eight errors;
// the message names the condition, not the number, so it was found by building). The bound counts the Reliable header at its session
// size, 11 bytes, though the layer is sessionless: a builder defect, filed as issue #187. The largest data packet on the wire is 54 bytes
// (48 payload, 4 header, 2 CRC). A data packet that also acknowledges is 56 bytes: the sessionless header is 6 bytes (Reliable.h:161), and
// the acknowledgement adds its number to the sequenced fields (Reliable.h, TakeSessionless).
constexpr std::size_t i2cChainMaxPacketBytes = 61;
constexpr std::size_t chainDataPacketBytes = 54;
constexpr uint8 chainSlaveAddress = 0x42;
constexpr uint8 chainOtherSlaveAddress = 0x43;
constexpr std::size_t chainPumpBound = 2000;
constexpr std::size_t chainSettlePumps = 200;
constexpr uint32 chainPumpMs = 1U;
constexpr uint32 chainPumpUs = 1000U;
constexpr uint8 chainPacketCommand = 0x03;
constexpr uint8 chainFrameCommand = 0x02;

using ChainMasterLink = Vub::I2cMasterLink<FakeI2cMasterPort, i2cChainMaxPacketBytes>;
using ChainSlaveLink = Vub::I2cSlaveLink<FakeI2cSlavePort, i2cChainMaxPacketBytes>;


// The stacks' clock, in microseconds. PumpChain advances it with System::tickLow.
inline uint32 chainNowUs = 0;

// The pumps of the test that runs, counted by PumpChain.
inline std::size_t chainPumps = 0;


inline uint32 ChainClock() {
	return chainNowUs;
}


// The payloads a stack hands up, in order, with the peer they came from (the router and the slaves use it; a Reliable chain has none).
struct ChainLog {
	std::vector<std::vector<uint8>> payloads;
	std::vector<uint8> peers;
};


inline ChainLog logAtMaster;
inline ChainLog logAtSlave;
inline ChainLog logAtRouter;
inline ChainLog logAtSlaveA;
inline ChainLog logAtSlaveB;


void ReceiveAtMaster(const Vub::Meta&, std::span<const uint8> payload) {
	logAtMaster.payloads.emplace_back(payload.begin(), payload.end());
}


void ReceiveAtSlave(const Vub::Meta&, std::span<const uint8> payload) {
	logAtSlave.payloads.emplace_back(payload.begin(), payload.end());
}


void ReceiveAtRouter(const Vub::AddressMeta& meta, std::span<const uint8> payload) {
	logAtRouter.payloads.emplace_back(payload.begin(), payload.end());
	logAtRouter.peers.push_back(meta.peer);
}


void ReceiveAtSlaveA(const Vub::AddressMeta& meta, std::span<const uint8> payload) {
	logAtSlaveA.payloads.emplace_back(payload.begin(), payload.end());
	logAtSlaveA.peers.push_back(meta.peer);
}


void ReceiveAtSlaveB(const Vub::AddressMeta& meta, std::span<const uint8> payload) {
	logAtSlaveB.payloads.emplace_back(payload.begin(), payload.end());
	logAtSlaveB.peers.push_back(meta.peer);
}


// The Reliable chain of the pair: Reliable over CRC-16 over the link, with no framing, since the I2C link is framed. Both ends use the same
// payload size and window.
using ReliableMasterStack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<48, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(48)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Link<ChainMasterLink>()
		.MaxPayload(48)
		.ReceiveQueue(4)
		.OnReceive<&ReceiveAtMaster>()
		.Clock<&ChainClock>();
}>;


using ReliableSlaveStack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<48, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(48)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Link<ChainSlaveLink>()
		.MaxPayload(48)
		.ReceiveQueue(4)
		.OnReceive<&ReceiveAtSlave>()
		.Clock<&ChainClock>();
}>;


// The in-order variant of the pair, for TestReliableOverFaults. The default layer delivers in arrival order (Reliable.md, Receiving), so a
// lost packet that its retry carries past its successors would break the order the test checks. The in-order option holds a packet
// until the gap before it fills, and needs Retries of at least 1 (Reliable.md, In order).
using InOrderMasterStack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<48, 4, true>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(48)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Link<ChainMasterLink>()
		.MaxPayload(48)
		.ReceiveQueue(4)
		.OnReceive<&ReceiveAtMaster>()
		.Clock<&ChainClock>();
}>;


using InOrderSlaveStack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<48, 4, true>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(48)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Link<ChainSlaveLink>()
		.MaxPayload(48)
		.ReceiveQueue(4)
		.OnReceive<&ReceiveAtSlave>()
		.Clock<&ChainClock>();
}>;


// The router: two ports, each a master link on the one master bus, with addresses of width 1. It forwards, learns and routes (as
// TestVubStackPorts.cpp does). Its own packets carry a count of 4.
using RouterStack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.Address<Vub::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.Port<+[] {
			return Vub::Hop().Link<ChainMasterLink>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<ChainMasterLink>();
		}>()
		.MaxPayload(32)
		.OnReceive<&ReceiveAtRouter>()
		.Clock<&ChainClock>();
}>;


// A slave of the router: an address block that learns its sender, and no forwarding.
using AddressedSlaveStack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.Address<Vub::Address<1, 4, true, true, false, true, 4>>()
		.Link<ChainSlaveLink>()
		.MaxPayload(32)
		.ReceiveQueue(4)
		.OnReceive<&ReceiveAtSlaveA>()
		.Clock<&ChainClock>();
}>;


using AddressedSlaveBStack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.Address<Vub::Address<1, 4, true, true, false, true, 4>>()
		.Link<ChainSlaveLink>()
		.MaxPayload(32)
		.ReceiveQueue(4)
		.OnReceive<&ReceiveAtSlaveB>()
		.Clock<&ChainClock>();
}>;


// The faults of TestReliableOverFaults, in turn, one before each fourth transfer from the third on.
inline bool chainFaultsOn = false;


void InjectScheduledFault(FakeI2cBus& bus) {
	if (!chainFaultsOn || !bus.Pending()) {
		return;
	}

	uint32 transfer = bus.transfers + 1;
	if (transfer < 3 || (transfer - 3) % 4 != 0) {
		return;
	}

	static constexpr std::array<FakeI2cFault, 5> schedule{
		FakeI2cFault::AddressNack,
		FakeI2cFault::WriteNack,
		FakeI2cFault::ReadError,
		FakeI2cFault::ReadCutShort,
		FakeI2cFault::CorruptRead
	};
	bus.InjectFault(schedule[((transfer - 3) / 4) % schedule.size()], 1);
}


// One step of the chain: each stack is processed, the bus runs and reports its one transfer, and the time advances.
template<typename... Stacks>
void PumpChain(FakeI2cBus& bus, Stacks&... stacks) {
	(stacks.Process(), ...);
	InjectScheduledFault(bus);
	bus.Step();
	System::tickLow = System::tickLow + chainPumpMs;
	chainNowUs += chainPumpUs;
	chainPumps++;
}


// The count, and the smallest and largest, of one kind of packet.
struct ChainSizes {
	std::size_t count = 0;
	std::size_t smallest = 0;
	std::size_t largest = 0;
	std::size_t atDataBytes = 0;


	void Add(std::size_t size) {
		if (count == 0 || size < smallest) {
			smallest = size;
		}

		if (size > largest) {
			largest = size;
		}

		if (size == chainDataPacketBytes) {
			atDataBytes++;
		}

		count++;
	}
};


// The packets the master's port carries, by how they cross. A master-to-slave packet is a write whose command is 0x03, and its size is the
// bytes after the command. A slave-to-master packet is a frame read (command 0x02), and its size is the packet. A status read (command
// 0x01, 3 bytes) is not a packet.
struct ChainWire {
	uint32 starts = 0;
	ChainSizes writes;
	ChainSizes frameReads;
};


// Records the transfer the master's port last started, once. A pump starts at most one transfer, so each start is seen after its pump.
void RecordWire(const FakeI2cMasterPort& port, ChainWire& wire) {
	if (port.starts == wire.starts) {
		return;
	}

	wire.starts = port.starts;
	if (port.lastWasRead) {
		if (port.lastAddress == chainFrameCommand) {
			wire.frameReads.Add(port.lastSize);
		}

		return;
	}

	if (!port.lastWritten.empty() && port.lastWritten[0] == chainPacketCommand) {
		wire.writes.Add(port.lastWritten.size() - 1);
	}
}


// Whether a delivered payload is exactly one byte of the given value. The size is checked before the byte is read.
bool PayloadIs(const std::vector<uint8>& payload, uint8 value) {
	return payload.size() == 1 && payload[0] == value;
}


// The bus, the slave of the pair at chainSlaveAddress, and the master port on the bus. The members are built in this order.
template<typename MasterStack, typename SlaveStack>
struct PairRigOf {
	FakeI2cBus bus;
	FakeI2cSlavePort slavePort;
	FakeI2cMasterPort masterPort{bus};
	Vub::I2cMasterBus<FakeI2cMasterPort> masterBus{masterPort};
	ChainMasterLink masterLink{masterBus, chainSlaveAddress};
	ChainSlaveLink slaveLink{slavePort};
	MasterStack master{masterLink};
	SlaveStack slave{slaveLink};


	PairRigOf() {
		bus.AttachSlave(chainSlaveAddress, slavePort);
	}
};


using ReliableRig = PairRigOf<ReliableMasterStack, ReliableSlaveStack>;
using InOrderRig = PairRigOf<InOrderMasterStack, InOrderSlaveStack>;


// The bytes of a payload: count bytes, each seeded by a base.
std::array<uint8, 48> PayloadOf(uint8 base, std::size_t index) {
	std::array<uint8, 48> payload{};
	for (std::size_t byte = 0; byte < payload.size(); byte++) {
		payload[byte] = static_cast<uint8>(base + index * 16 + byte);
	}

	return payload;
}


// Whether the log holds the payloads, once each and in order.
bool LogHoldsInOrder(const ChainLog& log, const std::vector<std::array<uint8, 48>>& expected) {
	if (log.payloads.size() != expected.size()) {
		return false;
	}

	for (std::size_t index = 0; index < expected.size(); index++) {
		if (log.payloads[index].size() != expected[index].size()) {
			return false;
		}

		for (std::size_t byte = 0; byte < expected[index].size(); byte++) {
			if (log.payloads[index][byte] != expected[index][byte]) {
				return false;
			}
		}
	}

	return true;
}


void ResetChain() {
	System::tickLow = 0;
	chainNowUs = 0;
	chainPumps = 0;
	chainFaultsOn = false;
	logAtMaster = ChainLog{};
	logAtSlave = ChainLog{};
	logAtRouter = ChainLog{};
	logAtSlaveA = ChainLog{};
	logAtSlaveB = ChainLog{};
}


// Review Focus 2: both stacks send six payloads at once. Each side keeps sending through the busy of its queue, and the pump runs until all
// twelve arrive. Then the pump runs on, so a duplicate would show.
void TestPacketsBothWaysAtOnce() {
	ResetChain();
	ReliableRig rig;
	std::vector<std::array<uint8, 48>> masterPayloads;
	std::vector<std::array<uint8, 48>> slavePayloads;
	for (std::size_t index = 0; index < 6; index++) {
		masterPayloads.push_back(PayloadOf(0x10, index));
		slavePayloads.push_back(PayloadOf(0x80, index));
	}

	std::size_t masterSent = 0;
	std::size_t slaveSent = 0;
	while (chainPumps < chainPumpBound && (logAtMaster.payloads.size() < 6 || logAtSlave.payloads.size() < 6)) {
		if (masterSent < 6 && rig.master.Send(masterPayloads[masterSent]) == ResultStatus::ok) {
			masterSent++;
		}

		if (slaveSent < 6 && rig.slave.Send(slavePayloads[slaveSent]) == ResultStatus::ok) {
			slaveSent++;
		}

		PumpChain(rig.bus, rig.master, rig.slave);
	}

	SIM_EXPECT(masterSent == 6);
	SIM_EXPECT(slaveSent == 6);
	SIM_EXPECT(chainPumps < chainPumpBound);
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpChain(rig.bus, rig.master, rig.slave);
	}

	SIM_EXPECT(LogHoldsInOrder(logAtSlave, masterPayloads));
	SIM_EXPECT(LogHoldsInOrder(logAtMaster, slavePayloads));
}


// The links take MaxPacketBytes, the smallest the builder accepts (61, issue #187), and the payload is 48 bytes, the most PayloadBytes(48)
// takes. The data packets cross at 54 bytes in both directions, master to slave as writes and slave to master as frame reads, each at
// most MaxPacketBytes, and the payload goes both ways and arrives intact.
void TestLargestPacketBothWays() {
	ResetChain();
	ReliableRig rig;
	ChainWire wire;
	std::vector<std::array<uint8, 48>> masterPayloads{PayloadOf(0x21, 0)};
	std::vector<std::array<uint8, 48>> slavePayloads{PayloadOf(0x91, 0)};
	SIM_EXPECT(rig.master.Send(masterPayloads[0]) == ResultStatus::ok);
	SIM_EXPECT(rig.slave.Send(slavePayloads[0]) == ResultStatus::ok);
	while (chainPumps < chainPumpBound && (logAtMaster.payloads.size() < 1 || logAtSlave.payloads.size() < 1)) {
		PumpChain(rig.bus, rig.master, rig.slave);
		RecordWire(rig.masterPort, wire);
	}

	SIM_EXPECT(chainPumps < chainPumpBound);
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpChain(rig.bus, rig.master, rig.slave);
		RecordWire(rig.masterPort, wire);
	}

	// Checked after the settle window, so a late duplicate or a late packet is seen. Shorter packets (the acknowledgements, 5 bytes on this
	// run) cross too, so the smallest packet is not checked; the 54-byte data packets are.
	SIM_EXPECT(LogHoldsInOrder(logAtSlave, masterPayloads));
	SIM_EXPECT(LogHoldsInOrder(logAtMaster, slavePayloads));
	SIM_EXPECT(wire.writes.atDataBytes > 0);
	SIM_EXPECT(wire.frameReads.atDataBytes > 0);
	SIM_EXPECT(wire.writes.largest == chainDataPacketBytes);
	SIM_EXPECT(wire.frameReads.largest == chainDataPacketBytes);
	SIM_EXPECT(wire.writes.largest <= i2cChainMaxPacketBytes);
	SIM_EXPECT(wire.frameReads.largest <= i2cChainMaxPacketBytes);
}


// The faults of the I2C wire, one before each fourth transfer from the third on, in turn. Ten payloads each way arrive once and in order,
// every fault kind applies at least once, and at least one CRC drop is counted over both sides.
void TestReliableOverFaults() {
	ResetChain();
	InOrderRig rig;
	chainFaultsOn = true;
	std::vector<std::array<uint8, 48>> masterPayloads;
	std::vector<std::array<uint8, 48>> slavePayloads;
	for (std::size_t index = 0; index < 10; index++) {
		masterPayloads.push_back(PayloadOf(0x30, index));
		slavePayloads.push_back(PayloadOf(0xB0, index));
	}

	std::size_t masterSent = 0;
	std::size_t slaveSent = 0;
	while (chainPumps < chainPumpBound && (logAtMaster.payloads.size() < 10 || logAtSlave.payloads.size() < 10)) {
		if (masterSent < 10 && rig.master.Send(masterPayloads[masterSent]) == ResultStatus::ok) {
			masterSent++;
		}

		if (slaveSent < 10 && rig.slave.Send(slavePayloads[slaveSent]) == ResultStatus::ok) {
			slaveSent++;
		}

		PumpChain(rig.bus, rig.master, rig.slave);
	}

	SIM_EXPECT(masterSent == 10);
	SIM_EXPECT(slaveSent == 10);
	SIM_EXPECT(chainPumps < chainPumpBound);

	// Each kind changed a transfer by the time the payloads finished: the bus counts the faults that applied, not the ones scheduled.
	SIM_EXPECT(rig.bus.AppliedFaults(FakeI2cFault::AddressNack) >= 1);
	SIM_EXPECT(rig.bus.AppliedFaults(FakeI2cFault::WriteNack) >= 1);
	SIM_EXPECT(rig.bus.AppliedFaults(FakeI2cFault::ReadError) >= 1);
	SIM_EXPECT(rig.bus.AppliedFaults(FakeI2cFault::ReadCutShort) >= 1);
	SIM_EXPECT(rig.bus.AppliedFaults(FakeI2cFault::CorruptRead) >= 1);
	chainFaultsOn = false;
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpChain(rig.bus, rig.master, rig.slave);
	}

	SIM_EXPECT(LogHoldsInOrder(logAtSlave, masterPayloads));
	SIM_EXPECT(LogHoldsInOrder(logAtMaster, slavePayloads));
	uint32 crcDrops = rig.master.Drops().transformError + rig.slave.Drops().transformError;
	SIM_EXPECT(crcDrops >= 1);
}


// The router, with a master link to 0x42 and one to 0x43 on one master bus, reaches two slaves with their own addresses.
// Each slave first sends to the router, which learns it on its port. Then the router sends to each slave: each payload reaches that slave
// only, and each slave's reply reaches the router, with the peer of that slave.
void TestRouterReachesTwoSlaves() {
	ResetChain();
	FakeI2cBus bus;
	FakeI2cSlavePort slavePortA;
	FakeI2cSlavePort slavePortB;
	FakeI2cMasterPort masterPort{bus};
	Vub::I2cMasterBus<FakeI2cMasterPort> masterBus{masterPort};
	bus.AttachSlave(chainSlaveAddress, slavePortA);
	bus.AttachSlave(chainOtherSlaveAddress, slavePortB);
	ChainMasterLink routerLinkA{masterBus, chainSlaveAddress};
	ChainMasterLink routerLinkB{masterBus, chainOtherSlaveAddress};
	ChainSlaveLink slaveLinkA{slavePortA};
	ChainSlaveLink slaveLinkB{slavePortB};
	RouterStack router(routerLinkA, routerLinkB);
	AddressedSlaveStack slaveA(slaveLinkA);
	AddressedSlaveBStack slaveB(slaveLinkB);
	SIM_EXPECT(router.SetAddress(Vub::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(slaveA.SetAddress(Vub::Node<1>{{0x02}}) == ResultStatus::ok);
	SIM_EXPECT(slaveB.SetAddress(Vub::Node<1>{{0x03}}) == ResultStatus::ok);
	Result<Vub::PeerRef<1>> routerAtA = slaveA.Peers().Add(Vub::Node<1>{{0x01}});
	Result<Vub::PeerRef<1>> routerAtB = slaveB.Peers().Add(Vub::Node<1>{{0x01}});
	SIM_EXPECT(routerAtA.IsOk());
	SIM_EXPECT(routerAtB.IsOk());

	// Each slave says hello to the router, so the router learns both and their ports.
	Vub::AddressMeta helloA;
	helloA.peer = routerAtA.Value().index;
	Vub::AddressMeta helloB;
	helloB.peer = routerAtB.Value().index;
	const std::array<uint8, 1> helloFromA{0xA1};
	const std::array<uint8, 1> helloFromB{0xB1};
	SIM_EXPECT(slaveA.Send(helloFromA, helloA) == ResultStatus::ok);
	SIM_EXPECT(slaveB.Send(helloFromB, helloB) == ResultStatus::ok);
	while (chainPumps < chainPumpBound && logAtRouter.payloads.size() < 2) {
		PumpChain(bus, router, slaveA, slaveB);
	}

	SIM_EXPECT(chainPumps < chainPumpBound);
	SIM_EXPECT(logAtRouter.payloads.size() == 2);
	uint8 peerOfA = Vub::NoPeerIndex;
	uint8 peerOfB = Vub::NoPeerIndex;
	for (std::size_t index = 0; index < logAtRouter.payloads.size(); index++) {
		if (PayloadIs(logAtRouter.payloads[index], 0xA1)) {
			peerOfA = logAtRouter.peers[index];
		}

		if (PayloadIs(logAtRouter.payloads[index], 0xB1)) {
			peerOfB = logAtRouter.peers[index];
		}
	}

	SIM_EXPECT(peerOfA != Vub::NoPeerIndex);
	SIM_EXPECT(peerOfB != Vub::NoPeerIndex);
	SIM_EXPECT(peerOfA != peerOfB);

	// The router sends to 0x02: only slave A takes it.
	Vub::AddressMeta toA;
	toA.peer = peerOfA;
	const std::array<uint8, 1> toSlaveA{0x5A};
	SIM_EXPECT(router.Send(toSlaveA, toA) == ResultStatus::ok);
	while (chainPumps < chainPumpBound && logAtSlaveA.payloads.size() < 1) {
		PumpChain(bus, router, slaveA, slaveB);
	}

	SIM_EXPECT(chainPumps < chainPumpBound);
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpChain(bus, router, slaveA, slaveB);
	}

	SIM_EXPECT(logAtSlaveA.payloads.size() == 1 && PayloadIs(logAtSlaveA.payloads[0], 0x5A));
	SIM_EXPECT(logAtSlaveB.payloads.size() == 0);

	// The router sends to 0x03: only slave B takes it.
	Vub::AddressMeta toB;
	toB.peer = peerOfB;
	const std::array<uint8, 1> toSlaveB{0x5B};
	SIM_EXPECT(router.Send(toSlaveB, toB) == ResultStatus::ok);
	while (chainPumps < chainPumpBound && logAtSlaveB.payloads.size() < 1) {
		PumpChain(bus, router, slaveA, slaveB);
	}

	SIM_EXPECT(chainPumps < chainPumpBound);
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpChain(bus, router, slaveA, slaveB);
	}

	SIM_EXPECT(logAtSlaveB.payloads.size() == 1 && PayloadIs(logAtSlaveB.payloads[0], 0x5B));
	SIM_EXPECT(logAtSlaveA.payloads.size() == 1);

	// Each slave replies to the router, with its own peer index of the router.
	const std::array<uint8, 1> replyFromA{0x6A};
	const std::array<uint8, 1> replyFromB{0x6B};
	Vub::AddressMeta replyA;
	replyA.peer = routerAtA.Value().index;
	Vub::AddressMeta replyB;
	replyB.peer = routerAtB.Value().index;
	SIM_EXPECT(slaveA.Send(replyFromA, replyA) == ResultStatus::ok);
	SIM_EXPECT(slaveB.Send(replyFromB, replyB) == ResultStatus::ok);
	while (chainPumps < chainPumpBound && logAtRouter.payloads.size() < 4) {
		PumpChain(bus, router, slaveA, slaveB);
	}

	SIM_EXPECT(chainPumps < chainPumpBound);
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpChain(bus, router, slaveA, slaveB);
	}

	SIM_EXPECT(logAtRouter.payloads.size() == 4);
	bool replyOfAArrived = false;
	bool replyOfBArrived = false;
	for (std::size_t index = 0; index < logAtRouter.payloads.size(); index++) {
		if (PayloadIs(logAtRouter.payloads[index], 0x6A)) {
			replyOfAArrived = logAtRouter.peers[index] == peerOfA;
		}

		if (PayloadIs(logAtRouter.payloads[index], 0x6B)) {
			replyOfBArrived = logAtRouter.peers[index] == peerOfB;
		}
	}

	SIM_EXPECT(replyOfAArrived);
	SIM_EXPECT(replyOfBArrived);
}


// The bus, the slave link and the master link alone, with no stack. The members are built in this order.
struct LinkPairRig {
	FakeI2cBus bus;
	FakeI2cSlavePort slavePort;
	FakeI2cMasterPort masterPort{bus};
	Vub::I2cMasterBus<FakeI2cMasterPort> masterBus{masterPort};
	ChainMasterLink masterLink{masterBus, chainSlaveAddress};
	ChainSlaveLink slaveLink{slavePort};


	LinkPairRig() {
		bus.AttachSlave(chainSlaveAddress, slavePort);
	}
};


// Whether a received packet is exactly the bytes sent: the same length, and each byte equal.
bool ExactPacket(const std::vector<uint8>& packet, const std::array<uint8, i2cChainMaxPacketBytes>& sent) {
	if (packet.size() != sent.size()) {
		return false;
	}

	for (std::size_t index = 0; index < sent.size(); index++) {
		if (packet[index] != sent[index]) {
			return false;
		}
	}

	return true;
}


// One step of the pair: the master's Poll runs its status and frame reads, the bus runs its one transfer, and the time advances by 1 ms.
void PumpLinkPair(LinkPairRig& rig, Vub::Receiver masterReceiver) {
	rig.masterLink.Poll(masterReceiver);
	rig.bus.Step();
	System::tickLow = System::tickLow + chainPumpMs;
	chainPumps++;
}


// A packet of exactly MaxPacketBytes goes from the master to the slave, and then one goes from the slave to the master, through the
// master's Poll. Each arrives intact, and neither link counts a packet as too long.
void TestLinkPairCarriesMaxPacketBothWays() {
	ResetChain();
	LinkPairRig rig;
	PacketRecord atMaster;
	PacketRecord atSlave;
	Vub::Receiver masterReceiver = PacketRecordReceiver(atMaster);
	rig.slaveLink.SetReceiver(PacketRecordReceiver(atSlave));

	std::array<uint8, i2cChainMaxPacketBytes> toSlave{};
	std::array<uint8, i2cChainMaxPacketBytes> toMaster{};
	for (std::size_t index = 0; index < i2cChainMaxPacketBytes; index++) {
		toSlave[index] = static_cast<uint8>(index + 1);
		toMaster[index] = static_cast<uint8>(0x80 + index);
	}

	// The master's Send is busy until its link is up, so it is sent once the first status has brought the link up.
	bool sentToSlave = false;
	while (chainPumps < chainPumpBound && atSlave.packets.size() < 1) {
		if (!sentToSlave && rig.masterLink.Send(toSlave) == ResultStatus::ok) {
			sentToSlave = true;
		}

		PumpLinkPair(rig, masterReceiver);
	}

	SIM_EXPECT(sentToSlave);
	SIM_EXPECT(chainPumps < chainPumpBound);
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpLinkPair(rig, masterReceiver);
	}

	// The slave's packet waits for the master's next status read, then the master's frame read takes it.
	SIM_EXPECT(rig.slaveLink.Send(toMaster) == ResultStatus::ok);
	while (chainPumps < chainPumpBound && atMaster.packets.size() < 1) {
		PumpLinkPair(rig, masterReceiver);
	}

	SIM_EXPECT(chainPumps < chainPumpBound);
	for (std::size_t index = 0; index < chainSettlePumps; index++) {
		PumpLinkPair(rig, masterReceiver);
	}

	// Checked after each settle, so a late duplicate shows: exactly one packet each way, and each intact.
	SIM_EXPECT(atSlave.packets.size() == 1);
	SIM_EXPECT(atMaster.packets.size() == 1);
	SIM_EXPECT(atSlave.packets.size() == 1 && ExactPacket(atSlave.packets[0], toSlave));
	SIM_EXPECT(atMaster.packets.size() == 1 && ExactPacket(atMaster.packets[0], toMaster));
	SIM_EXPECT(rig.masterLink.DroppedTooLong() == 0);
	SIM_EXPECT(rig.slaveLink.DroppedTooLong() == 0);
}


int main() {
	TestPacketsBothWaysAtOnce();
	TestLargestPacketBothWays();
	TestReliableOverFaults();
	TestRouterReachesTwoSlaves();
	TestLinkPairCarriesMaxPacketBothWays();
	return SimFinish("TestVubI2cLinkChain");
}
