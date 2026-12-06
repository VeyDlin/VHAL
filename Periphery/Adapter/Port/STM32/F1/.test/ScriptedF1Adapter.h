#pragma once
#include <VHAL.h>
#include "SimFsdevF1Controller.h"
#include "ScriptedHostState.h"
#include "SimAssert.h"
#include "SimFsdevHostPids.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The F1 fsdev port on the register model of SimFsdevF1Controller.h, with the scripted host the contract suites call. The model is the
// singleton the port's register hooks reach, so each adapter object starts from a reset of it. The bookkeeping the port does not expose
// (endpoint table, stall count, transfer room, endpoint 0 completions) is kept by ScriptedHostState, and the host's DATA PIDs by
// SimFsdevHostPids.
class ScriptedF1Adapter : public ScriptedHostState<USBFsdev<SimFsdevF1Family>> {
public:
	// The F1 board's D+ pull-up is a fixed resistor, so Connect() and Disconnect() report notSupported (the shared helpers read this).
	static constexpr bool fixedPullUp = true;
	// The most tokens one scripted call sends. A transfer of the rules has a few packets, so the bound only stops a transfer that never ends.
	static constexpr uint32 MaxTokensPerCall = 64;
	static constexpr uint32 MaxPacketBytes = 64;


private:
	// The DATA PIDs the host expects, as the fsdev host of the port tests does (SimFsdevHostPids.h).
	SimFsdevHostPids pids;
	// Endpoint 0 stages whose first packet moved with DATA0, as SimUSBDeviceAdapter counts them. Zero when every stage starts at DATA1.
	uint32 toggleMismatchCount = 0;


public:
	ScriptedF1Adapter()
		: ScriptedHostState(SimFsdevF1Controller::RegisterBase) {
		simFsdevF1.Reset();
	}


	~ScriptedF1Adapter() {
		SIM_EXPECT_EQ(simFsdevF1.discardedOutPackets, 0);
	}


	// The scripted host. Each event is served by the port's interrupt before the call returns, as the vector would serve it.
	void InjectBusReset(USBSpeed = USBSpeed::Full) {
		pids.ResetOutPids();
		simFsdevF1.RaiseIstrFlags(USBFsdevIstr::Reset);
		IrqHandler();
		OpenControlEndpoint(0x80);
		OpenControlEndpoint(0x00);
	}


	// A SETUP token: the host's next OUT on endpoint 0 is the data stage, which starts at DATA1.
	void InjectSetup(const USBSetupBytes& setup) {
		pids.StartControlOutStage();
		simFsdevF1.SetupToken(std::span<const uint8>(setup.bytes, USBSetupBytes::Size));
		IrqHandler();
	}


	void InjectSuspend() {
		simFsdevF1.RaiseIstrFlags(USBFsdevIstr::Susp);
		IrqHandler();
	}


	// The host resumes the bus: the controller raises WKUP, and the port ends its suspend and raises onResume.
	void InjectResume() {
		simFsdevF1.RaiseIstrFlags(USBFsdevIstr::Wkup);
		IrqHandler();
	}


	void InjectStartOfFrame(uint16 frame) {
		simFsdevF1.frameNumber = frame;
		simFsdevF1.RaiseIstrFlags(USBFsdevIstr::Sof);
		IrqHandler();
	}


	// Ends the resume signalling that RemoteWakeup() started. The port counts the expected start-of-frame ticks, one per millisecond, and
	// ends the signalling after RemoteWakeupTicks of them. Returns notReady when no signalling is in progress.
	ResultStatus FinishResume() {
		if (!simFsdevF1.ResumeSignalling()) {
			return ResultStatus::notReady;
		}

		for (uint32 tick = 0; tick < RemoteWakeupTicks; tick++) {
			simFsdevF1.RaiseIstrFlags(USBFsdevIstr::Esof);
			IrqHandler();
		}

		return ResultStatus::ok;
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
			answer = simFsdevF1.InToken(static_cast<uint8>(endpoint), packet, length, dataOne);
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

		const uint8 endpoint = static_cast<uint8>(USBEndpoint::Number(address));
		// One call sends one stage. A control stage starts at DATA1 (USB 2.0 section 8.6.4), so endpoint 0 starts at DATA1 each time.
		// The port expects DATA0 for this stage's first packet when its OUT toggle is clear at the start.
		const bool stageStartsWithDataZero = endpoint == 0 && !GetDataToggle(address);
		if (endpoint == 0) {
			pids.StartControlOutStage();
		}

		const std::size_t maxPacketSize = config->maxPacketSize;
		std::size_t offset = 0;
		std::size_t kept = 0;
		SimHandshake answer = SimHandshake::None;
		do {
			const std::size_t chunk = std::min(maxPacketSize, data.size() - offset);
			answer = simFsdevF1.OutToken(endpoint, data.subspan(offset, chunk), pids.ExpectsOutDataOne(endpoint));
			IrqHandler();
			if (answer != SimHandshake::Ack) {
				break;
			}

			if (offset == 0 && stageStartsWithDataZero) {
				toggleMismatchCount++;
			}

			pids.OutPacketAcked(endpoint);
			if (!KeepOutPacket(endpoint, chunk)) {
				break;
			}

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
		return simFsdevF1.DeviceAddress();
	}


	// A transfer is armed while the endpoint's status is VALID in its register: the controller holds a packet for the host or takes one.
	bool HasArmedTransfer(uint8 address) const {
		const uint16 value = ReadEpr(USBEndpoint::Number(address));
		if (USBEndpoint::IsIn(address)) {
			return (value & USBFsdevEpr::TxStatus) == USBFsdevEpr::TxValid;
		}

		return (value & USBFsdevEpr::RxStatus) == USBFsdevEpr::RxValid;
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


	// CLEAR_FEATURE(ENDPOINT_HALT) on an OUT address is the host's request: its DATA PID is DATA0 again.
	ResultStatus ClearStall(uint8 address) override {
		const ResultStatus status = USBFsdev::ClearStall(address);
		if (status == ResultStatus::ok) {
			pids.ClearHalt(address);
		}

		return status;
	}
};
