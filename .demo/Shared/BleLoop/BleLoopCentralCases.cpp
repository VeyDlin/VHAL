#include "BleLoopCentral.h"
#include <chrono>
#include <cstring>
#include <initializer_list>


namespace BleLoop {
namespace {


// The number written to the value characteristic, and checked by reading it back.
constexpr uint32 writtenWord = 0x5A17C0DEU;

// The byte written by the write that is too long for the value characteristic.
constexpr uint8 tooLongByte = 0xEEU;

// The time between two polls of the status while the peripheral finishes its silent sends.
constexpr uint32 pollMs = 10U;

// The time of a retry of a write without response that the stack refused with busy or outOfMemory.
constexpr uint32 refusalMs = 1U;


struct ExpectedCharacteristic {
	BleAdapter::Uuid uuid;
	BleAdapter::Properties properties;
};


// The characteristics of the peripheral, in the order it adds them to the service.
constexpr std::array<ExpectedCharacteristic, 9U> expectedCharacteristics = { {
	{ constantUuid, { .read = true } },
	{ refreshedUuid, { .read = true } },
	{ longUuid, { .read = true } },
	{ valueUuid, { .read = true, .write = true } },
	{ commandUuid, { .write = true } },
	{ fastWriteUuid, { .writeWithoutResponse = true } },
	{ notifyUuid, { .read = true, .notify = true } },
	{ indicateUuid, { .read = true, .indicate = true } },
	{ statusUuid, { .read = true } }
} };


bool SameProperties(const BleAdapter::Properties& actual, const BleAdapter::Properties& expected) {
	return actual.read == expected.read
		&& actual.write == expected.write
		&& actual.writeWithoutResponse == expected.writeWithoutResponse
		&& actual.notify == expected.notify
		&& actual.indicate == expected.indicate;
}


// The properties as a mask: read 1, write 2, write without response 4, notify 8, indicate 16.
uint32 PropertyMask(const BleAdapter::Properties& properties) {
	uint32 mask = 0U;
	if (properties.read) {
		mask |= 0x01U;
	}

	if (properties.write) {
		mask |= 0x02U;
	}

	if (properties.writeWithoutResponse) {
		mask |= 0x04U;
	}

	if (properties.notify) {
		mask |= 0x08U;
	}

	if (properties.indicate) {
		mask |= 0x10U;
	}

	return mask;
}


// Prints the address as six hexadecimal pairs with colons.
void PrintAddress(Console& console, const MacAddress& address) {
	const char digits[] = "0123456789ABCDEF";
	char text[18] = {};
	for (std::size_t index = 0U; index < MacAddress::size; index++) {
		text[index * 3U] = digits[address.bytes[index] >> 4U];
		text[index * 3U + 1U] = digits[address.bytes[index] & 0xFU];
		if (index + 1U < MacAddress::size) {
			text[index * 3U + 2U] = ':';
		}
	}

	console << text;
}


}


void Central::CaseScan() {
	Reason reason;
	if (!FindPeer(reason)) {
		Fail("scan", reason);
		return;
	}

	console << "  peripheral at ";
	PrintAddress(console, peer.address);
	console << Console::endl;
	Pass("scan");
}


void Central::CaseConnect() {
	Reason reason;
	if (!Attach(reason)) {
		Fail("connect", reason);
		return;
	}

	Result<uint16> mtu = adapter.GetMtu(link);
	if (mtu.IsErr()) {
		Fail("connect", Reason().Text("GetMtu failed"));
		return;
	}

	if (mtu.Value() < 23U) {
		Fail("connect", reason.Text("the MTU is ").Number(mtu.Value()).Text(", below 23"));
		return;
	}

	console << "  connected, handle " << static_cast<uint32>(link) << ", MTU " << static_cast<uint32>(mtu.Value()) << Console::endl;
	Pass("connect");
}


void Central::CaseDiscover() {
	Reason reason;
	if (!Reconnect(reason)) {
		Fail("discover", reason);
		return;
	}

	if (!Discover(reason)) {
		Fail("discover", reason);
		return;
	}

	for (std::size_t index = 0U; index < remoteCount; index++) {
		const BleAdapter::RemoteCharacteristic& found = remote[index];
		const ExpectedCharacteristic& expected = expectedCharacteristics[index];
		if (found.uuid != expected.uuid) {
			Fail("discover", reason.Text("characteristic ").Number(static_cast<uint32>(index)).Text(" has another UUID"));
			return;
		}

		if (!SameProperties(found.properties, expected.properties)) {
			reason.Text("characteristic ").Number(static_cast<uint32>(index)).Text(" has properties ").Number(PropertyMask(found.properties))
				.Text(", expected ").Number(PropertyMask(expected.properties));
			Fail("discover", reason);
			return;
		}

		console << "  characteristic " << static_cast<uint32>(index) << ", properties " << PropertyMask(found.properties)
			<< ", value handle " << static_cast<uint32>(found.valueHandle) << Console::endl;
	}

	if (!DiscoverSubscribable(reason)) {
		Fail("discover", reason);
		return;
	}

	// The status at this connection is the baseline of the counts that the disconnect case compares. The central starts its own count here.
	if (!ReadStatus(baseline, reason)) {
		Fail("discover", reason);
		return;
	}

	connectEvents = 0U;
	disconnectEvents = 0U;
	Pass("discover");
}


void Central::CaseRead() {
	Reason reason;
	if (!RequireLink(reason)) {
		Fail("read", reason);
		return;
	}
	uint16 count = 0U;
	if (!ReadValue(constantIndex, std::span<uint8>(constantBuffer), count, reason)) {
		Fail("read", reason);
		return;
	}

	if (count != sizeof(constantText) || std::memcmp(constantBuffer, constantText, sizeof(constantText)) != 0) {
		Fail("read", reason.Text("the constant is ").Number(count).Text(" bytes, or its text differs"));
		return;
	}

	// The refreshed value changes with each read, so the second read is the first plus one.
	if (!ReadValue(refreshedIndex, std::span<uint8>(valueBuffer), count, reason)) {
		Fail("read", reason);
		return;
	}

	uint32 first = ByteConverter::Get<uint32, ByteOrder::little>(valueBuffer, 0U);
	if (!ReadValue(refreshedIndex, std::span<uint8>(valueBuffer), count, reason)) {
		Fail("read", reason);
		return;
	}

	uint32 second = ByteConverter::Get<uint32, ByteOrder::little>(valueBuffer, 0U);
	if (second != first + 1U) {
		Fail("read", reason.Text("the refreshed value went from ").Number(first).Text(" to ").Number(second).Text(", expected ")
			.Number(first + 1U));
		return;
	}

	// The 200-byte value is longer than one PDU, so it is read in parts by the stack. It must come back whole.
	if (!ReadValue(longIndex, std::span<uint8>(readBuffer), count, reason)) {
		Fail("read", reason);
		return;
	}

	if (count != longValueSize) {
		Fail("read", reason.Text("the 200-byte value came back with ").Number(count).Text(" bytes"));
		return;
	}

	for (std::size_t index = 0U; index < longValueSize; index++) {
		if (readBuffer[index] != LongValueByte(index)) {
			Fail("read", reason.Text("the 200-byte value differs at byte ").Number(static_cast<uint32>(index)));
			return;
		}
	}

	console << "  constant " << static_cast<uint32>(sizeof(constantText)) << " bytes, refreshed " << first << " then " << second
		<< ", long value " << static_cast<uint32>(longValueSize) << " bytes" << Console::endl;
	Pass("read");
}


void Central::CaseWrite() {
	Reason reason;
	if (!RequireLink(reason)) {
		Fail("write", reason);
		return;
	}
	ByteConverter::Put<uint32, ByteOrder::little>(valueBuffer, 0U, writtenWord);
	BeginOperation();
	ResultStatus status = Complete(adapter.WriteCharacteristic(link, remote[valueIndex], std::span<const uint8>(valueBuffer),
		[this](ResultStatus done) {
			OnCompletion(done);
		}), timeouts.operationMs);

	if (!Expect(status, "write", reason)) {
		Fail("write", reason);
		return;
	}

	uint16 count = 0U;
	if (!ReadValue(valueIndex, std::span<uint8>(writeBuffer), count, reason)) {
		Fail("write", reason);
		return;
	}

	if (count != numberSize || std::memcmp(writeBuffer, valueBuffer, numberSize) != 0) {
		Fail("write", reason.Text("the value read back after the write differs"));
		return;
	}

	// A write of eight bytes into the four-byte value must be refused, and the value must not change.
	for (std::size_t index = 0U; index < sizeof(longWriteBuffer); index++) {
		longWriteBuffer[index] = tooLongByte;
	}

	BeginOperation();
	status = Complete(adapter.WriteCharacteristic(link, remote[valueIndex], std::span<const uint8>(longWriteBuffer),
		[this](ResultStatus done) {
			OnCompletion(done);
		}), timeouts.operationMs);

	if (status == ResultStatus::ok) {
		Fail("write", reason.Text("a write of ").Number(static_cast<uint32>(sizeof(longWriteBuffer))).Text(" bytes into a ")
			.Number(static_cast<uint32>(numberSize)).Text("-byte value was accepted"));
		return;
	}

	if (!ReadValue(valueIndex, std::span<uint8>(writeBuffer), count, reason)) {
		Fail("write", reason);
		return;
	}

	if (count != numberSize || std::memcmp(writeBuffer, valueBuffer, numberSize) != 0) {
		Fail("write", reason.Text("the value changed after the refused write"));
		return;
	}

	console << "  write of " << static_cast<uint32>(numberSize) << " bytes read back, write of " << static_cast<uint32>(sizeof(longWriteBuffer))
		<< " bytes refused with status " << static_cast<uint32>(status) << Console::endl;
	Pass("write");
}


void Central::CaseWriteWithoutResponse() {
	Reason reason;
	if (!RequireLink(reason)) {
		Fail("writeWithoutResponse", reason);
		return;
	}
	Status before;
	if (!ReadStatus(before, reason)) {
		Fail("writeWithoutResponse", reason);
		return;
	}

	// The numbers go on from the peripheral's next expected number, so the case also passes after a restart of the central.
	for (uint32 number = 0U; number < fastWriteCount; number++) {
		uint16 sequence = static_cast<uint16>(before.nextFastWrite + number);
		ByteConverter::Put<uint16, ByteOrder::little>(writeBuffer, 0U, sequence);
		for (std::size_t index = fastPayloadStart; index < fastWriteSize; index++) {
			writeBuffer[index] = FastPayloadByte(sequence, index);
		}

		// A refusal with busy or outOfMemory is not a loss: the write is repeated after a short sleep, within the operation limit.
		ResultStatus sent = ResultStatus::busy;
		for (uint32 attempt = 0U; attempt < timeouts.operationMs; attempt++) {
			sent = adapter.WriteCharacteristicWithoutResponse(link, remote[fastWriteIndex], std::span<const uint8>(writeBuffer));
			if (sent != ResultStatus::busy && sent != ResultStatus::outOfMemory) {
				break;
			}

			OS::IThread::Sleep(std::chrono::milliseconds(refusalMs));
		}

		if (sent != ResultStatus::ok) {
			Fail("writeWithoutResponse", reason.Text("write ").Number(number).Text(" refused with status ")
				.Number(static_cast<uint32>(sent)));
			return;
		}
	}

	// The read goes after the writes on the same link, so the peripheral has counted them when the status comes back.
	Status after;
	if (!ReadStatus(after, reason)) {
		Fail("writeWithoutResponse", reason);
		return;
	}

	uint16 counted = static_cast<uint16>(after.fastWrites - before.fastWrites);
	uint16 outOfOrder = static_cast<uint16>(after.fastWritesOutOfOrder - before.fastWritesOutOfOrder);
	uint16 corrupt = static_cast<uint16>(after.fastWritesCorrupt - before.fastWritesCorrupt);
	if (counted != fastWriteCount || outOfOrder != 0U || corrupt != 0U) {
		Fail("writeWithoutResponse", reason.Text("the peripheral counted ").Number(counted).Text(" of ").Number(fastWriteCount)
			.Text(" writes, ").Number(outOfOrder).Text(" out of order, ").Number(corrupt).Text(" corrupt"));
		return;
	}

	console << "  " << static_cast<uint32>(fastWriteCount) << " writes of " << static_cast<uint32>(fastWriteSize)
		<< " bytes, the peripheral counted them in order" << Console::endl;
	Pass("writeWithoutResponse");
}


void Central::CaseNotify() {
	Reason reason;
	if (!RequireLink(reason)) {
		Fail("notify", reason);
		return;
	}
	ClearArrivals();
	BeginOperation();
	ResultStatus status = Complete(adapter.Subscribe(link, remote[notifyIndex], false, [this](ResultStatus done) {
		OnCompletion(done);
	}), timeouts.operationMs);

	if (!Expect(status, "subscribe", reason)) {
		Fail("notify", reason);
		return;
	}

	if (!WriteCommand(operationNotify, notifyCount, reason)) {
		Release(remote[notifyIndex]);
		Fail("notify", reason);
		return;
	}

	Await([this]() {
		return arrivalTotal.load() >= notifyCount || arrivalOverflow.load() > 0U || !linkUp.load();
	}, timeouts.arrivalMs);

	bool checked = CheckArrivals(notifyCount, false, reason);
	if (!checked && !linkUp.load()) {
		reason.Text(" (connection lost)");
	}

	if (!checked) {
		Release(remote[notifyIndex]);
		Fail("notify", reason);
		return;
	}

	console << "  " << static_cast<uint32>(notifyCount) << " numbers in order" << Console::endl;
	Pass("notify");
}


void Central::CaseIndicate() {
	Reason reason;
	if (!RequireLink(reason)) {
		Fail("indicate", reason);
		return;
	}
	ClearArrivals();
	BeginOperation();
	ResultStatus status = Complete(adapter.Subscribe(link, remote[indicateIndex], true, [this](ResultStatus done) {
		OnCompletion(done);
	}), timeouts.operationMs);

	if (!Expect(status, "subscribe", reason)) {
		Fail("indicate", reason);
		return;
	}

	if (!WriteCommand(operationIndicate, indicateCount, reason)) {
		Release(remote[indicateIndex]);
		Fail("indicate", reason);
		return;
	}

	Await([this]() {
		return arrivalTotal.load() >= indicateCount || arrivalOverflow.load() > 0U || !linkUp.load();
	}, timeouts.arrivalMs);

	bool checked = CheckArrivals(indicateCount, true, reason);
	if (!checked && !linkUp.load()) {
		reason.Text(" (connection lost)");
	}

	Release(remote[indicateIndex]);
	if (!checked) {
		Fail("indicate", reason);
		return;
	}

	console << "  " << static_cast<uint32>(indicateCount) << " indications in order, each one confirmed" << Console::endl;
	Pass("indicate");
}


// The numbers after the unsubscribe: the peripheral sends silentCount more, and the central counts any that arrive. The status is read until
// the peripheral has finished the sends, and a read goes after the sends on the link, so the arrivals are complete when the status comes back.
void Central::CaseUnsubscribe() {
	Reason reason;
	if (!RequireLink(reason)) {
		Fail("unsubscribe", reason);
		return;
	}
	Status before;
	if (!ReadStatus(before, reason)) {
		Fail("unsubscribe", reason);
		return;
	}

	BeginOperation();
	ResultStatus status = Complete(adapter.Unsubscribe(link, remote[notifyIndex], [this](ResultStatus done) {
		afterUnsubscribe = true;
		OnCompletion(done);
	}), timeouts.operationMs);

	afterUnsubscribe = true;
	if (!Expect(status, "unsubscribe", reason)) {
		Fail("unsubscribe", reason);
		return;
	}

	if (!WriteCommand(operationNotify, silentCount, reason)) {
		Fail("unsubscribe", reason);
		return;
	}

	if (!AwaitPeripheralDone(before, reason)) {
		Fail("unsubscribe", reason);
		return;
	}

	if (strayArrivals > 0U) {
		Fail("unsubscribe", reason.Number(strayArrivals).Text(" values arrived after the unsubscribe completed"));
		return;
	}

	console << "  " << static_cast<uint32>(silentCount) << " numbers sent after the unsubscribe, none arrived" << Console::endl;
	Pass("unsubscribe");
}


// The disconnects and the reconnects. The central drops the link, then the peripheral drops it on a command. Each time the peripheral has
// restarted its advertising from the Disconnected event, and the central finds it again by a scan. The last connection reads the status of the
// peripheral, and its counts are compared with the central's own counts since the baseline.
void Central::CaseDisconnect() {
	Reason reason;
	if (!RequireLink(reason)) {
		Fail("disconnect", reason);
		return;
	}

	if (!DropLink(reason)) {
		Fail("disconnect", reason);
		return;
	}

	if (!FindPeer(reason) || !Attach(reason)) {
		Fail("disconnect", reason);
		return;
	}

	Reason commandReason;
	bool written = WriteCommand(operationDisconnect, 0U, commandReason);
	if (!Await([this]() {
		return !linkUp.load();
	}, timeouts.operationMs)) {
		Reason failure;
		if (written) {
			failure.Text("the peripheral's disconnect did not end the link within ").Number(timeouts.operationMs).Text(" ms");
		} else {
			failure.Text(commandReason.Get());
		}

		DropLink(reason);
		Fail("disconnect", failure);
		return;
	}

	if (!FindPeer(reason) || !Attach(reason)) {
		Fail("disconnect", reason);
		return;
	}

	if (!Discover(reason)) {
		Fail("disconnect", reason);
		return;
	}

	Status status;
	if (!ReadStatus(status, reason)) {
		Fail("disconnect", reason);
		return;
	}

	uint32 connections = static_cast<uint16>(status.connections - baseline.connections);
	uint32 disconnections = static_cast<uint16>(status.disconnections - baseline.disconnections);
	if (connections != connectEvents || disconnections != disconnectEvents) {
		DropLink(reason);
		Fail("disconnect", Reason().Text("the peripheral counted ").Number(connections).Text(" connections and ").Number(disconnections)
			.Text(" disconnections, the central ").Number(connectEvents).Text(" and ").Number(disconnectEvents));
		return;
	}

	if (!DropLink(reason)) {
		Fail("disconnect", reason);
		return;
	}

	console << "  peripheral counted " << connections << " connections and " << disconnections << " disconnections, as the central did" << Console::endl;
	Pass("disconnect");
}


// Ten connections in a row, each one with a read and a disconnect. The last line gives the stack that is unused and the free heap.
void Central::CaseConnections(const OS::IThread& self) {
	Reason reason;
	uint32 completed = 0U;
	for (uint32 number = 1U; number <= connectionCount; number++) {
		uint16 count = 0U;
		bool connected = FindPeer(reason) && Attach(reason);
		if (connected && !ReadValue(constantIndex, std::span<uint8>(constantBuffer), count, reason)) {
			connected = false;
		}

		if (connected && (count != sizeof(constantText) || std::memcmp(constantBuffer, constantText, sizeof(constantText)) != 0)) {
			reason.Text("the constant differs");
			connected = false;
		}

		bool dropped = DropLink(reason);
		if (!connected || !dropped) {
			Reason failure;
			failure.Text("connection ").Number(number).Text(": ").Text(reason.Get());
			Fail("connections", failure);
			return;
		}

		completed++;
	}

	console << "  " << completed << " connections in a row" << Console::endl;

	bool stackOk = true;
	Result<uint32> unused = self.GetUnusedStackBytes();
	if (unused.IsOk()) {
		console << "  stack central: " << unused.Value() << " bytes unused" << Console::endl;
		if (unused.Value() < minimumUnusedStackBytes) {
			stackOk = false;
		}
	} else {
		console << "  stack central: not measured" << Console::endl;
	}

	Result<uint32> heap = BleLoopBoard::FreeHeapBytes();
	if (heap.IsOk()) {
		console << "  free heap " << heap.Value() << " bytes" << Console::endl;
	}

	if (!stackOk) {
		Fail("connections", reason.Text("the central has less than ").Number(minimumUnusedStackBytes).Text(" bytes of stack unused"));
		return;
	}

	Pass("connections");
}


// Reads the status until the peripheral has finished the sends of its last command, which is when its count differs from the one in before.
// The read goes after the sends on the link, so the arrivals of those sends are complete when this returns true.
bool Central::AwaitPeripheralDone(const Status& before, Reason& reason) {
	uint32 deadline = BleLoopBoard::NowMs() + timeouts.operationMs;
	Status after;
	for (;;) {
		if (!ReadStatus(after, reason)) {
			return false;
		}

		if (after.commandsDone != before.commandsDone) {
			return true;
		}

		if (static_cast<int32>(deadline - BleLoopBoard::NowMs()) <= 0) {
			reason.Text("the peripheral did not finish its sends within ").Number(timeouts.operationMs).Text(" ms");
			return false;
		}

		OS::IThread::Sleep(std::chrono::milliseconds(pollMs));
	}
}


// Finds the protected characteristic: its service, the characteristic, and its Client Characteristic Configuration.
bool Central::DiscoverProtected(Reason& reason) {
	BeginOperation();
	ResultStatus status = Complete(adapter.DiscoverService(link, protectedServiceUuid, std::span<BleAdapter::RemoteService>(&protectedService, 1U),
		[this](ResultStatus done, uint16 count) {
			OnCount(done, count);
		}), timeouts.operationMs);

	if (!Expect(status, "protected service discovery", reason)) {
		return false;
	}

	if (operationCount != 1U) {
		reason.Text("found ").Number(operationCount).Text(" protected services, expected 1");
		return false;
	}

	BeginOperation();
	status = Complete(adapter.DiscoverCharacteristics(link, protectedService, std::span<BleAdapter::RemoteCharacteristic>(&protectedRemote, 1U),
		[this](ResultStatus done, uint16 count) {
			OnCount(done, count);
		}), timeouts.operationMs);

	if (!Expect(status, "protected characteristic discovery", reason)) {
		return false;
	}

	if (operationCount != 1U) {
		reason.Text("found ").Number(operationCount).Text(" protected characteristics, expected 1");
		return false;
	}

	BeginOperation();
	status = Complete(adapter.DiscoverDescriptors(link, protectedRemote, std::span<BleAdapter::RemoteDescriptor>(protectedDescriptors),
		[this](ResultStatus done, uint16 count) {
			OnCount(done, count);
		}), timeouts.operationMs);

	if (!Expect(status, "protected descriptor discovery", reason)) {
		return false;
	}

	if (protectedRemote.clientConfigurationHandle == 0U) {
		reason.Text("the protected characteristic has no configuration descriptor");
		return false;
	}

	protectedRemote.onNotify = [this](BleAdapter::ConnectionHandle, std::span<const uint8> value, bool indication) {
		OnArrival(value, indication);
	};
	return true;
}


// The protected value: a characteristic that notifies only, and whose reads and subscriptions need an encrypted link. A subscription
// over an open link must not deliver a value. Two outcomes pass: the subscription is refused and no value arrives, or the stack pairs by
// itself, SecurityChanged comes before the subscription completes, and all values arrive in order. A value over a link that was never
// encrypted fails the case, and so does a subscription that completes without encryption.
void Central::CaseProtected() {
	Reason reason;
	if (!linkUp.load() && (!FindPeer(reason) || !Attach(reason))) {
		Fail("protected value", reason);
		return;
	}

	Status before;
	if (!ReadStatus(before, reason)) {
		Fail("protected value", reason);
		return;
	}

	if (before.protectedPresent == 0U) {
		Skip("protected value", "the peripheral cannot encrypt");
		DropLink(reason);
		return;
	}

	if (!DiscoverProtected(reason)) {
		Fail("protected value", reason);
		DropLink(reason);
		return;
	}

	ClearArrivals();
	uint32 securityBefore = securityChanges.load();
	securityAtCompletion = 0U;
	BeginOperation();
	ResultStatus subscribed = Complete(adapter.Subscribe(link, protectedRemote, false, [this](ResultStatus done) {
		securityAtCompletion = securityChanges.load();
		OnCompletion(done);
	}), timeouts.operationMs);

	bool accepted = subscribed == ResultStatus::ok;
	bool secured = securityAtCompletion.load() > securityBefore;

	if (!WriteCommand(operationProtectedNotify, protectedCount, reason)) {
		Fail("protected value", reason);
		DropLink(reason);
		return;
	}

	if (!AwaitPeripheralDone(before, reason)) {
		Fail("protected value", reason);
		DropLink(reason);
		return;
	}

	// An accepted subscription delivers the values before the case judges them: the wait ends at the count or at the limit.
	if (accepted) {
		Await([this]() {
			return arrivalTotal.load() >= protectedCount || arrivalOverflow.load() > 0U || !linkUp.load();
		}, timeouts.arrivalMs);
	}

	uint32 arrived = arrivalTotal.load();
	if (!accepted) {
		if (arrived > 0U) {
			Fail("protected value", reason.Number(arrived).Text(" values arrived over a link that was never encrypted (subscription status ")
				.Number(static_cast<uint32>(subscribed)).Text(")"));
		} else {
			Pass("protected value", Reason().Text("subscription refused with status ").Number(static_cast<uint32>(subscribed))
				.Text(", no value arrived"));
		}

		DropLink(reason);
		return;
	}

	if (!secured) {
		Release(protectedRemote);
		if (arrived > 0U) {
			Fail("protected value", reason.Number(arrived).Text(" values arrived over a link that was never encrypted"));
		} else {
			Fail("protected value", reason.Text("the subscription completed without encryption"));
		}

		DropLink(reason);
		return;
	}

	bool checked = CheckArrivals(protectedCount, false, reason);
	Release(protectedRemote);
	if (!checked) {
		Fail("protected value", reason);
		DropLink(reason);
		return;
	}

	Pass("protected value", Reason().Text("paired by the stack, ").Number(protectedCount).Text(" values in order"));
	DropLink(reason);
}


// Discovers the descriptors of the notify and indicate characteristics, which give the Client Characteristic Configuration that a subscription
// writes, and checks the user description of the notify characteristic.
bool Central::DiscoverSubscribable(Reason& reason) {
	for (std::size_t index : { notifyIndex, indicateIndex }) {
		BeginOperation();
		ResultStatus status = Complete(adapter.DiscoverDescriptors(link, remote[index], std::span<BleAdapter::RemoteDescriptor>(descriptors),
			[this](ResultStatus done, uint16 count) {
				OnCount(done, count);
			}), timeouts.operationMs);

		if (!Expect(status, "descriptor discovery", reason)) {
			return false;
		}

		if (remote[index].clientConfigurationHandle == 0U) {
			reason.Text("characteristic ").Number(static_cast<uint32>(index)).Text(" has no configuration descriptor");
			return false;
		}

		if (index == notifyIndex) {
			bool described = false;
			for (uint16 found = 0U; found < operationCount && found < descriptorCount; found++) {
				if (descriptors[found].uuid == userDescriptionUuid) {
					described = true;
				}
			}

			if (!described) {
				reason.Text("the notify characteristic has no user description");
				return false;
			}
		}

		console << "  characteristic " << static_cast<uint32>(index) << ", descriptors " << static_cast<uint32>(operationCount)
			<< ", configuration handle " << static_cast<uint32>(remote[index].clientConfigurationHandle) << Console::endl;
	}
	return true;
}


}
