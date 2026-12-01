#pragma once
#include <VHAL.h>
#include "SimAssert.h"
#include "SimFsdevController.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The G4 fsdev port on the register model of SimFsdevController.h, with the scripted host the contract suites call. The model is the
// singleton the port's register hooks reach, so each adapter object starts from a reset of it. The port keeps no endpoint table that it
// exposes, and no stall count, transfer room or OUT PID of the host, so the adapter keeps those from the calls the port accepted.
class ScriptedFsdevAdapter : public USBFsdev<SimFsdevFamily> {
public:
	// The most tokens one scripted call sends. A transfer of the rules has a few packets, so the bound only stops a transfer that never ends.
	static constexpr uint32 MaxTokensPerCall = 64;
	static constexpr uint32 MaxPacketBytes = 64;

	// The last completed endpoint 0 transfer, as the core received it (the same shape as SimUSBDeviceAdapter::ControlCompletion).
	struct ControlCompletion {
		uint8 address = 0;
		uint32 byteCount = 0;
	};


private:
	std::array<EndpointConfig, 32> configs;
	std::array<bool, 32> opened = {};
	std::array<uint32, 32> stallCounts = {};
	// The OUT transfers: the size the port was asked to fill, and the bytes of it the port has kept so far.
	std::array<std::size_t, 16> outRoom = {};
	std::array<std::size_t, 16> outKept = {};
	// The DATA PID the host sends next on each OUT number (true is DATA1). The host toggles it on each ACK, starts a data stage at DATA1
	// after a SETUP, and resets it to DATA0 on CLEAR_FEATURE(ENDPOINT_HALT), as SimFsdevHost does.
	std::array<bool, 16> outPid = {};
	uint32 controlCompletionCount = 0;
	ControlCompletion lastControlCompletion;
	// Endpoint 0 stages whose first packet moved with DATA0, as SimUSBDeviceAdapter counts them. Zero when every stage starts at DATA1.
	uint32 toggleMismatchCount = 0;


public:
	ScriptedFsdevAdapter()
		: USBFsdev(SimFsdevController::RegisterBase) {
		simFsdev.Reset();
	}


	~ScriptedFsdevAdapter() {
		SIM_EXPECT_EQ(simFsdev.discardedOutPackets, 0);
	}


	// The scripted host. Each event is served by the port's interrupt before the call returns, as the vector would serve it.
	void InjectBusReset(USBSpeed = USBSpeed::Full) {
		outPid.fill(false);
		simFsdev.RaiseIstrFlags(USBFsdevIstr::Reset);
		IrqHandler();
		OpenControlEndpoint(0x80);
		OpenControlEndpoint(0x00);
	}


	// A SETUP token: the host's next OUT on endpoint 0 is the data stage, which starts at DATA1.
	void InjectSetup(const USBSetupBytes& setup) {
		outPid[0] = true;
		simFsdev.SetupToken(std::span<const uint8>(setup.bytes, USBSetupBytes::Size));
		IrqHandler();
	}


	void InjectSuspend() {
		simFsdev.RaiseIstrFlags(USBFsdevIstr::Susp);
		IrqHandler();
	}


	// The host resumes the bus: the controller raises WKUP, and the port ends its suspend and raises onResume.
	void InjectResume() {
		simFsdev.RaiseIstrFlags(USBFsdevIstr::Wkup);
		IrqHandler();
	}


	void InjectStartOfFrame(uint16 frame) {
		simFsdev.frameNumber = frame;
		simFsdev.RaiseIstrFlags(USBFsdevIstr::Sof);
		IrqHandler();
	}


	// Ends the resume signalling that RemoteWakeup() started. The port counts the expected start-of-frame ticks, one per millisecond, and
	// ends the signalling after RemoteWakeupTicks of them. Returns notReady when no signalling is in progress.
	ResultStatus FinishResume() {
		if (!simFsdev.ResumeSignalling()) {
			return ResultStatus::notReady;
		}

		for (uint32 tick = 0; tick < RemoteWakeupTicks; tick++) {
			simFsdev.RaiseIstrFlags(USBFsdevIstr::Esof);
			IrqHandler();
		}

		return ResultStatus::ok;
	}


	// Endpoint 0 completions the core has received, and the last one. Counted as SimUSBDeviceAdapter counts them.
	uint32 GetControlCompletionCount() const {
		return controlCompletionCount;
	}


