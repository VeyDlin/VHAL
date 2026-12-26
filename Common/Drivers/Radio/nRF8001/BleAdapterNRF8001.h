#pragma once
#include "Aci/AciProtocol.h"
#include "Aci/AciSetup.h"
#include "Aci/AciTransport.h"
#include "INrf8001BondStorage.h"
#include <Adapter/BleAdapter.h>
#include <cstring>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// The nRF8001 as a BleAdapter: the peripheral role over the ACI protocol, one link at a time. The chip is driven from Process():
// each call moves the events the chip has to the adapter, so the application calls Process() in its loop. The GATT table is
// sent to the chip at Initialization(), from the services registered with AddService(), in the order the old driver writes it
// (see AciSetup.h).
//
// Each characteristic with notify, indicate, write, write without response or read gets pipes. The chip carries at most 20
// bytes in one pipe packet (aci.h:68), so a value of a piped characteristic is limited to 20 bytes in this driver.
//
// Bonding: when a bond storage is given, a bond that the chip reports as successful is read from the chip and saved after the
// link ends, and the saved bond is written back to the chip when the adapter starts. Without a storage, pairing starts a
// connection that is not kept after a reset.
class BleAdapterNRF8001 : public BleAdapter {
public:
	// The characteristics with pipes that one table can hold.
	static constexpr uint8 bindingCapacity = 16;

	// The bond bytes held in RAM. The chip's dynamic data is at most six chunks of 26 bytes (nRF8001.h:21), each one with a length
	// byte before it (nRF8001.h:834 to :842).
	static constexpr uint16 bondCapacity = 192;

	// The pairing timeout of a bond command, in seconds (nRF8001.h:1391).
	static constexpr uint16 bondTimeoutSeconds = 180;

	// Bluetooth default ATT MTU. Not stated in the headers: the chip's pipes carry 20 bytes (aci.h:68), and 20 plus the 3-byte ATT
	// header is 23. Reported for the link; the chip's own MTU is not read.
	static constexpr uint16 defaultMtu = 23;

	// This driver's own waits. The headers give no timeout for the chip.
	static constexpr uint32 startTimeoutMs = 2000U;
	static constexpr uint32 responseTimeoutMs = 1000U;

	// Events moved by one call of Process(). The rest wait for the next call.
	static constexpr uint8 eventsPerProcess = 8;

	// The only connection handle: the chip serves one link.
	static constexpr ConnectionHandle linkHandle = 0;


private:
	AciTransport transport;
	INrf8001BondStorage *bondStorage = nullptr;
	AciSetup::Binding bindings[bindingCapacity] = {};
	uint8 bindingCount = 0;
	uint8 bondBuffer[bondCapacity] = {};
	uint16 bondLength = 0;
	bool bondStored = false;
	bool bondSaveRequested = false;
	bool saveBondPending = false;

	// Called on each falling edge of the ready line when it is set (SetReadyInterrupt); empty leaves the line a plain input.
	Callback::Function<void()> readyInterruptHandler;

	bool connected = false;
	bool advertising = false;

	// The service UUID of the advertising element in the setup on the chip; empty when the setup has none (AciSetup.h).
	BleAdapter::Uuid chipAdvertisingUuid;
	uint8 peerAddressType = 0;
	uint8 peerAddressBytes[AciProtocol::connectedAddressSize] = {};
	uint8 pipeBitmap[AciProtocol::pipeStatusBitmapSize] = {};
	uint8 dataCreditTotal = 0;
	uint8 dataCredit = 0;

	// The last event of the started chip and the last command response, for the waits.
	bool startedEventSeen = false;
	uint8 startedMode = 0;
	uint8 startedHardwareError = 0;
	bool responseSeen = false;
	uint8 responseOpcode = 0;
	uint8 responseStatus = 0;
	AciFrame response;


public:
	BleAdapterNRF8001(ASpi &spiBus, AGpio &requestPin, AGpio &readyPin, AGpio &resetPin, INrf8001BondStorage *storage = nullptr)
		: transport(spiBus, requestPin, readyPin, resetPin),
		bondStorage(storage) { }


	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		ReleaseChip();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	// The setup of SetParameters() carries no advertising element. The first StartAdvertising() that asks for a service UUID
	// adds it (see StartAdvertising).
	ResultStatus SetParameters(Parameters val) override {
		if (started) {
			return ResultStatus::busy;
		}

		chipAdvertisingUuid = BleAdapter::Uuid();
		return BleAdapter::SetParameters(val);
	}


