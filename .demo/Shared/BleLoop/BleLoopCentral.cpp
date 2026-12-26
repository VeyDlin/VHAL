#include "BleLoopCentral.h"
#include "BleLoopSequence.h"
#include <chrono>
#include <cstring>


namespace BleLoop {


// The grace of a connection attempt: the attempt has its own timeout, and the wait runs a little longer than it.
namespace {
constexpr uint32 connectGraceMs = 2000U;
}


Central::Central(BleAdapter& bleAdapter, Console& consoleOutput, const Timeouts& limits)
	: adapter(bleAdapter),
	console(consoleOutput),
	timeouts(limits) {
}


ResultStatus Central::Start() {
	adapter.onEvent = [this](BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
		OnEvent(event, connection);
	};

	for (std::size_t index = 0U; index < remoteCount; index++) {
		remote[index].onNotify = [this](BleAdapter::ConnectionHandle, std::span<const uint8> value, bool indication) {
			OnArrival(value, indication);
		};
	}

	return adapter.SetParameters({});
}


void Central::Run(const OS::IThread& self) {
	ResultStatus started = Start();
	if (started != ResultStatus::ok) {
		console << "set-up failed: the radio, status " << static_cast<uint32>(started) << Console::endl;
		return;
	}

	for (uint32 round = 1U;; round++) {
		RunRound(self, round);
		OS::IThread::Sleep(std::chrono::milliseconds(timeouts.roundPauseMs));
	}
}


void Central::RunRound(const OS::IThread& self, uint32 round) {
	passCount = 0U;
	failCount = 0U;
	console << "round " << round << Console::endl;
	EnsureDisconnected();
	CaseScan();
	CaseConnect();
	CaseDiscover();
	CaseRead();
	CaseWrite();
	CaseWriteWithoutResponse();
	CaseNotify();
	CaseIndicate();
	CaseUnsubscribe();
	CaseDisconnect();
	CaseConnections(self);
	CaseProtected();
	console << "RESULT " << passCount << " passed, " << failCount << " failed, " << skipCount << " skipped" << Console::endl;
}


void Central::Pass(const char* name) {
	passCount++;
	console << "PASS " << name << Console::endl;
}


void Central::Pass(const char* name, const Reason& detail) {
	passCount++;
	console << "PASS " << name << ": " << detail.Get() << Console::endl;
}


void Central::Skip(const char* name, const char* reason) {
	skipCount++;
	console << "SKIP " << name << ": " << reason << Console::endl;
}


void Central::Fail(const char* name, const Reason& reason) {
	failCount++;
	console << "FAIL " << name << ": " << reason.Get() << Console::endl;
}


void Central::BeginOperation() {
	operationDone = false;
}


// Waits for the completion of the operation that was just started. A start that failed is returned as it is. The completion is the status
// the callback gave; a lost connection ends the wait with noConnection, and the limit with timeout.
ResultStatus Central::Complete(ResultStatus started, uint32 limitMs) {
	if (started != ResultStatus::ok) {
		return started;
	}

	Await([this]() {
		return operationDone.load() || !linkUp.load();
	}, limitMs);

	if (operationDone.load()) {
		return operationStatus;
	}

	if (!linkUp.load()) {
		return ResultStatus::noConnection;
	}

	return ResultStatus::timeout;
}


bool Central::Expect(ResultStatus status, const char* what, Reason& reason) {
	if (status == ResultStatus::ok) {
		return true;
	}

	if (status == ResultStatus::noConnection) {
		reason.Text("no connection");
		return false;
	}

	reason.Text(what).Text(" returned status ").Number(static_cast<uint32>(status));
	return false;
}


// Ends a link that is still up, from the start of a round. A link that does not end is dropped from the central's side.
void Central::EnsureDisconnected() {
	if (!linkUp.load()) {
		return;
	}

	Reason reason;
	DropLink(reason);
}


// Scans until the peripheral is seen with its name and its service UUID, and both come from the same address. Returns false with the
// reason at the limit.
bool Central::FindPeer(Reason& reason) {
	scanFound = false;
	nameSeen = false;
	serviceSeen = false;
	BleAdapter::ScanConfig config;
	config.active = true;
	config.durationMs = timeouts.scanMs;
	config.filterDuplicates = false;
	ResultStatus started = adapter.StartScan(config, [this](const BleAdapter::ScanResult& result) {
		OnScanResult(result);
	});

	if (!Expect(started, "StartScan", reason)) {
		return false;
	}

	bool found = Await([this]() {
		return scanFound.load();
	}, timeouts.scanMs);

	adapter.StopScan();
	if (found) {
		return true;
	}

	reason.Text("no advertisement with both the name and the service UUID within ").Number(timeouts.scanMs).Text(" ms (name ")
		.Text(nameSeen.load() ? "seen" : "not seen").Text(", service UUID ").Text(serviceSeen.load() ? "seen" : "not seen").Text(")");
	return false;
}


// Connects to the peer found by FindPeer(). The attempt ends with the link up, or with the reason.
bool Central::Attach(Reason& reason) {
	connectEnded = false;
	BleAdapter::ConnectConfig config;
	config.timeoutMs = timeouts.connectMs;
	ResultStatus started = adapter.Connect(peer, config);
	if (!Expect(started, "Connect", reason)) {
		return false;
	}

	bool ended = Await([this]() {
		return linkUp.load() || connectEnded.load();
	}, timeouts.connectMs + connectGraceMs);

	if (linkUp.load()) {
		return true;
	}

	adapter.CancelConnect();
	if (ended) {
		reason.Text("the connection attempt ended without a connection");
	} else {
		reason.Text("no connection within ").Number(timeouts.connectMs).Text(" ms");
	}

	return false;
}


// Disconnects the link and waits for the Disconnected event. A link that does not report its end is marked down, so that the rest of the
// round can go on.
bool Central::DropLink(Reason& reason) {
	if (!linkUp.load()) {
		return true;
	}

	ResultStatus started = adapter.Disconnect(link);
	if (!Expect(started, "Disconnect", reason)) {
		linkUp = false;
		return false;
	}

	bool ended = Await([this]() {
		return !linkUp.load();
	}, timeouts.operationMs);

	if (ended) {
		return true;
	}

	linkUp = false;
	reason.Text("no Disconnected event within ").Number(timeouts.operationMs).Text(" ms of the central's Disconnect");
	return false;
}


// Discovers the service, its characteristics, and the descriptors of the notify and indicate characteristics. The descriptors give the
// Client Characteristic Configuration that a subscription writes.
bool Central::Discover(Reason& reason) {
	BeginOperation();
	ResultStatus status = Complete(adapter.DiscoverService(link, serviceUuid, std::span<BleAdapter::RemoteService>(&remoteService, 1U),
		[this](ResultStatus done, uint16 count) {
			OnCount(done, count);
		}), timeouts.operationMs);

	if (!Expect(status, "service discovery", reason)) {
		return false;
	}

	if (operationCount != 1U) {
		reason.Text("found ").Number(operationCount).Text(" services, expected 1");
		return false;
	}

	BeginOperation();
	status = Complete(adapter.DiscoverCharacteristics(link, remoteService, std::span<BleAdapter::RemoteCharacteristic>(remote.data(), remote.size()),
		[this](ResultStatus done, uint16 count) {
			OnCount(done, count);
		}), timeouts.operationMs);

	if (!Expect(status, "characteristic discovery", reason)) {
		return false;
	}

	if (operationCount != remoteCount) {
		reason.Text("found ").Number(operationCount).Text(" characteristics, expected ").Number(static_cast<uint32>(remoteCount));
		return false;
	}

	return true;
}


// Reads the remote characteristic at index into buffer. count is the number of bytes the read stored. The buffer must stay valid until the
// operation has completed, so the callers give buffers of the class.
bool Central::ReadValue(std::size_t index, std::span<uint8> buffer, uint16& count, Reason& reason) {
	BeginOperation();
	ResultStatus status = Complete(adapter.ReadCharacteristic(link, remote[index], buffer,
		[this](ResultStatus done, uint16 length) {
			OnCount(done, length);
		}), timeouts.operationMs);

	if (!Expect(status, "read", reason)) {
		return false;
	}

	count = operationCount;
	return true;
}


// Reads the status of the peripheral into out.
bool Central::ReadStatus(Status& out, Reason& reason) {
	uint16 count = 0U;
	if (!ReadValue(statusIndex, std::span<uint8>(statusBuffer), count, reason)) {
		return false;
	}

	if (count != sizeof(Status)) {
		reason.Text("the status has ").Number(count).Text(" bytes, expected ").Number(static_cast<uint32>(sizeof(Status)));
		return false;
	}

	std::memcpy(&out, statusBuffer, sizeof(Status));
	return true;
}


// Clears the Client Characteristic Configuration of a subscription. The status does not matter: the subscription ends with the call.
void Central::Release(BleAdapter::RemoteCharacteristic& characteristic) {
	BeginOperation();
	Complete(adapter.Unsubscribe(link, characteristic, [this](ResultStatus done) {
		OnCompletion(done);
	}), timeouts.operationMs);
}


// Writes the command with a response: the operation and the count.
bool Central::WriteCommand(uint32 operation, uint32 count, Reason& reason) {
	Command order;
	order.operation = operation;
	order.count = count;
	std::memcpy(commandBuffer, &order, sizeof(Command));
	BeginOperation();
	ResultStatus status = Complete(adapter.WriteCharacteristic(link, remote[commandIndex], std::span<const uint8>(commandBuffer),
		[this](ResultStatus done) {
			OnCompletion(done);
		}), timeouts.operationMs);

	return Expect(status, "command write", reason);
}


// Clears the arrivals before a subscription starts, so that the check reads only what the subscription delivers.
void Central::ClearArrivals() {
	arrivalTotal = 0U;
	arrivalOverflow = 0U;
	strayArrivals = 0U;
	afterUnsubscribe = false;
}


// Checks the arrivals of a run of numbers: each one has four bytes, comes as the kind the case subscribed to, and the numbers are in
// order and complete. The count is read once, so a value that arrives during the check is not part of it.
bool Central::CheckArrivals(uint32 expected, bool indication, Reason& reason) {
	if (arrivalOverflow.load() > 0U) {
		reason.Text("more than ").Number(static_cast<uint32>(maxArrivals)).Text(" values arrived");
		return false;
	}

	uint32 total = arrivalTotal.load();
	for (uint32 index = 0U; index < total; index++) {
		if (arrivalSizes[index] != numberSize) {
			reason.Text("value ").Number(index).Text(" has ").Number(arrivalSizes[index]).Text(" bytes");
			return false;
		}

		if (arrivalIndications[index] != indication) {
			reason.Text("value ").Number(index).Text(indication ? " came as a notification" : " came as an indication");
			return false;
		}
	}

	return CheckNumbers(std::span<const uint32>(arrivalValues, total), expected, reason);
}


// Runs in the host task. It counts the link, and marks the end of the connection for the waits.
void Central::OnEvent(BleAdapter::Event event, BleAdapter::ConnectionHandle connection) {
	if (event == BleAdapter::Event::Connected) {
		link = connection;
		connectEvents++;
		linkUp = true;
	} else if (event == BleAdapter::Event::Disconnected) {
		disconnectEvents++;
		linkUp = false;
	} else if (event == BleAdapter::Event::ConnectFailed || event == BleAdapter::Event::ConnectCancelled) {
		connectEnded = true;
	} else if (event == BleAdapter::Event::SecurityChanged) {
		securityChanges++;
	}

	events.Signal(wakeBit);
}


// Runs in the host task. A name and a service UUID count only when they come from the same address, since the name of another device
// is not the peripheral's.
void Central::OnScanResult(const BleAdapter::ScanResult& result) {
	const uint8* field = nullptr;
	uint8 fieldSize = 0U;
	bool named = BleAdapter::FindAdvertisingField(result.data, result.dataSize, BleAdapter::fieldCompleteName, field, fieldSize)
		|| BleAdapter::FindAdvertisingField(result.data, result.dataSize, BleAdapter::fieldShortName, field, fieldSize);
	bool matchesName = named && fieldSize == std::strlen(peripheralName) && std::memcmp(field, peripheralName, fieldSize) == 0;

	// The list of the 128-bit service UUIDs: complete (0x07) or incomplete (0x06). Each entry is 16 bytes.
	bool serviced = false;
	const uint8* uuids = nullptr;
	uint8 uuidsSize = 0U;
	if (BleAdapter::FindAdvertisingField(result.data, result.dataSize, static_cast<uint8>(0x07U), uuids, uuidsSize)
		|| BleAdapter::FindAdvertisingField(result.data, result.dataSize, static_cast<uint8>(0x06U), uuids, uuidsSize)) {
		for (std::size_t offset = 0U; offset + 16U <= uuidsSize; offset += 16U) {
			if (std::memcmp(uuids + offset, serviceUuid.bytes, 16U) == 0) {
				serviced = true;
			}
		}
	}

	if (matchesName) {
		nameFrom = result.address;
		nameSeen = true;
	}

	if (serviced) {
		serviceFrom = result.address;
		serviceSeen = true;
	}

	if (nameSeen.load() && serviceSeen.load() && nameFrom.address == serviceFrom.address) {
		peer = serviceFrom;
		scanFound = true;
		events.Signal(wakeBit);
	}
}


// Runs in the host task. Stores the value, and the kind of the arrival, while the case collects them. After an unsubscribe completed, an
// arrival is counted as a stray instead.
void Central::OnArrival(std::span<const uint8> value, bool indication) {
	if (afterUnsubscribe.load()) {
		strayArrivals++;
		events.Signal(wakeBit);
		return;
	}

	// Only stored values are counted: an arrival past the arrays is counted apart, so the total never indexes past them.
	uint32 total = arrivalTotal.load();
	if (total >= maxArrivals) {
		arrivalOverflow++;
	} else {
		arrivalSizes[total] = static_cast<uint16>(value.size());
		arrivalIndications[total] = indication;
		arrivalValues[total] = (value.size() == numberSize) ? ByteConverter::Get<uint32, ByteOrder::little>(value, 0U) : 0U;
		arrivalTotal.store(total + 1U);
	}

	events.Signal(wakeBit);
}


void Central::OnCompletion(ResultStatus status) {
	operationStatus = status;
	operationDone = true;
	events.Signal(wakeBit);
}


void Central::OnCount(ResultStatus status, uint16 count) {
	operationCount = count;
	OnCompletion(status);
}


}
