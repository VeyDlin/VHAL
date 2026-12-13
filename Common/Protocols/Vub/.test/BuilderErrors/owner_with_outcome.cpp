// expect: remove the handler
#include "SnippetSupport.h"
#include <Protocols/Vub/Layer/Reliable.h>


// The layer above Reliable takes the outcomes; an OnOutcome of the application on the same Reliable is refused.
void SnippetOutcome(const Vub::Outcome&) {
}


struct OwnerLayer {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x4F574E31;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool wantsOwner = true;


	static void DeliveryOutcome(const Vub::Outcome&) {
	}


	static void DeliveryRestart(void*, uint8) {
	}


	Result<std::size_t> Add(const Vub::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		(void)out;
		return in.size();
	}


	Result<Vub::Taken> Take(const Vub::Meta&, std::span<const uint8>) {
		return Vub::Taken{0, true};
	}


	void Process(uint32, const Vub::Outbox&) {
	}
};


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<OwnerLayer>()
		.Layer<Vub::ReliableOf<32, 4>>().Retries(3).OnOutcome<&SnippetOutcome>()
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 3);