	// Sets the handler that the ready line (RDYN) calls on each falling edge, which comes when the chip has an event or is ready
	// for a command. Call it before SetParameters(): the line is set up when the chip starts, and a restart of the chip keeps the
	// handler. A null handler keeps the line a plain input that Process() polls, as before. The handler runs in the interrupt of
	// the pin, so it must only wake a task, and that task calls Process(). The board's interruptPeripheryInitialization enables
	// the vector, and the vector calls the pin's IrqHandler(). Process() calls the handler again while the line is still low at
	// its end, because an event that is already there has no edge.
	void SetReadyInterrupt(Callback::Function<void()> handler) {
		readyInterruptHandler = handler;
	}


	// Resets the chip. The table stays registered; the next SetParameters() starts the chip again.
	ResultStatus Stop() override {
		if (!started) {
			return ResultStatus::ok;
		}

		ReleaseChip();
		return ResultStatus::ok;
	}


	// Advertises with the name in the scan response, which the setup sends (AciSetup.h). One service UUID of the table is
	// advertised as the advertising element of the setup: the first call that asks for it restarts the chip once (reset,
	// setup, the same path as SetParameters(), then the bond), and later calls with the same UUID do not restart it. Raw
	// advertising data, more than one UUID, manufacturer data and a scan response of the caller's own are refused, and so is
	// a UUID that is not a service of the table. The interval is the minimum of the two; the chip has one interval.
	ResultStatus StartAdvertising(const AdvertisingConfig &config) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		if (connected || advertising) {
			return ResultStatus::busy;
		}

		if (!config.advertisingData.empty() || !config.scanResponseData.empty() || config.serviceUuidCount > 1
			|| config.manufacturerDataSize > 0 || !config.includeName) {
			return ResultStatus::notSupported;
		}

		BleAdapter::Uuid requested;
		if (config.serviceUuidCount == 1) {
			if (config.serviceUuids == nullptr || !IsTableService(config.serviceUuids[0])) {
				return ResultStatus::notSupported;
			}

			requested = config.serviceUuids[0];
		}

		if (requested.size != 0 && !(requested == chipAdvertisingUuid)) {
			ResultStatus restart = RestartWithAdvertisingUuid(requested);
			if (restart != ResultStatus::ok) {
				return restart;
			}
		}

		ResultStatus status = PushReadValues();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint16 intervalUnits = static_cast<uint16>(config.intervalMinMs * AciProtocol::advertisingUnitTenthsMs / 10);
		AciFrame command;
		if (!config.connectable) {
			command = BuildTimedCommand(AciProtocol::cmdBroadcast, SecondsFrom(config.durationMs), intervalUnits);
		} else if (bondStorage != nullptr && !bondStored) {
			command = BuildTimedCommand(AciProtocol::cmdBond, bondTimeoutSeconds, intervalUnits);
		} else {
			command = BuildTimedCommand(AciProtocol::cmdConnect, SecondsFrom(config.durationMs), intervalUnits);
		}

