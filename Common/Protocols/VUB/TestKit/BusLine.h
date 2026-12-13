#pragma once
#include <Protocols/VUB/TestKit/SimulatedWire.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>
#include <utility>


namespace VUB {


// A shared half-duplex line of Nodes ends, as an RS-485 bus or a UART line with several taps. A write goes onto the line, and every node
// hears it: each node has an inbox of its own, and a write is pushed into every inbox, the writer's own included. Each inbox applies the
// faults on its own, from a seed of its own. The line's state applies to every inbox.
template<std::size_t Nodes, std::size_t Capacity>
class BusLine {
public:
	explicit BusLine(const Faults& faults) : BusLine(faults, std::make_index_sequence<Nodes>()) {
	}


	// Advances every inbox's clock to nowUs.
	void SetNow(uint32 nowUs) {
		for (StreamWire<Capacity>& inbox : inboxes) {
			inbox.SetNow(nowUs);
		}
	}


	// Takes the line down or up. A write while the line is down is lost on every node.
	void SetDown(bool value) {
		for (StreamWire<Capacity>& inbox : inboxes) {
			inbox.SetDown(value);
		}
	}


	// Puts bytes on the line: every node's inbox takes them.
	void Write(std::span<const uint8> bytes) {
		for (StreamWire<Capacity>& inbox : inboxes) {
			inbox.Push(bytes);
		}
	}


	// Hands the node the bytes that are due in its inbox, earliest first.
	template<typename Sink>
	void Deliver(std::size_t node, Sink& sink) {
		inboxes[node].Deliver(sink);
	}


	// What the node's inbox did.
	WireCounts Counts(std::size_t node) const {
		return inboxes[node].Counts();
	}


private:
	template<std::size_t... Index>
	BusLine(const Faults& faults, std::index_sequence<Index...>) : inboxes{{StreamWire<Capacity>(faults, faults.seed ^ (static_cast<uint32>(Index) * 0x9E3779B9u))...}} {
	}


	std::array<StreamWire<Capacity>, Nodes> inboxes;
};


}
