#include "SimCheck.h"
#include <Drivers/Interface/VUB/TestKit/BusLine.h>
#include <Drivers/Interface/VUB/TestKit/Wire.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


// The sink of one node's inbox: it keeps the first bytes it is fed and counts all of them.
struct Heard {
	std::array<uint8, 8> bytes = {};
	std::size_t count = 0;


	void Feed(uint8 value) {
		if (count < bytes.size()) {
			bytes[count] = value;
		}

		count++;
	}
};


// Three nodes on one bus with no faults: a write by any node reaches every node, the writer's own inbox included, in the order written.
void TestEveryNodeHearsEveryWrite() {
	VUB::Faults faults;
	VUB::BusLine<3, 16> bus(faults);
	const uint8 first[3] = {1, 2, 3};
	const uint8 second[2] = {9, 8};
	bus.Write(std::span<const uint8>(first, 3));
	bus.Write(std::span<const uint8>(second, 2));

	for (std::size_t node = 0; node < 3; node++) {
		Heard heard;
		bus.Deliver(node, heard);
		SIM_EXPECT(heard.count == 5);
		SIM_EXPECT(heard.bytes[0] == 1);
		SIM_EXPECT(heard.bytes[1] == 2);
		SIM_EXPECT(heard.bytes[2] == 3);
		SIM_EXPECT(heard.bytes[3] == 9);
		SIM_EXPECT(heard.bytes[4] == 8);
	}
}


// A bus taken down loses the write on every node, and the line delivers nothing for it; a write after the line is up is heard.
void TestDownBusLosesTheWriteOnEveryNode() {
	VUB::Faults faults;
	VUB::BusLine<2, 16> bus(faults);
	const uint8 frame[2] = {4, 5};
	bus.SetDown(true);
	bus.Write(std::span<const uint8>(frame, 2));
	bus.SetDown(false);

	for (std::size_t node = 0; node < 2; node++) {
		Heard lost;
		bus.Deliver(node, lost);
		SIM_EXPECT(lost.count == 0);
		SIM_EXPECT(bus.Counts(node).outaged == 2);
	}

	bus.Write(std::span<const uint8>(frame, 2));
	Heard heard;
	bus.Deliver(1, heard);
	SIM_EXPECT(heard.count == 2);
	SIM_EXPECT(heard.bytes[0] == 4);
}


int main() {
	TestEveryNodeHearsEveryWrite();
	TestDownBusLosesTheWriteOnEveryNode();
	return SimFinish("TestVubBusLine");
}
