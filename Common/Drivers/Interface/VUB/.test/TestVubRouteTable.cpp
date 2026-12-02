#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Routes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// Four routes, one address byte, no idle time: an entry lives until its port goes down.
using Table = VUB::Routes<1, 4>;

// Two routes that expire after 1000 microseconds without an arrival.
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


// An arrival from the route's own port refreshes the route: it stays fresh for the idle time after the last such arrival.
void TestSamePortRefreshesTheRoute() {
	Idle table;
	const uint8 a[1] = {0x0A};
	table.Learn(Bytes(a, 1), 1, 100);
	table.Learn(Bytes(a, 1), 1, 500);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1499).Value() == 1);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1500).IsErr());
}


// A route that is fresh stays on its port: an arrival from another port does not move it and does not refresh it, so the route
// moves only once its idle time has passed (security finding of the forwarding commit).
void TestFreshRouteDoesNotMoveOnAnotherPort() {
	Idle table;
	const uint8 a[1] = {0x0A};
	table.Learn(Bytes(a, 1), 1, 100);
	table.Learn(Bytes(a, 1), 0, 200);
	SIM_EXPECT(table.Find(Bytes(a, 1), 200).Value() == 1);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1099).Value() == 1);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1100).IsErr());
}


// After the idle time the route has gone; the same arrival on another port learns it there. A legitimate move waits at most IdleUs.
void TestRouteMovesAfterIdle() {
	Idle table;
	const uint8 a[1] = {0x0A};
	table.Learn(Bytes(a, 1), 1, 100);
	table.Learn(Bytes(a, 1), 0, 1100);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1100).Value() == 0);
}


// A port that goes down takes its routes with it, so the next arrival for the address learns the port it came in on.
void TestPortDownLetsTheRouteMove() {
	Table table;
	const uint8 a[1] = {0x0A};
	table.Learn(Bytes(a, 1), 1, 10);
	table.PortDown(1);
	table.Learn(Bytes(a, 1), 0, 20);
	SIM_EXPECT(table.Find(Bytes(a, 1), 20).Value() == 0);
}


// A full table learns a new address only into an idle entry. With every route fresh the new address is not learned and every route stays.
void TestFullTableKeepsFreshRoutes() {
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
	table.Learn(Bytes(e, 1), 0, 50);
	SIM_EXPECT(table.Find(Bytes(a, 1), 50).Value() == 0);
	SIM_EXPECT(table.Find(Bytes(b, 1), 50).Value() == 1);
	SIM_EXPECT(table.Find(Bytes(c, 1), 50).Value() == 2);
	SIM_EXPECT(table.Find(Bytes(d, 1), 50).Value() == 3);
	SIM_EXPECT(table.Find(Bytes(e, 1), 50).IsErr());
}


// A full table replaces an idle entry, and only an idle one: a fresh route is not evicted. Of two idle entries the one heard longest ago goes.
void TestFullTableReplacesAnIdleEntry() {
	Idle table;
	const uint8 a[1] = {0x01};
	const uint8 b[1] = {0x02};
	const uint8 c[1] = {0x03};
	table.Learn(Bytes(a, 1), 0, 100);
	table.Learn(Bytes(b, 1), 1, 200);
	table.Learn(Bytes(c, 1), 2, 1100);
	SIM_EXPECT(table.Find(Bytes(a, 1), 1100).IsErr());
	SIM_EXPECT(table.Find(Bytes(b, 1), 1100).Value() == 1);
	SIM_EXPECT(table.Find(Bytes(c, 1), 1100).Value() == 2);

	const uint8 d[1] = {0x04};
	table.Learn(Bytes(d, 1), 3, 2000);
	SIM_EXPECT(table.Find(Bytes(b, 1), 2000).IsErr());
	SIM_EXPECT(table.Find(Bytes(c, 1), 2000).Value() == 2);
	SIM_EXPECT(table.Find(Bytes(d, 1), 2000).Value() == 3);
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
	TestSamePortRefreshesTheRoute();
	TestFreshRouteDoesNotMoveOnAnotherPort();
	TestRouteMovesAfterIdle();
	TestPortDownLetsTheRouteMove();
	TestFullTableKeepsFreshRoutes();
	TestFullTableReplacesAnIdleEntry();
	TestIdleRouteExpires();
	TestPortDownClearsItsRoutes();
	return SimFinish("TestVubRouteTable");
}
