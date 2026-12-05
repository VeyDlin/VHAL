#pragma once
#include <VHAL.h>
#include <array>
#include <cstddef>
#include <span>
#include <utility>


// The bookkeeping of a scripted host adapter over a port's register model, shared by the G4 fsdev adapter and the F4 OTG FS adapter.
// A port exposes no endpoint table, stall count, transfer room or endpoint 0 completion, so the adapter keeps those from the calls the
// port accepted. Port is the port class the adapter derives from. Each adapter adds the host side of its register model (SETUP, IN,
// OUT, bus events) and the checks of its register.
template<typename Port>
class ScriptedHostState : public Port {
public:
	using EndpointConfig = typename Port::EndpointConfig;

	// The endpoint numbers, and the table slots of the OUT numbers followed by the IN numbers.
	static constexpr std::size_t NumberCount = 16;
	static constexpr std::size_t SlotCount = 2 * NumberCount;
	// The packet size of the control pipe that a bus reset opens.
	static constexpr uint16 ControlPacketBytes = 64;

	// The last completed endpoint 0 transfer, as the core received it (the same shape as SimUSBDeviceAdapter::ControlCompletion).
	struct ControlCompletion {
		uint8 address = 0;
		uint32 byteCount = 0;
	};


private:
	std::array<EndpointConfig, SlotCount> configs;
	std::array<bool, SlotCount> opened = {};
	std::array<uint32, SlotCount> stallCounts = {};
	// The OUT transfers: the size the port was asked to fill, and the bytes of it the port has kept so far.
	std::array<std::size_t, NumberCount> outRoom = {};
	std::array<std::size_t, NumberCount> outKept = {};
	uint32 controlCompletionCount = 0;
	ControlCompletion lastControlCompletion;


public:
	template<typename... Args>
	explicit ScriptedHostState(Args&&... args)
		: Port(std::forward<Args>(args)...) {
	}


	// Endpoint 0 completions the core has received, and the last one. Counted as SimUSBDeviceAdapter counts them.
	uint32 GetControlCompletionCount() const {
		return controlCompletionCount;
	}


	ControlCompletion GetLastControlCompletion() const {
		return lastControlCompletion;
	}


	uint32 GetStallCount(uint8 address) const {
		return stallCounts[SlotOf(address)];
	}


	const EndpointConfig* FindEndpoint(uint8 address) const {
		const std::size_t slot = SlotOf(address);
		return opened[slot] ? &configs[slot] : nullptr;
	}


	ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		const ResultStatus status = Port::OpenEndpoint(config);
		if (status == ResultStatus::ok) {
			const std::size_t slot = SlotOf(config.address);
			configs[slot] = config;
			opened[slot] = true;
		}

		return status;
	}


	ResultStatus CloseEndpoint(uint8 address) override {
		const ResultStatus status = Port::CloseEndpoint(address);
		if (status == ResultStatus::ok) {
			opened[SlotOf(address)] = false;
		}

		return status;
	}


	// Closes the endpoints of numbers 1 to 15, as the port does. Endpoint 0 stays open.
	void CloseAllEndpoints() override {
		Port::CloseAllEndpoints();
		CloseEndpointsExceptControl();
	}


	ResultStatus StartOutTransfer(uint8 address, std::span<uint8> buffer) override {
		const ResultStatus status = Port::StartOutTransfer(address, buffer);
		if (status == ResultStatus::ok) {
			outRoom[USBEndpoint::Number(address)] = buffer.size();
			outKept[USBEndpoint::Number(address)] = 0;
		}

		return status;
	}


	ResultStatus Stall(uint8 address) override {
		const ResultStatus status = Port::Stall(address);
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

		Port::CallTransferComplete(address, byteCount);
	}


	// A bus reset leaves the control pipe open with 64-byte packets, as the port does.
	void OpenControlEndpoint(uint8 address) {
		EndpointConfig& config = configs[SlotOf(address)];
		config.address = address;
		config.type = USBEndpointType::Control;
		config.maxPacketSize = ControlPacketBytes;
		opened[SlotOf(address)] = true;
	}


	// A bus reset closes every endpoint but the control pipe.
	void CloseEndpointsExceptControl() {
		for (uint8 number = 1; number < NumberCount; number++) {
			opened[SlotOf(USBEndpoint::MakeOut(number))] = false;
			opened[SlotOf(USBEndpoint::MakeIn(number))] = false;
		}
	}


	// Keeps size bytes of an OUT transfer's packet if they fit the room the port was given. A packet that does not fit is not kept.
	bool KeepOutPacket(uint8 number, std::size_t size) {
		if (outKept[number] + size > outRoom[number]) {
			return false;
		}

		outKept[number] += size;
		return true;
	}


private:
	static std::size_t SlotOf(uint8 address) {
		return (USBEndpoint::IsIn(address) ? NumberCount : 0U) + USBEndpoint::Number(address);
	}
};