		status = EnqueueDraining(command);
		if (status == ResultStatus::ok) {
			advertising = true;
		}
		return status;
	}


	ResultStatus StopAdvertising() override {
		if (!started) {
			return ResultStatus::noInit;
		}

		if (!advertising) {
			return ResultStatus::ok;
		}

		// The headers have no command that stops advertising (aci_cmds.h has none), so it can only end by its timeout.
		return ResultStatus::notSupported;
	}


	// Sends the value to the link if it subscribed: as a notification or an indication, whichever it enabled. The value of a
	// read characteristic is pushed to the chip too, so a read gets the latest value.
	ResultStatus Notify(Characteristic &characteristic) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		AciSetup::Binding *binding = FindBinding(&characteristic);
		if (binding == nullptr || binding->valueHandle == 0) {
			return ResultStatus::notExist;
		}

		if (characteristic.GetLength() > AciProtocol::maxPipeTxData) {
			return ResultStatus::outOfRange;
		}

		ResultStatus result = ResultStatus::ok;
		if (binding->readPipe != 0) {
			result = SetLocalData(binding->readPipe, characteristic.GetValue(), characteristic.GetLength());
		}

		if (!connected) {
			return result;
		}

		if (binding->notifyPipe != 0 && PipeOpen(pipeBitmap, binding->notifyPipe)) {
			ResultStatus status = SendOnPipe(binding->notifyPipe, characteristic.GetValue(), characteristic.GetLength());
			if (result == ResultStatus::ok) {
				result = status;
			}
		}

		if (binding->indicatePipe != 0 && PipeOpen(pipeBitmap, binding->indicatePipe)) {
			ResultStatus status = SendOnPipe(binding->indicatePipe, characteristic.GetValue(), characteristic.GetLength());
			if (result == ResultStatus::ok) {
				result = status;
			}
		}

		return result;
	}


	ResultStatus Disconnect(ConnectionHandle connection) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		if (!connected || connection != linkHandle) {
			return ResultStatus::noConnection;
		}

		AciFrame command;
		command.bytes[0] = AciProtocol::lengthDisconnect;
		command.bytes[1] = AciProtocol::cmdDisconnect;
		command.bytes[2] = AciProtocol::reasonTerminate;
		return transport.Enqueue(command);
	}


	// The chip has no command that reads the RSSI (aci_cmds.h has none).
	Result<int8> GetRssi(ConnectionHandle) override {
		return ResultStatus::notSupported;
	}


	Result<uint16> GetMtu(ConnectionHandle connection) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		if (!connected || connection != linkHandle) {
			return ResultStatus::noConnection;
		}

		return defaultMtu;
	}


	Result<Address> GetAddress() override {
		if (!started) {
			return ResultStatus::noInit;
		}

		AciFrame command;
		command.bytes[0] = AciProtocol::lengthGetDeviceAddress;
		command.bytes[1] = AciProtocol::cmdGetDeviceAddress;

		uint8 commandStatus = 0;
		ResultStatus status = SendAndWait(command, AciProtocol::cmdGetDeviceAddress, commandStatus);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (commandStatus != AciProtocol::statusSuccess) {
			return ResultStatus::error;
		}

		Address address;
		CopyAddressFromWire(&response.bytes[AciProtocol::cmdRspAddressOffset], address);
		address.type = response.bytes[AciProtocol::cmdRspAddressTypeOffset] == 0 ? AddressType::Public : AddressType::Random;
		return address;
	}


	Result<Address> GetPeerAddress(ConnectionHandle connection) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		if (!connected || connection != linkHandle) {
			return ResultStatus::noConnection;
		}

		Address address;
		CopyAddressFromWire(peerAddressBytes, address);
		address.type = peerAddressType == 0 ? AddressType::Public : AddressType::Random;
		return address;
	}


	// The chip has no scan command in the headers (aci_cmds.h has none).
	ResultStatus StartScan(const ScanConfig &, Callback::Function<void(const ScanResult &result)>) override {
		return ResultStatus::notSupported;
	}


	ResultStatus StopScan() override {
		return ResultStatus::ok;
	}


	// Sets the greatest level at or below dBm: the chip has four levels (aci.h:146 to :149). Below -18 dBm is outOfRange.
	ResultStatus SetTxPower(int8 dBm) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		uint8 code = 0;
		ResultStatus status = TxPowerCode(dBm, code);
		if (status != ResultStatus::ok) {
			return status;
		}

		AciFrame command;
		command.bytes[0] = AciProtocol::lengthSetTxPower;
		command.bytes[1] = AciProtocol::cmdSetTxPower;
		command.bytes[2] = code;
		return transport.Enqueue(command);
	}


	// Moves the events the chip has, then saves a bond that a link has finished pairing.
	void Process() override {
		if (!started) {
			return;
		}

		AciFrame event;
		for (uint8 count = 0; count < eventsPerProcess && transport.Poll(event); count++) {
			HandleEvent(event);
		}

		if (saveBondPending) {
			saveBondPending = false;
			SaveBond();
		}

		// An edge comes only when RDYN falls. A line that is still low after eventsPerProcess events has no edge left to come,
		// so the handler is called here to wake the task for the rest.
		if (readyInterruptHandler != nullptr && transport.IsReadyAsserted()) {
			readyInterruptHandler();
		}
	}


