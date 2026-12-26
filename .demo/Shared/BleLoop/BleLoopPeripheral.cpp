#include "BleLoopPeripheral.h"
#include <chrono>
#include <cstddef>


namespace BleLoop {


Peripheral::Peripheral(BleAdapter& bleAdapter, Console& consoleOutput, bool canEncrypt)
	: adapter(bleAdapter),
	console(consoleOutput),
	constant(constantUuid, { .read = true }, constantText, static_cast<uint16>(sizeof(constantText))),
	userDescription(userDescriptionUuid, { .read = true }, userDescriptionText, static_cast<uint16>(sizeof(userDescriptionText))) {
	service.AddCharacteristic(constant);
	service.AddCharacteristic(refreshed);
	service.AddCharacteristic(longValue);
	service.AddCharacteristic(value);
	service.AddCharacteristic(command);
	service.AddCharacteristic(fastWrite);
	service.AddCharacteristic(notifyValue);
	service.AddCharacteristic(indicateValue);
	service.AddCharacteristic(statusValue);
	notifyValue.AddDescriptor(userDescription);
	protectedTable.AddCharacteristic(protectedValue);
	protectedValue.readSecurity = BleAdapter::Security::Encrypted;
	encryptable = canEncrypt;
	status.protectedPresent = canEncrypt ? 1U : 0U;

	uint8* storage = longValue.GetStorage();
	for (std::size_t index = 0U; index < longValueSize; index++) {
		storage[index] = LongValueByte(index);
	}

	longValue.SetLength(longValueSize);
	refreshed.Set<uint32>(0U);
	value.Set<uint32>(0U);
	notifyValue.Set<uint32>(0U);
	indicateValue.Set<uint32>(0U);
	protectedValue.Set<uint32>(0U);
	OnStatusRead();

	refreshed.onRead = [this](BleAdapter::ConnectionHandle) {
		refreshedCount++;
		refreshed.Set<uint32>(refreshedCount);
	};

	command.onWrite = [this](BleAdapter::ConnectionHandle connection) {
		OnCommand(connection);
	};

	fastWrite.onWrite = [this](BleAdapter::ConnectionHandle) {
		OnFastWrite();
	};

	statusValue.onRead = [this](BleAdapter::ConnectionHandle) {
		OnStatusRead();
	};
}


void Peripheral::Serve(const OS::IThread& self) {
	if (!Start()) {
		return;
	}

	for (;;) {
		OS::tEventBits bits = events.WaitFor(std::chrono::milliseconds(1000), wakeConnected | wakeDisconnected | wakeCommand | wakeStop);
		if ((bits & wakeStop) != 0U) {
			return;
		}

		if ((bits & wakeConnected) != 0U) {
			console << "peripheral: connected, handle " << static_cast<uint32>(link) << Console::endl;
		}

		if ((bits & wakeDisconnected) != 0U) {
			console << "peripheral: disconnected, " << static_cast<uint32>(disconnections.load()) << " so far" << Console::endl;
			Result<uint32> unused = self.GetUnusedStackBytes();
			if (unused.IsOk()) {
				console << "  stack peripheral: " << unused.Value() << " bytes unused" << Console::endl;
			}

			if (advertising != ResultStatus::ok) {
				console << "peripheral: advertising did not restart, status " << static_cast<uint32>(advertising.load()) << Console::endl;
				return;
			}
		}

		if ((bits & wakeCommand) != 0U) {
			pendingLock.Lock(OS::Mutex::waitForEver);
			Command order = pending;
			BleAdapter::ConnectionHandle connection = pendingConnection;
			pendingLock.UnLock();
			Execute(order, connection);
		}
	}
}


void Peripheral::Stop() {
	stopping = true;
	events.Signal(wakeStop);
}


Status Peripheral::Counts() const {
	return status;
}


bool Peripheral::Start() {
	adapter.onEvent = [this](BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
		OnEvent(event, connection);
	};

	ResultStatus added = adapter.AddService(service);
	if (added != ResultStatus::ok) {
		console << "set-up failed: the service, status " << static_cast<uint32>(added) << Console::endl;
		return false;
	}

	if (encryptable) {
		added = adapter.AddService(protectedTable);
		if (added != ResultStatus::ok) {
			console << "set-up failed: the protected service, status " << static_cast<uint32>(added) << Console::endl;
			return false;
		}
	}

	ResultStatus started = adapter.SetParameters({ .deviceName = peripheralName });
	if (started != ResultStatus::ok) {
		console << "set-up failed: the radio, status " << static_cast<uint32>(started) << Console::endl;
		return false;
	}

	Advertise();
	if (advertising != ResultStatus::ok) {
		console << "set-up failed: advertising, status " << static_cast<uint32>(advertising.load()) << Console::endl;
		return false;
	}

	return true;
}


void Peripheral::Advertise() {
	advertising = adapter.StartAdvertising({ .serviceUuids = &serviceUuid, .serviceUuidCount = 1U });
}


// Runs in the host task. It counts the connection and wakes the thread. The advertising starts again right here, in the event, as an
// application does it: a port that still holds the old connection at this moment would refuse it.
void Peripheral::OnEvent(BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
	if (event == BleAdapter::Event::Connected) {
		link = connection;
		status.connections++;
		events.Signal(wakeConnected);
	} else if (event == BleAdapter::Event::Disconnected) {
		link = BleAdapter::invalidConnection;
		disconnections++;
		Advertise();
		events.Signal(wakeDisconnected);
	}
}


// Runs in the host task. The command is copied, and the thread sends the numbers.
void Peripheral::OnCommand(BleAdapter::ConnectionHandle connection) {
	Result<Command> received = command.Get<Command>();
	if (received.IsErr()) {
		return;
	}

	if (received.Value().count > maxCommandCount) {
		status.rejectedCommands++;
		return;
	}

	pendingLock.Lock(OS::Mutex::waitForEver);
	pending = received.Value();
	pendingConnection = connection;
	pendingLock.UnLock();
	events.Signal(wakeCommand);
}


// Runs in the host task. A write is in order when its number is the next one; the payload must hold the bytes of its number.
void Peripheral::OnFastWrite() {
	const uint8* bytes = fastWrite.GetValue();
	status.fastWrites++;
	if (fastWrite.GetLength() != fastWriteSize) {
		status.fastWritesCorrupt++;
		return;
	}

	uint16 number = ByteConverter::Get<uint16, ByteOrder::little>(bytes, 0U);
	if (number != status.nextFastWrite) {
		status.fastWritesOutOfOrder++;
	}

	status.nextFastWrite = static_cast<uint16>(number + 1U);
	for (std::size_t index = fastPayloadStart; index < fastWriteSize; index++) {
		if (bytes[index] != FastPayloadByte(number, index)) {
			status.fastWritesCorrupt++;
			return;
		}
	}
}


// Runs in the host task, when the central reads the status. The two counts that the thread shares are copied here.
void Peripheral::OnStatusRead() {
	Status snapshot = status;
	snapshot.commandsDone = commandsDone.load();
	snapshot.disconnections = disconnections.load();
	statusValue.Set<Status>(snapshot);
}


void Peripheral::Execute(const Command& order, BleAdapter::ConnectionHandle connection) {
	if (order.operation == operationDisconnect) {
		adapter.Disconnect(connection);
	} else if (order.operation == operationNotify || order.operation == operationIndicate) {
		BleAdapter::Characteristic& target = (order.operation == operationNotify) ? notifyValue : indicateValue;
		for (uint32 number = 0U; number < order.count && Current(connection); number++) {
			if (!SendNumber(target, number, connection)) {
				break;
			}
		}
	} else if (order.operation == operationProtectedNotify && encryptable) {
		for (uint32 number = 0U; number < order.count && Current(connection); number++) {
			if (!SendNumber(protectedValue, number, connection)) {
				break;
			}
		}
	}

	commandsDone++;
}


// Sends one number to the subscribed peers. A refusal with busy or outOfMemory is not a loss: the send is repeated after a short sleep.
bool Peripheral::SendNumber(BleAdapter::Characteristic& target, uint32 number, BleAdapter::ConnectionHandle connection) {
	target.Set<uint32>(number);
	for (uint32 refusals = 0U; refusals < refusalLimit && Current(connection); refusals++) {
		ResultStatus sent = adapter.Notify(target);
		if (sent == ResultStatus::ok) {
			return true;
		}

		if (sent != ResultStatus::busy && sent != ResultStatus::outOfMemory) {
			console << "peripheral: send of " << number << " failed, status " << static_cast<uint32>(sent) << Console::endl;
			return false;
		}

		OS::IThread::Sleep(std::chrono::milliseconds(refusalSleepMs));
	}

	console << "peripheral: send of " << number << " given up after " << refusalLimit << " refusals" << Console::endl;
	return false;
}


// True while the connection that asked for the sends is up, and no stop was asked for.
bool Peripheral::Current(BleAdapter::ConnectionHandle connection) const {
	return !stopping.load() && link.load() == connection;
}


}
