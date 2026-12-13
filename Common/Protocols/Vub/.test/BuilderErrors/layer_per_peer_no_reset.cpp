// expect: VUB: a layer with perPeer declares ResetPeer(peer): a freed peer index reaches it
#include "SnippetSupport.h"


// A layer that keeps state per peer (perPeer), and has no ResetPeer: a freed peer index would never reach it, so its state would
// belong to the peer that takes the index. The builder refuses it.
struct PerPeerNoReset {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x50505231;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool perPeer = true;


	Result<std::size_t> Add(const Vub::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		(void)out;
		return in.size();
	}


	Result<Vub::Taken> Take(const Vub::Meta&, std::span<const uint8> packet) {
		return Vub::Taken{0, packet.size() > 0};
	}


	void Process(uint32 nowUs, const Vub::Outbox& outbox) {
		(void)nowUs;
		(void)outbox;
	}
};


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<PerPeerNoReset>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