	ControlCompletion GetLastControlCompletion() const {
		return lastControlCompletion;
	}


	// Endpoint 0 stages that started with DATA0 instead of DATA1 (USB 2.0 section 8.6.2). A stage counts when its first packet moves
	// with DATA0 from the model, or when the port expects DATA0 for the host's first OUT packet of the stage.
	uint32 GetToggleMismatchCount() const {
		return toggleMismatchCount;
	}


	// The host takes the armed IN transfer, one token at a time, until the transfer completes or the core NAKs or STALLs. The bytes are
	// copied to out from its start, as the contract's HostIn does.
	ResultStatus HostIn(uint8 address, std::span<uint8> out, uint32& received) {
		received = 0;
		if (!USBEndpoint::IsIn(address)) {
			return ResultStatus::invalidParameter;
		}

		if (FindEndpoint(address) == nullptr) {
			return ResultStatus::notExist;
		}

		const uint32 endpoint = USBEndpoint::Number(address);
		std::array<uint8, MaxPacketBytes> packet = {};
		std::vector<uint8> data;
		SimHandshake answer = SimHandshake::None;
		for (uint32 token = 0; token < MaxTokensPerCall; token++) {
			uint32 length = 0;
			bool dataOne = false;
			answer = simFsdev.InToken(static_cast<uint8>(endpoint), packet, length, dataOne);
			IrqHandler();
			if (answer != SimHandshake::Ack) {
				break;
			}

			if (token == 0 && USBEndpoint::IsControl(address) && !dataOne) {
				toggleMismatchCount++;
			}

			data.insert(data.end(), packet.begin(), packet.begin() + length);
			if (!HasArmedTransfer(address)) {
				break;
			}
		}

		if (answer == SimHandshake::Stall) {
			return ResultStatus::accessError;
		}

		if (answer != SimHandshake::Ack) {
			return ResultStatus::notReady;
		}

		if (data.size() > out.size()) {
			return ResultStatus::invalidParameter;
		}

		received = static_cast<uint32>(data.size());
		std::copy(data.begin(), data.end(), out.begin());
		return ResultStatus::ok;
	}


	// The host sends the data in packets of the endpoint's size. The port keeps the packets that fit the room of the transfer: a packet
	// that does not fit is dropped whole and completes the transfer, so the rest is not sent. The model ACKs that packet, as the core does.
	// The bytes kept are returned.
	Result<uint32> HostOut(uint8 address, std::span<const uint8> data) {
		if (USBEndpoint::IsIn(address)) {
			return ResultStatus::invalidParameter;
		}

		const EndpointConfig* config = FindEndpoint(address);
		if (config == nullptr) {
			return ResultStatus::notExist;
		}

		const uint32 endpoint = USBEndpoint::Number(address);
		// One call sends one stage. A control stage starts at DATA1 (USB 2.0 section 8.6.4), so endpoint 0 starts at DATA1 each time.
		// The port expects DATA0 for this stage's first packet when its OUT toggle is clear at the start.
		const bool stageStartsWithDataZero = endpoint == 0 && !GetDataToggle(address);
		if (endpoint == 0) {
			outPid[0] = true;
		}

		const std::size_t maxPacketSize = config->maxPacketSize;
		std::size_t offset = 0;
		std::size_t kept = 0;
		SimHandshake answer = SimHandshake::None;
		do {
			const std::size_t chunk = std::min(maxPacketSize, data.size() - offset);
			answer = simFsdev.OutToken(static_cast<uint8>(endpoint), data.subspan(offset, chunk), outPid[endpoint]);
			IrqHandler();
			if (answer != SimHandshake::Ack) {
				break;
			}

			if (offset == 0 && stageStartsWithDataZero) {
				toggleMismatchCount++;
			}

			outPid[endpoint] = !outPid[endpoint];
			if (outKept[endpoint] + chunk > outRoom[endpoint]) {
				break;
			}

			outKept[endpoint] += chunk;
			kept += chunk;
			offset += chunk;
		} while (offset < data.size());

		if (answer == SimHandshake::Stall) {
			return ResultStatus::accessError;
		}

		if (answer != SimHandshake::Ack && kept == 0) {
			return ResultStatus::notReady;
		}

		return static_cast<uint32>(kept);
	}


	// The device address the controller answers at. SET_ADDRESS takes effect at the status stage, and the port writes it then.
	uint8 GetAddress() const {
		return simFsdev.DeviceAddress();
	}


