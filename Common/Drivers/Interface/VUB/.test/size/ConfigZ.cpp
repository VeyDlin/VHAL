#include "SizeWire.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Framing/Cobs.h>
#include <Drivers/Interface/VUB/Layer/Reliable.h>
#include <Drivers/Interface/VUB/Requests.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Drivers/Interface/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The stage 4 size rows Z1 to Z7 (design 10.3). SIZE_Z picks the configuration. Each row is the chain minus its baseline: Z1 against the
// same link without an address, Z2 against Z1, Z3 against Z2, Z4 against Z1 with width 1, Z5 against two single-link stacks, Z6 against
// Z1, and Z7 against Z2.

#ifndef SIZE_Z
#define SIZE_Z 1
#endif


namespace Poll {


// Block A of design 2.4, master side: a table of up to Slaves slave addresses, one address byte in front of each packet.
template<std::size_t Slaves>
class MasterSlaves {
public:
	static constexpr std::size_t header = 1;
	static constexpr std::size_t addressBytes = 1;
	static constexpr std::size_t peerCount = Slaves;
	static constexpr uint32 fingerprint = 0x504F4C31;


	Result<std::size_t> Add(const VUB::AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out) {
		if (meta.reach != VUB::Reach::own) {
			return ResultStatus::notSupported;
		}

		Result<std::span<const uint8>> address = AddressOf(meta.peer);
		if (address.IsErr()) {
			return ResultStatus::notFound;
		}

		if (out.size() < header + in.size()) {
			return ResultStatus::invalidParameter;
		}

		out[0] = address.Value()[0];
		std::copy(in.begin(), in.end(), out.begin() + header);
		return header + in.size();
	}


	Result<VUB::Arrival> Read(uint8 port, std::span<const uint8> packet, uint32 nowUs) {
		(void)port;
		(void)nowUs;
		if (packet.size() < header) {
			return ResultStatus::invalidData;
		}

		VUB::Arrival arrival;
		arrival.consumed = header;
		arrival.reach = VUB::Reach::own;
		arrival.source = packet.first(1);
		arrival.destination = {};
		Result<uint8> peer = PeerOf(packet.first(1));
		arrival.peer = peer.IsOk() ? peer.Value() : noPeer;
		arrival.verdict = peer.IsOk() ? VUB::Verdict::own : VUB::Verdict::ignore;
		return arrival;
	}


	Result<uint8> PeerOf(std::span<const uint8> address) const {
		if (address.size() != addressBytes) {
			return ResultStatus::notFound;
		}

		for (std::size_t index = 0; index < Slaves; index++) {
			if (used[index] && slaves[index] == address[0]) {
				return static_cast<uint8>(index);
			}
		}

		return ResultStatus::notFound;
	}


	Result<std::span<const uint8>> AddressOf(uint8 peer) const {
		if (peer >= Slaves || !used[peer]) {
			return ResultStatus::notFound;
		}

		return std::span<const uint8>(&slaves[peer], 1);
	}


	Result<uint8> Add(std::span<const uint8> address) {
		if (address.size() != addressBytes || address[0] == 0x00 || address[0] == 0xFF) {
			return ResultStatus::invalidParameter;
		}

		if (PeerOf(address).IsOk()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < Slaves; index++) {
			if (!used[index]) {
				slaves[index] = address[0];
				used[index] = true;
				return static_cast<uint8>(index);
			}
		}

		return ResultStatus::busy;
	}


	ResultStatus Remove(uint8 peer) {
		if (peer >= Slaves || !used[peer]) {
			return ResultStatus::notFound;
		}

		used[peer] = false;
		return ResultStatus::ok;
	}


	Result<std::span<const uint8>> Own() const {
		return std::span<const uint8>(&own, 1);
	}


	ResultStatus SetOwn(std::span<const uint8>) {
		return ResultStatus::notSupported;
	}


private:
	std::array<uint8, Slaves> slaves{};
	std::array<bool, Slaves> used{};
	uint8 own = 0x00;
	static constexpr uint8 noPeer = 255;
};


}


enum class ZCommand : uint8 {
	ask = 0x12
};


enum class ZStatus : uint8 {
	done = 0
};


using ZCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<ZCommand::ask>()
			.Reply<ZStatus>()
			.Broadcastable()
			.Gathered()
			.ReplyTimeoutMs(100)
			.TicketTimeoutMs(1000);
}>;


void OnZFinal(const VUB::Final<ZStatus, VUB::NoBody>&) {
}


void SizeReceiveAddressed(const VUB::AddressMeta&, std::span<const uint8> payload) {
	uint32 sum = 0;
	for (uint8 byte : payload) {
		sum = sum + byte;
	}

	sizeReceived = sizeReceived + sum;
}


#if SIZE_Z == 1
using ZAddress = VUB::Address<1, 1>;
#elif SIZE_Z == 2 || SIZE_Z == 3 || SIZE_Z == 7
using ZAddress = VUB::Address<1, 4, true, true, false, false, 16, 60000>;
#elif SIZE_Z == 4
using ZAddress = VUB::Address<12, 1>;
#elif SIZE_Z == 5
using ZAddress = VUB::Address<1, 4, true, false, true, true>;
#elif SIZE_Z == 6
using ZAddress = Poll::MasterSlaves<4>;
#endif


