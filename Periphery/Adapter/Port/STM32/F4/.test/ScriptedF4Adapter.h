#pragma once
#include <VHAL.h>
#include "SimOtgFsAdapter.h"
#include <Drivers/Interface/USB/.test/AdapterRules.h>
#include <Drivers/Interface/USB/.test/ScriptedHostState.h>
#include <algorithm>
#include <array>
#include <span>
#include <vector>


// The F4 OTG FS port on the register model, with the scripted host the contract rules call. The model is the singleton the port's
// hooks reach, so each adapter object starts from a power-up of it. The bookkeeping the port does not expose (endpoint table, stall
// count, transfer room, endpoint 0 completions) is kept by ScriptedHostState, and the adapter checks the rest through the registers.
class ScriptedF4Adapter : public ScriptedHostState<SimOtgFsAdapter> {
public:
	// The most tokens one scripted call sends. A transfer of the rules has a few packets, so the bound only stops a transfer that never ends.
	static constexpr uint32 MaxTokensPerCall = 64;


public:
	ScriptedF4Adapter() {
		SimOtgFsController::Current().Reset();
	}


	~ScriptedF4Adapter() {
		SIM_EXPECT_EQ(SimOtgFsController::Current().errorCount, 0);
	}


	// The scripted host. Each event is served by the port's interrupt, as the vector would, before the call returns. The port reports
	// full speed only, as the core does.
	void InjectBusReset(USBSpeed = USBSpeed::Full) {
		SimOtgFsController::Current().HostBusReset();
		ServeInterrupts();
		CloseEndpointsExceptControl();
		OpenControlEndpoint(0x80);
		OpenControlEndpoint(0x00);
	}


	void InjectSetup(const USBSetupBytes& setup) {
		SimOtgFsController::Current().HostSetup(std::span<const uint8, USBSetupBytes::Size>(setup.bytes));
		ServeInterrupts();
		FollowAddress();
	}


	void InjectSuspend() {
		SimOtgFsController::Current().HostSuspend();
		ServeInterrupts();
	}


	void InjectStartOfFrame(uint16 frame) {
		SimOtgFsController::Current().HostStartOfFrame(frame);
		ServeInterrupts();
	}


	// The host resumes the bus: the controller raises WKUPINT, and the port ends its suspend and raises onResume.
	void InjectResume() {
		SimOtgFsController::Current().HostResume();
		ServeInterrupts();
	}


	// Ends the resume signalling that RemoteWakeup() started, as the port does after its 10 ms. Returns notReady when no signalling
	// is in progress.
	ResultStatus FinishResume() {
		SimOtgFsController& sim = SimOtgFsController::Current();
		if ((sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlRwusig) == 0) {
			return ResultStatus::notReady;
		}

		for (uint32 i = 0; i <= USBDwc2Timing::DriveResumeMs; i++) {
			SimStepTick();
			TickHandler();
		}

		return ResultStatus::ok;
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

		SimOtgFsController& sim = SimOtgFsController::Current();
		const uint32 endpoint = USBEndpoint::Number(address);
		std::vector<uint8>& data = sim.hostReceived[endpoint];
		data.clear();
		SimOtgHandshake answer = SimOtgHandshake::None;
		for (uint32 token = 0; token < MaxTokensPerCall; token++) {
			answer = Token([&sim, endpoint]() -> SimOtgHandshake {
				return sim.HostIn(endpoint);
			});
			if (answer != SimOtgHandshake::Ack || !HasArmedTransfer(address)) {
				break;
			}
		}

		if (answer == SimOtgHandshake::Stall) {
			data.clear();
			return ResultStatus::accessError;
		}

		if (answer != SimOtgHandshake::Ack) {
			data.clear();
			return ResultStatus::notReady;
		}

		if (data.size() > out.size()) {
			data.clear();
			return ResultStatus::invalidParameter;
		}

		received = static_cast<uint32>(data.size());
		std::copy(data.begin(), data.end(), out.begin());
		data.clear();
		return ResultStatus::ok;
	}


