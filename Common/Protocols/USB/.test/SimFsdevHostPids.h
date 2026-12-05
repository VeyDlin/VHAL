#pragma once
#include <VHAL.h>
#include <array>


// The DATA PID rule of the host of an fsdev device, shared by the port tests and the scripted adapters. The host expects one PID
// on each endpoint number and direction, DATA0 or DATA1 (USB 2.0 section 8.6.4). The expected PID alternates on each packet the
// host keeps or ACKs, and a packet with another PID is dropped. CLEAR_FEATURE(ENDPOINT_HALT) resets the PID of its direction to
// DATA0 (USB 2.0 section 9.4.5). A control OUT stage starts at DATA1, after its SETUP (section 8.6.4).
class SimFsdevHostPids {
public:
	static constexpr uint32 NumberCount = 16;


private:
	std::array<bool, NumberCount> inDataOne = {};
	std::array<bool, NumberCount> outDataOne = {};


public:
	bool ExpectsInDataOne(uint8 number) const {
		return inDataOne[number];
	}


	bool ExpectsOutDataOne(uint8 number) const {
		return outDataOne[number];
	}


	// The host kept an IN packet: its next one has the other PID.
	void InPacketKept(uint8 number) {
		inDataOne[number] = !inDataOne[number];
	}


	// The host's OUT packet was ACKed: its next one has the other PID.
	void OutPacketAcked(uint8 number) {
		outDataOne[number] = !outDataOne[number];
	}


	// A SETUP arrived: the control OUT stage that follows starts at DATA1.
	void StartControlOutStage() {
		outDataOne[0] = true;
	}


	// A bus reset: every OUT endpoint's next packet is DATA0.
	void ResetOutPids() {
		outDataOne.fill(false);
	}


	// CLEAR_FEATURE(ENDPOINT_HALT) on an address: the next packet of its direction is DATA0.
	void ClearHalt(uint8 address) {
		const uint8 number = USBEndpoint::Number(address);
		if (USBEndpoint::IsIn(address)) {
			inDataOne[number] = false;
		} else {
			outDataOne[number] = false;
		}
	}
};