using ZCrc = VUB::Crc<Checksum::Crc16Modbus>;
using ZCobs = VUB::Cobs;


#if SIZE_Z == 3
using ZReliable = VUB::ReliableOf<40, 1, true, 4, VUB::ReliableOptions<40, 1>{}, VUB::AddressMeta>;
#endif

#if SIZE_Z == 7
using ZRequests = VUB::RequestsOf<ZCommands, VUB::Handlers<>, VUB::RequestsOptions{}, VUB::AddressMeta>;
#endif


#if SIZE_Z == 1 || SIZE_Z == 2 || SIZE_Z == 3 || SIZE_Z == 4 || SIZE_Z == 6
using ZStack = VUB::Stack<+[]() {
	return VUB::Builder()
#if SIZE_Z == 3
		.Layer<ZReliable>().Retries(3).TimeoutMs(200).Window(1)
#endif
		.Address<ZAddress>()
		.Transform<ZCrc>()
		.Framing<ZCobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(32)
		.OnReceive<&SizeReceiveAddressed>()
		.Clock<&SizeClock>();
}>;
#elif SIZE_Z == 5
using ZStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.Address<ZAddress>()
		.Routes(4)
		.Port<+[]() {
			return VUB::Hop().Transform<ZCrc>().Framing<ZCobs>().Link<SizeStreamLink>();
		}>()
		.Port<+[]() {
			return VUB::Hop().Transform<ZCrc>().Framing<ZCobs>().Link<SizeStreamLink>();
		}>()
		.MaxPayload(32)
		.OnReceive<&SizeReceiveAddressed>()
		.Clock<&SizeClock>();
}>;
#elif SIZE_Z == 7
using ZStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.Layer<ZRequests>().Open(2).Tickets(1).ReplySlots(2).ReplySlotUs(1000)
		.Address<ZAddress>()
		.Transform<ZCrc>()
		.Framing<ZCobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(32)
		.OnReceive<&SizeReceiveAddressed>()
		.Clock<&SizeClock>();
}>;
#endif


// The stack is a namespace-scope object, as in the other size configurations, so its RAM is in the image like the baseline's.
#if SIZE_Z == 5
SizeStreamLink sizeFirst;
SizeStreamLink sizeSecond;
ZStack stack(sizeFirst, sizeSecond);
#else
SizeStreamLink sizeLink;
ZStack stack(sizeLink);
#endif


template<typename Stack>
void SizeRunAddressed(Stack& stack) {
	std::array<uint8, 32> payload{};
	SizeFill(payload);
	sizeWireLength = 0;
	VUB::AddressMeta meta{};
	meta.peer = 0;
	(void)stack.Send(std::span<const uint8>(payload), meta);
	stack.Process();
	for (std::size_t index = 0; index < sizeWireLength; index++) {
		stack.Feed(sizeWire[index]);
	}

	stack.Process();
}


#if SIZE_Z == 3
template<typename Stack>
void SizeRunAddressedReliable(Stack& stack) {
	std::array<uint8, 32> payload{};
	SizeFill(payload);
	sizeWireLength = 0;
	VUB::AddressMeta meta{};
	meta.peer = 0;
	bool queued = false;
	std::size_t fed = 0;
	for (std::size_t round = 0; round < 32; round++) {
		if (!queued) {
			queued = stack.Send(std::span<const uint8>(payload), meta) == ResultStatus::ok;
		}

		stack.Process();
		if (queued && fed == sizeWireLength) {
			break;
		}

		while (fed < sizeWireLength) {
			stack.Feed(sizeWire[fed]);
			fed++;
		}
	}

	stack.Process();
}
#endif


#if SIZE_Z == 5
template<typename Stack>
void SizeRunPorts(Stack& stack) {
	std::array<uint8, 32> payload{};
	SizeFill(payload);
	sizeWireLength = 0;
	VUB::AddressMeta meta{};
	meta.peer = 0;
	(void)stack.Send(std::span<const uint8>(payload), meta);
	stack.Process();
	for (std::size_t index = 0; index < sizeWireLength; index++) {
		stack.template Feed<0>(sizeWire[index]);
	}

	stack.Process();
}
#endif


void SizeRun() {
#if SIZE_Z == 5
	(void)stack.SetAddress(VUB::Node<1>{{0x01}});
	(void)stack.Peers().Add(VUB::Node<1>{{0x02}});
	SizeRunPorts(stack);
#else
#if SIZE_Z == 6
	(void)stack.Peers().Add(VUB::Node<1>{{0x02}});
#elif SIZE_Z == 4
	VUB::Node<12> own{};
	own.address[0] = 0x01;
	VUB::Node<12> peer{};
	peer.address[0] = 0x02;
	(void)stack.SetAddress(own);
	(void)stack.Peers().Add(peer);
#else
	(void)stack.SetAddress(VUB::Node<1>{{0x01}});
	(void)stack.Peers().Add(VUB::Node<1>{{0x02}});
#endif
#if SIZE_Z == 3
	stack.Find<ZReliable>().SetSession(0x1234);
	SizeRunAddressedReliable(stack);
#elif SIZE_Z == 7
	stack.Requests().SetSession(1);
	(void)stack.Requests().template SendEveryone<ZCommand::ask, &OnZFinal>(VUB::NoBody{});
	SizeRunAddressed(stack);
#else
	SizeRunAddressed(stack);
#endif
#endif
}
