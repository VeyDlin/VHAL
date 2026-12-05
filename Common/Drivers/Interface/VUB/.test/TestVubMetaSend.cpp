#include "SimCheck.h"
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Outbox.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// The outbox of a chain with an address block sends an AddressMeta: the send hands the function the meta it was given, so the peer and the
// reach reach the function intact. A copy into a Meta would cut them off. The outbox of a chain without an address block is the Meta outbox.


inline uint32 testAddressSends = 0;
inline uint32 testPlainSends = 0;
inline uint8 testSentPeer = 0;
inline uint8 testSentFlags = 0;
inline VUB::Reach testSentReach = VUB::Reach::own;


ResultStatus RecordAddressSend(void*, std::span<const uint8>, const VUB::AddressMeta& meta) {
	testAddressSends++;
	testSentPeer = meta.peer;
	testSentFlags = meta.flags;
	testSentReach = meta.reach;
	return ResultStatus::ok;
}


ResultStatus RecordPlainSend(void*, std::span<const uint8>, const VUB::Meta& meta) {
	testPlainSends++;
	testSentFlags = meta.flags;
	return ResultStatus::ok;
}


// A send that names peer 3 and the mask reach reaches the function with peer 3 and the mask reach, and the flags as given.
void TestAddressSendKeepsPeerAndReach() {
	testAddressSends = 0;
	testSentPeer = 0;
	testSentFlags = 0;
	testSentReach = VUB::Reach::own;
	VUB::OutboxOf<VUB::AddressMeta> outbox(nullptr, &RecordAddressSend, nullptr, nullptr);
	VUB::AddressMeta meta;
	meta.peer = 3;
	meta.reach = VUB::Reach::mask;
	meta.flags = VUB::Meta::ResentBelowFlag;
	const std::array<uint8, 2> packet{0x12, 0x34};
	SIM_EXPECT(outbox.Send(packet, meta) == ResultStatus::ok);
	SIM_EXPECT(testAddressSends == 1);
	SIM_EXPECT(testSentPeer == 3);
	SIM_EXPECT(testSentReach == VUB::Reach::mask);
	SIM_EXPECT(testSentFlags == 0x02);
}


// The peer of a send to peer 255 (the sender that is not in the table) is not changed on its way to the function.
void TestAddressSendKeepsPeer255() {
	testAddressSends = 0;
	testSentPeer = 0;
	VUB::OutboxOf<VUB::AddressMeta> outbox(nullptr, &RecordAddressSend, nullptr, nullptr);
	VUB::AddressMeta meta;
	meta.peer = 255;
	const std::array<uint8, 1> packet{0x77};
	SIM_EXPECT(outbox.Send(packet, meta) == ResultStatus::ok);
	SIM_EXPECT(testSentPeer == 255);
}


// The outbox of a chain without an address block is the Meta outbox, and a send with no meta sends the flags of a plain Meta: zero.
void TestPlainOutboxIsMetaOutbox() {
	SIM_EXPECT((std::is_same_v<VUB::Outbox, VUB::OutboxOf<VUB::Meta>>));
	SIM_EXPECT((!std::is_same_v<VUB::OutboxOf<VUB::AddressMeta>, VUB::Outbox>));
	testPlainSends = 0;
	testSentFlags = 0xFF;
	VUB::Outbox outbox(nullptr, &RecordPlainSend, nullptr, nullptr);
	const std::array<uint8, 1> packet{0x01};
	SIM_EXPECT(outbox.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(testPlainSends == 1);
	SIM_EXPECT(testSentFlags == 0);
}


int main() {
	TestAddressSendKeepsPeerAndReach();
	TestAddressSendKeepsPeer255();
	TestPlainOutboxIsMetaOutbox();
	return SimFinish("TestVubMetaSend");
}