protected:
	// Starts the chip: resets it, waits for setup mode, sends the table, waits for standby, and writes back a stored bond. The
	// adapter does not advertise here: the application calls StartAdvertising().
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (started) {
			return ResultStatus::busy;
		}

		// The driver has no passkey, so its pairing has no protection against a man in the middle. A characteristic that asks for it is
		// refused in the same way (AciSetup::ValidateSecurity).
		if (parameters.mitm) {
			return ResultStatus::notSupported;
		}

		AciSetup::Options options;
		options.name = parameters.deviceName;
		options.nameLength = NameLength(parameters.deviceName);
		options.bonding = parameters.bonding;
		options.appearance = parameters.appearance;
		options.advertisingServiceUuid = chipAdvertisingUuid;

		status = AciSetup::Validate(services, options, bindingCapacity);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = transport.Configure(readyInterruptHandler != nullptr, [this](bool) {
			readyInterruptHandler();
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		status = transport.Reset();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForStart(AciProtocol::modeSetup);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = AciSetup::Build(services, options, bindings, bindingCapacity, bindingCount, [this](const AciFrame &frame) -> ResultStatus {
			return SendSetupMessage(frame);
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForStart(AciProtocol::modeStandby);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (bondStorage != nullptr) {
			status = LoadBond();
			if (status != ResultStatus::ok) {
				return status;
			}

			if (bondStored) {
				status = RestoreBond();
				if (status != ResultStatus::ok) {
					return status;
				}
			}
		}

		started = true;
		return AfterInitialization();
	}


private:
	// Sends a command and waits for its response. The response frame is left in response.
	ResultStatus SendAndWait(const AciFrame &command, uint8 opcode, uint8 &commandStatus) {
		responseSeen = false;
		ResultStatus status = transport.Enqueue(command);
		if (status != ResultStatus::ok) {
			return status;
		}

		return WaitForResponse(opcode, commandStatus);
	}


	ResultStatus WaitForResponse(uint8 opcode, uint8 &commandStatus) {
		uint64 deadline = System::GetMs() + responseTimeoutMs;
		while (System::GetMs() < deadline) {
			AciFrame event;
			if (transport.Poll(event)) {
				HandleEvent(event);
			} else {
				System::DelayMs(1);
			}

			if (responseSeen && responseOpcode == opcode) {
				responseSeen = false;
				commandStatus = responseStatus;
				return ResultStatus::ok;
			}
		}

		return ResultStatus::timeout;
	}


	// Waits for the chip to say it has started in the mode. A hardware error at the start is an error.
	ResultStatus WaitForStart(uint8 mode) {
		uint64 deadline = System::GetMs() + startTimeoutMs;
		while (System::GetMs() < deadline) {
			AciFrame event;
			if (transport.Poll(event)) {
				HandleEvent(event);
			} else {
				System::DelayMs(1);
			}

			if (startedEventSeen) {
				startedEventSeen = false;
				if (startedMode != mode || startedHardwareError != 0) {
					return ResultStatus::error;
				}

				return ResultStatus::ok;
			}
		}

		return ResultStatus::timeout;
	}


	// One setup message: sent, and the chip answers with a transaction status. Continue and complete are both success: the last
	// message of the setup is answered with complete (nRF8001.h:1483 to :1495).
	ResultStatus SendSetupMessage(const AciFrame &frame) {
		uint8 commandStatus = 0;
		ResultStatus status = SendAndWait(frame, AciProtocol::cmdSetup, commandStatus);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (commandStatus == AciProtocol::statusTransactionContinue || commandStatus == AciProtocol::statusTransactionComplete) {
			return ResultStatus::ok;
		}

		return ResultStatus::error;
	}


	void HandleEvent(const AciFrame &event) {
		uint8 opcode = event.bytes[AciProtocol::eventOpcodeOffset];
		switch (opcode) {
			case AciProtocol::evtDeviceStarted: {
				startedEventSeen = true;
				startedMode = event.bytes[AciProtocol::deviceStartedModeOffset];
				startedHardwareError = event.bytes[AciProtocol::deviceStartedHwErrorOffset];
				dataCreditTotal = event.bytes[AciProtocol::deviceStartedCreditOffset];
				dataCredit = dataCreditTotal;
				break;
			}

			case AciProtocol::evtCmdRsp: {
				responseSeen = true;
				responseOpcode = event.bytes[AciProtocol::cmdRspOpcodeOffset];
				responseStatus = event.bytes[AciProtocol::cmdRspStatusOffset];
				response = event;

				// The chip ends advertising by its own timeout. The application learns it from the event, not from a call.
				bool advertisingCommand = responseOpcode == AciProtocol::cmdConnect || responseOpcode == AciProtocol::cmdBond
					|| responseOpcode == AciProtocol::cmdBroadcast;
				if (advertisingCommand && advertising && responseStatus == AciProtocol::statusErrorAdvertisingTimeout) {
					advertising = false;
					RaiseEvent(Event::AdvertisingStopped, invalidConnection);
				}
				break;
			}

			case AciProtocol::evtConnected: {
				connected = true;
				advertising = false;
				peerAddressType = event.bytes[AciProtocol::connectedAddressTypeOffset];
				std::memcpy(peerAddressBytes, &event.bytes[AciProtocol::connectedAddressOffset], AciProtocol::connectedAddressSize);
				dataCredit = dataCreditTotal;
				RaiseEvent(Event::Connected, linkHandle);
				break;
			}

			case AciProtocol::evtDisconnected: {
				ClosePipesAndNotify();
				connected = false;
				advertising = false;
				dataCredit = dataCreditTotal;
				if (bondSaveRequested && bondStorage != nullptr) {
					bondSaveRequested = false;
					saveBondPending = true;
				}
				RaiseEvent(Event::Disconnected, linkHandle);
				break;
			}

			case AciProtocol::evtBondStatus: {
				if (event.bytes[AciProtocol::bondStatusCodeOffset] == AciProtocol::bondStatusSuccess) {
					bondSaveRequested = true;
					RaiseEvent(Event::SecurityChanged, linkHandle);
				} else {
					RaiseEvent(Event::PairingFailed, linkHandle);
				}

				break;
			}

			case AciProtocol::evtPipeStatus: {
				HandlePipeStatus(&event.bytes[AciProtocol::pipeStatusOpenOffset]);
				break;
			}

			case AciProtocol::evtDataCredit: {
				uint16 sum = static_cast<uint16>(dataCredit + event.bytes[AciProtocol::dataCreditOffset]);
				dataCredit = sum > dataCreditTotal ? dataCreditTotal : static_cast<uint8>(sum);
				break;
			}

			case AciProtocol::evtDataReceived: {
				HandleDataReceived(event);
				break;
			}

			case AciProtocol::evtPipeError: {
				HandlePipeError(event.bytes[AciProtocol::pipeErrorCodeOffset]);
				break;
			}

			default: {
				break;
			}
		}
	}


	// The pipes that changed notify the characteristic: the subscription is what the peer enabled, as the chip reports it.
	void HandlePipeStatus(const uint8 *openBitmap) {
		for (uint8 index = 0; index < bindingCount; index++) {
			AciSetup::Binding &binding = bindings[index];
			bool wasNotify = binding.notifyPipe != 0 && PipeOpen(pipeBitmap, binding.notifyPipe);
			bool isNotify = binding.notifyPipe != 0 && PipeOpen(openBitmap, binding.notifyPipe);
			bool wasIndicate = binding.indicatePipe != 0 && PipeOpen(pipeBitmap, binding.indicatePipe);
			bool isIndicate = binding.indicatePipe != 0 && PipeOpen(openBitmap, binding.indicatePipe);
			if (wasNotify != isNotify || wasIndicate != isIndicate) {
				if (binding.characteristic->onSubscribe != nullptr) {
					binding.characteristic->onSubscribe(linkHandle, isNotify, isIndicate);
				}
			}
		}

		std::memcpy(pipeBitmap, openBitmap, AciProtocol::pipeStatusBitmapSize);
	}


	void ClosePipesAndNotify() {
		for (uint8 index = 0; index < bindingCount; index++) {
			AciSetup::Binding &binding = bindings[index];
			bool wasSubscribed = (binding.notifyPipe != 0 && PipeOpen(pipeBitmap, binding.notifyPipe))
				|| (binding.indicatePipe != 0 && PipeOpen(pipeBitmap, binding.indicatePipe));
			if (wasSubscribed && binding.characteristic->onSubscribe != nullptr) {
				binding.characteristic->onSubscribe(linkHandle, false, false);
			}
		}

		for (uint8 index = 0; index < AciProtocol::pipeStatusBitmapSize; index++) {
			pipeBitmap[index] = 0;
		}
	}


	// A write from the link: the pipe carries the data, the length is the frame length less the opcode and the pipe.
	void HandleDataReceived(const AciFrame &event) {
		if (event.bytes[0] < AciProtocol::lengthSendDataBase) {
			return;
		}

		uint8 pipe = event.bytes[AciProtocol::dataReceivedPipeOffset];
		uint8 length = static_cast<uint8>(event.bytes[0] - AciProtocol::lengthSendDataBase);
		for (uint8 index = 0; index < bindingCount; index++) {
			AciSetup::Binding &binding = bindings[index];
			if (binding.writePipe != pipe && binding.writeWithoutResponsePipe != pipe) {
				continue;
			}

			// A write request waits for the chip to acknowledge its pipe; without that the peer's write times out and the link
			// drops. The old driver acknowledged every write of the pipe (nRF8001.h:1098, lib_aci.cpp:523 at d693b65).
			if (pipe == binding.writePipe) {
				AcknowledgeWrite(pipe);
			}

			Characteristic *characteristic = binding.characteristic;
			uint8 *storage = characteristic->GetStorage();
			if (storage == nullptr || length > characteristic->GetCapacity()) {
				return;
			}

			std::memcpy(storage, &event.bytes[AciProtocol::dataReceivedDataOffset], length);
			characteristic->SetLength(length);
			if (characteristic->onWrite != nullptr) {
				characteristic->onWrite(linkHandle);
			}
			return;
		}
	}


	// Queues the write response of a write pipe. The acknowledgement spends no data credit, as in the old driver. The queue has
	// room: the write arrives as an event, and AciTransport::Poll() takes one queued command out before it gives an event.
	void AcknowledgeWrite(uint8 pipe) {
		AciFrame command;
		command.bytes[0] = AciProtocol::lengthAck;
		command.bytes[1] = AciProtocol::cmdSendDataAck;
		command.bytes[2] = pipe;
		(void)transport.Enqueue(command);
	}


	// A pipe error ends a send the chip did not complete, so the data credit that send spent comes back (nRF8001.h:1135 to :1138 at
	// d693b65). The peer's attribute error is the peer's answer, not a lost packet, so it gives no credit. With bond storage the old
	// driver asks for a bond security request on that error instead (nRF8001.h:1140 to :1141; utility/acilib.cpp:222 to :226).
	void HandlePipeError(uint8 errorCode) {
		if (errorCode != AciProtocol::statusErrorPeerAttError) {
			if (dataCredit < dataCreditTotal) {
				dataCredit++;
			}
		} else if (bondStorage != nullptr) {
			AciFrame command;
			command.bytes[0] = AciProtocol::lengthBondSecurityRequest;
			command.bytes[1] = AciProtocol::cmdBondSecurityRequest;
			transport.Enqueue(command);
		}
	}


	// The bond the chip reports is read from it, chunk by chunk, until the chip says the transfer is complete. Each chunk is kept
	// with its length byte, as the old driver stores it (nRF8001.h:876 to :882).
	void SaveBond() {
		bondLength = 0;
		while (true) {
			AciFrame command;
			command.bytes[0] = AciProtocol::lengthReadDynamicData;
			command.bytes[1] = AciProtocol::cmdReadDynamicData;

			uint8 commandStatus = 0;
			if (SendAndWait(command, AciProtocol::cmdReadDynamicData, commandStatus) != ResultStatus::ok) {
				bondLength = 0;
				return;
			}

			if (response.bytes[0] < AciProtocol::cmdRspReadDataOffset - 1) {
				bondLength = 0;
				return;
			}

			uint8 chunkLength = static_cast<uint8>(response.bytes[0] - (AciProtocol::cmdRspReadDataOffset - 1));
			if (bondLength + 1 + chunkLength > bondCapacity) {
				bondLength = 0;
				return;
			}

			bondBuffer[bondLength] = chunkLength;
			bondLength++;
			std::memcpy(&bondBuffer[bondLength], &response.bytes[AciProtocol::cmdRspReadDataOffset], chunkLength);
			bondLength = static_cast<uint16>(bondLength + chunkLength);

			if (commandStatus == AciProtocol::statusTransactionComplete) {
				break;
			}

			if (commandStatus != AciProtocol::statusTransactionContinue) {
				bondLength = 0;
				return;
			}
		}

		bondStored = bondLength > 0;
		bondStorage->Write(std::span<const uint8>(bondBuffer, bondLength));
	}


	// Writes the stored bond back to the chip, one chunk per command, numbered from 1 (nRF8001.h:831 to :842, :899 to :907).
	// The chip answers continue for each chunk it takes and complete when it has the whole bond. A continue with no chunk left
	// means the stored bond is shorter than the chip expects: invalidData.
	ResultStatus RestoreBond() {
		uint16 position = 0;
		uint8 sequence = 1;
		while (true) {
			if (position >= bondLength) {
				return ResultStatus::invalidData;
			}

			uint8 chunkLength = bondBuffer[position];
			position++;
			if (position + chunkLength > bondLength) {
				return ResultStatus::invalidData;
			}

			AciFrame command;
			command.bytes[0] = static_cast<uint8>(AciProtocol::lengthWriteDynamicDataBase + chunkLength);
			command.bytes[1] = AciProtocol::cmdWriteDynamicData;
			command.bytes[2] = sequence;
			std::memcpy(&command.bytes[3], &bondBuffer[position], chunkLength);
			position = static_cast<uint16>(position + chunkLength);

			uint8 commandStatus = 0;
			ResultStatus status = SendAndWait(command, AciProtocol::cmdWriteDynamicData, commandStatus);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (commandStatus == AciProtocol::statusTransactionComplete) {
				return ResultStatus::ok;
			}

			if (commandStatus != AciProtocol::statusTransactionContinue) {
				return ResultStatus::error;
			}

			sequence++;
		}
	}


	ResultStatus LoadBond() {
		uint16 length = 0;
		ResultStatus status = bondStorage->Read(std::span<uint8>(bondBuffer, bondCapacity), length);
		if (status != ResultStatus::ok) {
			return status;
		}

		bondLength = length;
		bondStored = length > 0;
		return ResultStatus::ok;
	}


	// Pushes the value of every read characteristic to its pipe, so the first read has a value. A table can have more read
	// characteristics than the command queue holds, so a full queue is drained before the next value is queued.
	ResultStatus PushReadValues() {
		for (uint8 index = 0; index < bindingCount; index++) {
			AciSetup::Binding &binding = bindings[index];
			if (binding.readPipe == 0) {
				continue;
			}

			AciFrame command;
			ResultStatus status = BuildSetLocalData(binding.readPipe, binding.characteristic->GetValue(), binding.characteristic->GetLength(), command);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = EnqueueDraining(command);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	ResultStatus SetLocalData(uint8 pipe, const uint8 *value, uint16 length) {
		AciFrame command;
		ResultStatus status = BuildSetLocalData(pipe, value, length, command);
		if (status != ResultStatus::ok) {
			return status;
		}

		return transport.Enqueue(command);
	}


	ResultStatus BuildSetLocalData(uint8 pipe, const uint8 *value, uint16 length, AciFrame &command) {
		if (length > AciProtocol::maxPipeTxData) {
			return ResultStatus::outOfRange;
		}

		command = AciFrame{};
		command.bytes[0] = static_cast<uint8>(AciProtocol::lengthSetLocalDataBase + length);
		command.bytes[1] = AciProtocol::cmdSetLocalData;
		command.bytes[2] = pipe;
		if (length > 0) {
			std::memcpy(&command.bytes[3], value, length);
		}
		return ResultStatus::ok;
	}


	// Queues a command. While the queue is full, the chip's events are moved, which sends the queued commands, until a slot is
	// free. timeout when the chip takes no command for responseTimeoutMs.
	ResultStatus EnqueueDraining(const AciFrame &command) {
		uint64 deadline = System::GetMs() + responseTimeoutMs;
		while (true) {
			ResultStatus status = transport.Enqueue(command);
			if (status != ResultStatus::busy) {
				return status;
			}

			if (System::GetMs() >= deadline) {
				return ResultStatus::timeout;
			}

			AciFrame event;
			if (transport.Poll(event)) {
				HandleEvent(event);
			} else {
				System::DelayMs(1);
			}
		}
	}


	// A send spends one data credit. The chip gives credits back with the data credit event.
	ResultStatus SendOnPipe(uint8 pipe, const uint8 *value, uint16 length) {
		if (length > AciProtocol::maxPipeTxData) {
			return ResultStatus::outOfRange;
		}

		if (dataCredit == 0) {
			return ResultStatus::busy;
		}

		AciFrame command;
		command.bytes[0] = static_cast<uint8>(AciProtocol::lengthSendDataBase + length);
		command.bytes[1] = AciProtocol::cmdSendData;
		command.bytes[2] = pipe;
		if (length > 0) {
			std::memcpy(&command.bytes[3], value, length);
		}

		ResultStatus status = transport.Enqueue(command);
		if (status == ResultStatus::ok) {
			dataCredit--;
		}
		return status;
	}


	// Command of the advertising kinds: a timeout and an interval, both little-endian (acilib.cpp:46-49, :232-235).
	static AciFrame BuildTimedCommand(uint8 opcode, uint16 timeoutSeconds, uint16 intervalUnits) {
		AciFrame command;
		command.bytes[0] = AciProtocol::lengthConnect;
		command.bytes[1] = opcode;
		command.bytes[2] = static_cast<uint8>(timeoutSeconds & 0xFF);
		command.bytes[3] = static_cast<uint8>(timeoutSeconds >> 8);
		command.bytes[4] = static_cast<uint8>(intervalUnits & 0xFF);
		command.bytes[5] = static_cast<uint8>(intervalUnits >> 8);
		return command;
	}


	// The chip's timeout is in seconds, and 0 means forever (nRF8001.h:1389). A duration rounds up to whole seconds.
	static uint16 SecondsFrom(uint32 durationMs) {
		if (durationMs == 0) {
			return 0;
		}

		uint32 seconds = (durationMs + 999U) / 1000U;
		return seconds > 0xFFFFU ? static_cast<uint16>(0xFFFFU) : static_cast<uint16>(seconds);
	}


	// The greatest level at or below dBm, aci.h:146 to :149. Below the lowest level is outOfRange.
	static ResultStatus TxPowerCode(int8 dBm, uint8 &code) {
		if (dBm < -18) {
			return ResultStatus::outOfRange;
		}

		if (dBm >= 0) {
			code = AciProtocol::power0DbmCode;
		} else if (dBm >= -6) {
			code = AciProtocol::powerMinus6DbmCode;
		} else if (dBm >= -12) {
			code = AciProtocol::powerMinus12DbmCode;
		} else {
			code = AciProtocol::powerMinus18DbmCode;
		}
		return ResultStatus::ok;
	}


	// The pipe number is the bit of the open bitmap: bit n of the eight bytes is pipe n (lib_aci.cpp:32-55).
	static bool PipeOpen(const uint8 *bitmap, uint8 pipe) {
		return ((bitmap[pipe >> 3] >> (pipe & 7)) & 1) != 0;
	}


	// The address arrives least significant byte first (BLEUtil.h prints it from the end), and MacAddress keeps the printed order.
	static void CopyAddressFromWire(const uint8 *wire, Address &address) {
		for (uint8 index = 0; index < AciProtocol::connectedAddressSize; index++) {
			address.address.bytes[index] = wire[AciProtocol::connectedAddressSize - 1 - index];
		}
	}


	static uint8 NameLength(const char *name) {
		if (name == nullptr) {
			return 0;
		}

		uint8 length = 0;
		while (name[length] != '\0' && length < 0xFF) {
			length++;
		}
		return length;
	}


	AciSetup::Binding *FindBinding(const Characteristic *characteristic) {
		for (uint8 index = 0; index < bindingCount; index++) {
			if (bindings[index].characteristic == characteristic) {
				return &bindings[index];
			}
		}
		return nullptr;
	}


	// True when uuid is the UUID of a service of the table.
	bool IsTableService(const BleAdapter::Uuid &uuid) const {
		for (const BleAdapter::Service *service = services; service != nullptr; service = service->next) {
			if (service->uuid == uuid) {
				return true;
			}
		}
		return false;
	}


	// Restarts the chip with uuid as the advertising element: the chip is released, and Initialization() runs as SetParameters()
	// does. If it fails, the chip is not started, and StartAdvertising() gives noInit until SetParameters() is called.
	ResultStatus RestartWithAdvertisingUuid(const BleAdapter::Uuid &uuid) {
		ReleaseChip();
		chipAdvertisingUuid = uuid;
		return Initialization();
	}


	// Stops the chip: the link ends, the pipes close, and the chip is reset. The stored bond stays in the storage.
	void ReleaseChip() {
		transport.ClearQueue();
		transport.Reset();
		ClosePipesAndNotify();
		connected = false;
		advertising = false;
		started = false;
		saveBondPending = false;
		bondSaveRequested = false;
	}
};
