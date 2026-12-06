// expect: raise PayloadCapacity to the value shown
#include "SnippetSupport.h"
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>


// A layer whose packets are 48 bytes, over a CRC of 2 bytes of growth and then Reliable with a 40-byte payload capacity. The packet that
// reaches Reliable is 50 bytes: the message names 50, the value to set. The check counts the CRC, which is not directly above Reliable.
struct WideLayer {
	static constexpr std::size_t header = 0;
	static constexpr std::size_t largestPacket = 48;
	static constexpr uint32 fingerprint = 0x57494445;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;


	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		(void)out;
		return in.size();
	}


	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}


	void Process(uint32, const VUB::Outbox&) {
	}
};


using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<WideLayer>()
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Layer<VUB::ReliableOf<40, 4>>()
		.Link<VUB::PacketEnd<64, 512>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 4);
