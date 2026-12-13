// expect: must take its owner
#include "SnippetSupport.h"
#include <Protocols/Vub/Layer/Reliable.h>


// A layer that asks for its owner to be given to the block below it. The block below is a plain layer, which cannot take an owner: the
// stack refuses it when it is built.
struct OwnerLayer {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x4F574E33;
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


struct PlainBelow {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x504C4E42;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;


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
		.Layer<PlainBelow>()
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(8)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


inline void BuildStack(Vub::PacketEnd<64, 512>& link) {
	Stack stack(link);
	(void)stack;
}