	const EndpointConfig* FindEndpoint(uint8 address) const {
		const std::size_t slot = SlotOf(address);
		return opened[slot] ? &configs[slot] : nullptr;
	}


	// A transfer is armed while the endpoint's status is VALID in its register: the controller holds a packet for the host or takes one.
	bool HasArmedTransfer(uint8 address) const {
		const uint16 value = ReadEpr(USBEndpoint::Number(address));
		if (USBEndpoint::IsIn(address)) {
			return (value & USBFsdevEpr::TxStatus) == USBFsdevEpr::TxValid;
		}

		return (value & USBFsdevEpr::RxStatus) == USBFsdevEpr::RxValid;
	}


	uint32 GetStallCount(uint8 address) const {
		return stallCounts[SlotOf(address)];
	}


	bool GetDataToggle(uint8 address) const {
		const uint16 value = ReadEpr(USBEndpoint::Number(address));
		return (value & (USBEndpoint::IsIn(address) ? USBFsdevEpr::DtogTx : USBFsdevEpr::DtogRx)) != 0;
	}


	// True when the endpoint is open and has two buffers: a double-buffered bulk endpoint, or an isochronous one, which has two without the flag.
	bool IsDoubleBuffered(uint8 address) const {
		const EndpointConfig* config = FindEndpoint(address);
		return config != nullptr && (config->doubleBuffer || config->type == USBEndpointType::Isochronous);
	}


	ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		const ResultStatus status = USBFsdev::OpenEndpoint(config);
		if (status == ResultStatus::ok) {
			const std::size_t slot = SlotOf(config.address);
			configs[slot] = config;
			opened[slot] = true;
		}

		return status;
	}


	ResultStatus CloseEndpoint(uint8 address) override {
		const ResultStatus status = USBFsdev::CloseEndpoint(address);
		if (status == ResultStatus::ok) {
			opened[SlotOf(address)] = false;
		}

		return status;
	}


	// Closes the endpoints of numbers 1 to 15, as the port does. Endpoint 0 stays open.
	void CloseAllEndpoints() override {
		USBFsdev::CloseAllEndpoints();
		for (uint8 number = 1; number < 16; number++) {
			opened[SlotOf(USBEndpoint::MakeIn(number))] = false;
			opened[SlotOf(USBEndpoint::MakeOut(number))] = false;
		}
	}


	ResultStatus StartOutTransfer(uint8 address, std::span<uint8> buffer) override {
		const ResultStatus status = USBFsdev::StartOutTransfer(address, buffer);
		if (status == ResultStatus::ok) {
			outRoom[USBEndpoint::Number(address)] = buffer.size();
			outKept[USBEndpoint::Number(address)] = 0;
		}

		return status;
	}


	ResultStatus Stall(uint8 address) override {
		const ResultStatus status = USBFsdev::Stall(address);
		if (status == ResultStatus::ok) {
			stallCounts[SlotOf(address)]++;
		}

		return status;
	}


	ResultStatus ClearStall(uint8 address) override {
		const ResultStatus status = USBFsdev::ClearStall(address);
		if (status == ResultStatus::ok && !USBEndpoint::IsIn(address)) {
			outPid[USBEndpoint::Number(address)] = false;
		}

		return status;
	}


protected:
	// Counts the endpoint 0 completions, then passes the event on to the core's callback as the port does.
	void CallTransferComplete(uint8 address, uint32 byteCount) override {
		if (USBEndpoint::IsControl(address)) {
			controlCompletionCount++;
			lastControlCompletion.address = address;
			lastControlCompletion.byteCount = byteCount;
		}

		USBFsdev::CallTransferComplete(address, byteCount);
	}


private:
	// The table index of an endpoint address: the 16 OUT numbers, then the 16 IN numbers.
	static std::size_t SlotOf(uint8 address) {
		return (USBEndpoint::IsIn(address) ? 16U : 0U) + USBEndpoint::Number(address);
	}


	// A bus reset leaves the control pipe open with 64-byte packets, as the port does.
	void OpenControlEndpoint(uint8 address) {
		EndpointConfig& config = configs[SlotOf(address)];
		config.address = address;
		config.type = USBEndpointType::Control;
		config.maxPacketSize = MaxPacketBytes;
		opened[SlotOf(address)] = true;
	}
};
