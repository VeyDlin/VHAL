#include <VHAL.h>
#include "SimOtgFsAdapter.h"
#include <Drivers/Interface/USB/.test/AdapterRules.h>
#include <algorithm>
#include <array>
#include <span>
#include <vector>


// The F4 OTG FS port on the register model, with the scripted host the contract rules call. The model is the singleton the port's
// hooks reach, so each adapter object starts from a power-up of it. The port keeps no endpoint table, stall count, transfer room or
// resume state that it exposes, so the adapter keeps those from the calls the port accepted, and the rules check what the port does.
class ScriptedF4Adapter : public SimOtgFsAdapter {
public:
	// The most tokens one scripted call sends. A transfer of the rules has a few packets, so the bound only stops a transfer that never ends.
	static constexpr uint32 MaxTokensPerCall = 64;

	// The last completed endpoint 0 transfer, as the core received it (the same shape as ScriptedFsdevAdapter::ControlCompletion).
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
	uint32 controlCompletionCount = 0;
	ControlCompletion lastControlCompletion;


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


	// Endpoint 0 completions the core has received, and the last one. Counted as ScriptedFsdevAdapter counts them.
	uint32 GetControlCompletionCount() const {
		return controlCompletionCount;
	}


	ControlCompletion GetLastControlCompletion() const {
		return lastControlCompletion;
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

			if (outKept[endpoint] + chunk > outRoom[endpoint]) {
				break;
			}

			outKept[endpoint] += chunk;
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


	const EndpointConfig* FindEndpoint(uint8 address) const {
		const std::size_t slot = SlotOf(address);
		return opened[slot] ? &configs[slot] : nullptr;
	}


	// A transfer is armed while its endpoint is enabled and no disable is pending: an abandoned transfer is still enabled in the
	// register until the core completes its disable at the next token.
	bool HasArmedTransfer(uint8 address) const {
		const uint32 base = USBEndpoint::IsIn(address) ? SimOtgFsRegister::InBase : SimOtgFsRegister::OutBase;
		const uint32 control = base + USBEndpoint::Number(address) * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		const uint32 value = SimOtgFsController::Current().Peek(control);
		return (value & SimOtgFsBit::EpEpena) != 0 && (value & SimOtgFsBit::EpEpdis) == 0;
	}


	uint32 GetStallCount(uint8 address) const {
		return stallCounts[SlotOf(address)];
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


	ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		const ResultStatus status = SimOtgFsAdapter::OpenEndpoint(config);
		if (status == ResultStatus::ok) {
			const std::size_t slot = SlotOf(config.address);
			configs[slot] = config;
			opened[slot] = true;
		}

		return status;
	}


	ResultStatus CloseEndpoint(uint8 address) override {
		const ResultStatus status = SimOtgFsAdapter::CloseEndpoint(address);
		if (status == ResultStatus::ok) {
			opened[SlotOf(address)] = false;
			PollAfterClose(address);
		}

		return status;
	}


	void CloseAllEndpoints() override {
		SimOtgFsAdapter::CloseAllEndpoints();
		CloseEndpointsExceptControl();
		ServeInterrupts();
	}


	ResultStatus Disconnect() override {
		const ResultStatus status = SimOtgFsAdapter::Disconnect();
		ServeInterrupts();
		return status;
	}


	ResultStatus StartOutTransfer(uint8 address, std::span<uint8> buffer) override {
		const ResultStatus status = SimOtgFsAdapter::StartOutTransfer(address, buffer);
		if (status == ResultStatus::ok) {
			outRoom[USBEndpoint::Number(address)] = buffer.size();
			outKept[USBEndpoint::Number(address)] = 0;
		}

		return status;
	}


	ResultStatus Stall(uint8 address) override {
		const ResultStatus status = SimOtgFsAdapter::Stall(address);
		if (status == ResultStatus::ok) {
			stallCounts[SlotOf(address)]++;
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

		SimOtgFsAdapter::CallTransferComplete(address, byteCount);
	}


private:
	// The table index of an endpoint address: the 16 OUT numbers, then the 16 IN numbers.
	static std::size_t SlotOf(uint8 address) {
		return (USBEndpoint::IsIn(address) ? 16U : 0U) + USBEndpoint::Number(address);
	}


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


	// A bus reset closes every endpoint but the control pipe, which the port opens again with 64-byte packets.
	void CloseEndpointsExceptControl() {
		for (uint8 number = 1; number < 16; number++) {
			opened[SlotOf(USBEndpoint::MakeOut(number))] = false;
			opened[SlotOf(USBEndpoint::MakeIn(number))] = false;
		}
	}


	void OpenControlEndpoint(uint8 address) {
		EndpointConfig& config = configs[SlotOf(address)];
		config.address = address;
		config.type = USBEndpointType::Control;
		config.maxPacketSize = 64;
		opened[SlotOf(address)] = true;
	}
};


// The fixture of the F4 port: the adapter, the endpoints the hardware has, and what the port does not support. Each false trait states
// the reason; the rules it guards are skipped on this port, and the rest run.
struct F4Fixture {
	using Adapter = ScriptedF4Adapter;
	static constexpr uint8 HardwareEndpointCount = SimOtgFsFamily::EndpointCount;
	// The model raises no bus error for the host to script. The core has no CRC error to report, and the port reports its own faults.
	static constexpr bool ScriptsBusErrors = false;
	// The port refuses isochronous endpoints with notSupported (USBDwc2.h, "Implemented"), so the isochronous rules do not apply.
	static constexpr bool SupportsIsochronous = false;
	// The core has one buffer per endpoint direction, and the port refuses a double-buffer request with notSupported.
	static constexpr bool SupportsDoubleBuffer = false;
	// The two directions of a number have one register each on this core. The shared-register rules describe fsdev.
	static constexpr bool SharesNumberRegister = false;
	// The port keeps the full buffer table and ignores SetHighestEndpointNumber() (the contract's default), so the table rules do not apply.
	static constexpr bool HasHighestEndpointTable = false;
	// A second RemoteWakeup() during a driven resume returns ok and does not restart the signalling (USBDwc2.h, RemoteWakeup()). The
	// contract says notReady only for a bus that is not suspended, which the bus still is during the signalling.
	static constexpr bool RefusesRepeatedWakeup = false;
	// The data toggle of the control pipe is kept by the core's control state machine, and RM0383 applies SD0PID and SD1PID to bulk and
	// interrupt endpoints only. The register does not show the DATA1 that a control IN stage starts with, so the check is not made here.
	static constexpr bool ControlToggleVisible = false;
};


int main() {
	return AdapterRules::Run<F4Fixture>("TestAdapterRulesF4");
}