	// The host sends the data in packets of the endpoint's size. The core ACKs each packet, and the port keeps the packets that fit the
	// room of the transfer: a packet that does not fit is dropped whole and completes the transfer, so the rest is not sent. The bytes
	// kept are returned.
	Result<uint32> HostOut(uint8 address, std::span<const uint8> data) {
		if (USBEndpoint::IsIn(address)) {
			return ResultStatus::invalidParameter;
		}

		const EndpointConfig* config = FindEndpoint(address);
		if (config == nullptr) {
			return ResultStatus::notExist;
		}

		SimOtgFsController& sim = SimOtgFsController::Current();
		const uint32 endpoint = USBEndpoint::Number(address);
		const std::size_t maxPacketSize = config->maxPacketSize;
		std::size_t offset = 0;
		std::size_t kept = 0;
		SimOtgHandshake answer = SimOtgHandshake::None;
		do {
			const std::size_t chunk = std::min(maxPacketSize, data.size() - offset);
			const std::span<const uint8> packet = data.subspan(offset, chunk);
			answer = Token([&sim, endpoint, packet]() -> SimOtgHandshake {
				return sim.HostOut(endpoint, packet);
			});
			if (answer != SimOtgHandshake::Ack) {
				break;
			}

			if (!KeepOutPacket(static_cast<uint8>(endpoint), chunk)) {
				break;
			}

			kept += chunk;
			offset += chunk;
		} while (offset < data.size());

		if (answer == SimOtgHandshake::Stall) {
			return ResultStatus::accessError;
		}

		if (answer != SimOtgHandshake::Ack && kept == 0) {
			return ResultStatus::notReady;
		}

		return static_cast<uint32>(kept);
	}


	uint8 GetAddress() const {
		return static_cast<uint8>(SimOtgFsController::Current().MatchedAddress());
	}


	// A transfer is armed while its endpoint is enabled, no disable is pending and the endpoint is not NAKing. An abandoned transfer is
	// still enabled in the register until the core completes its disable at the next token, but a SETUP sets the NAK status of both
	// directions of endpoint 0 (RM0090, "Internal data flow"), so the core no longer accepts its data.
	bool HasArmedTransfer(uint8 address) const {
		const uint32 base = USBEndpoint::IsIn(address) ? SimOtgFsRegister::InBase : SimOtgFsRegister::OutBase;
		const uint32 control = base + USBEndpoint::Number(address) * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		const uint32 value = SimOtgFsController::Current().Peek(control);
		return (value & SimOtgFsBit::EpEpena) != 0 && (value & SimOtgFsBit::EpEpdis) == 0 && (value & SimOtgFsBit::EpNaksts) == 0;
	}


	bool GetDataToggle(uint8 address) const {
		const SimOtgFsController& sim = SimOtgFsController::Current();
		const uint32 endpoint = USBEndpoint::Number(address);
		return (USBEndpoint::IsIn(address) ? sim.ToggleOf(endpoint) : sim.OutToggleOf(endpoint)) != 0;
	}


	// The F4 core has one buffer per endpoint direction. Double buffering is refused, so no endpoint has two.
	bool IsDoubleBuffered(uint8) const {
		return false;
	}


	ResultStatus CloseEndpoint(uint8 address) override {
		const ResultStatus status = ScriptedHostState::CloseEndpoint(address);
		if (status == ResultStatus::ok) {
			PollAfterClose(address);
		}

		return status;
	}


	void CloseAllEndpoints() override {
		ScriptedHostState::CloseAllEndpoints();
		ServeInterrupts();
	}


	ResultStatus Disconnect() override {
		const ResultStatus status = SimOtgFsAdapter::Disconnect();
		ServeInterrupts();
		return status;
	}


private:
	// The interrupt between two host events. The core makes a pending global OUT NAK effective first, as it does on its own; the port
	// asks for it when it closes or abandons an OUT transfer.
	void ServeInterrupts() {
		SimOtgFsController& sim = SimOtgFsController::Current();
		if ((sim.Peek(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsGonakeff) == 0) {
			sim.HostGlobalNakEffective();
		}

		for (uint32 i = 0; i < 8 && sim.InterruptPending(); i++) {
			IrqHandler();
		}
	}


	// The host polls an endpoint after a close. The core completes the disable of an armed endpoint at its next token, and the
	// abandoned transfer raises no event, so the poll only moves the endpoint on to its closed state.
	void PollAfterClose(uint8 address) {
		SimOtgFsController& sim = SimOtgFsController::Current();
		const uint32 endpoint = USBEndpoint::Number(address);
		ServeInterrupts();
		if (USBEndpoint::IsIn(address)) {
			Token([&sim, endpoint]() -> SimOtgHandshake {
				return sim.HostIn(endpoint);
			});
		}
		else {
			Token([&sim, endpoint]() -> SimOtgHandshake {
				return sim.HostOut(endpoint, std::span<const uint8>());
			});
		}
	}


	// The host talks to the address the core answers at. The core latches a SET_ADDRESS at its status stage, and the host moves then.
	void FollowAddress() {
		SimOtgFsController& sim = SimOtgFsController::Current();
		sim.SetHostAddress(sim.MatchedAddress());
	}


	// One token of the host, served by the port. The core completes a pending disable at a token and answers it with no handshake, so
	// a token with no answer is sent once more, as the host does for the next token.
	template<typename Send>
	SimOtgHandshake Token(Send send) {
		SimOtgHandshake answer = send();
		ServeInterrupts();
		if (answer == SimOtgHandshake::None) {
			answer = send();
			ServeInterrupts();
		}

		FollowAddress();
		return answer;
	}
};
