#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Routes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// Four routes, one address byte, no idle time: an entry lives until it is replaced or its port goes down.
using Table = VUB::Routes<1, 4>;

// Two routes that expire after 1000 ms without an arrival.
using Idle = VUB::Routes<1, 2, 1000>;


std::span<const uint8> Bytes(const uint8* data, std::size_t size) {
	return std::span<const uint8>(data, size);
}


// Learn then Find: the port of the address, and notFound for an address the table has not learned.
void TestLearnThenFind() {
	Table table;
	const uint8 a[1] = {0x0A};
	const uint8 unknown[1] = {0x0B};
	table.Learn(Bytes(a, 1), 1, 0);
	SIM_EXPECT(table.Find(Bytes(a, 1), 0).Value() == 1);
	SIM_EXPECT(table.Find(Bytes(unknown, 1), 0).IsErr());
	SIM_EXPECT(table.Find(Bytes(unknown, 1), 0).Error() == ResultStatus::notFound);
}


// A packet from the same address on another port moves the route to that port and refreshes its time.
void TestArrivalMovesTheRoute() {
	Table table;
	const uint8 a[1] = {0x0A};
	table.Learn(Bytes(a, 1), 0, 10);
	table.Learn(Bytes(a, 1), 2, 20);
	SIM_EXPECT(table.Find(Bytes(a, 1), 20).Value() == 2);
}


// A full table takes a new address in place of the entry heard the longest time ago; the other entries stay.
void TestFullTableReplacesTheOldest() {
	Table table;
	const uint8 a[1] = {0x01};
	const uint8 b[1] = {0x02};
	const uint8 c[1] = {0x03};
	const uint8 d[1] = {0x04};
	const uint8 e[1] = {0x05};
	table.Learn(Bytes(a, 1), 0, 10);
	table.Learn(Bytes(b, 1), 1, 20);
	table.Learn(Bytes(c, 1), 2, 30);
	table.Learn(Bytes(d, 1), 3, 40);
	table.Learn(Bytes(a, 1), 0, 50);
	table.Learn(Bytes(e, 1), 1, 60);
	SIM_EXPECT(table.Find(Bytes(b, 1), 60).IsErr());
	SIM_EXPECT(table.Find(Bytes(a, 1), 60).Value() == 0);
	SIM_EXPECT(table.Find(Bytes(c, 1), 60).Value() == 2);
	SIM_EXPECT(table.Find(Bytes(d, 1), 60).Value() == 3);
	SIM_EXPECT(table.Find(Bytes(e, 1), 60).Value() == 1);
}


// With an idle time, a route not heard for the idle time is notFound; a route heard inside it is found.
void TestIdleRouteExpires() {
	Idle table;
	const uint8 a[1] = {0x0A};
	table.Learn(Bytes(a, 1), 1, 100);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1099).Value() == 1);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1100).IsErr());
}


// PortDown clears the routes of that port only.
void TestPortDownClearsItsRoutes() {
	Table table;
	const uint8 a[1] = {0x01};
	const uint8 b[1] = {0x02};
	table.Learn(Bytes(a, 1), 0, 0);
	table.Learn(Bytes(b, 1), 1, 0);
	table.PortDown(0);
	SIM_EXPECT(table.Find(Bytes(a, 1), 0).IsErr());
	SIM_EXPECT(table.Find(Bytes(b, 1), 0).Value() == 1);
}


int main() {
	TestLearnThenFind();
	TestArrivalMovesTheRoute();
	TestFullTableReplacesTheOldest();
	TestIdleRouteExpires();
	TestPortDownClearsItsRoutes();
	return SimFinish("TestVubRouteTable");
}
