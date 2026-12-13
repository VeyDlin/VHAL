#include "SimCheck.h"
#include "Doubles.h"
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/TestKit/Loopback.h>
#include <Utilities/DataTypes.h>


// Blocks that miss one member of their contract. Each concept must reject them.
struct NoDecodeTransform {
	static constexpr std::size_t growth = 0;
	static constexpr uint32 fingerprint = 1;


	Result<std::size_t> Encode(const Vub::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		(void)out;
		return in.size();
	}
};


struct NoNextLayer {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 2;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = true;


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


// A link with a stream form and no traits: it is not a link at all.
struct NoTraitsLink {
	Result<std::size_t> Write(std::span<const uint8> bytes) {
		return bytes.size();
	}
};


using StreamLink = Vub::StreamEnd<64, 16>;
using PacketLink = Vub::PacketEnd<64, 16>;


static_assert(Vub::TransformBlock<XorTransform>);
static_assert(Vub::TransformBlock<FlagProbe>);
static_assert(!Vub::TransformBlock<NoDecodeTransform>);

static_assert(Vub::FramingBlock<FlagFraming>);
static_assert(!Vub::FramingBlock<XorTransform>);

static_assert(Vub::LayerBlock<TestLayer>);
static_assert(!Vub::LayerBlock<NoNextLayer>);

static_assert(Vub::StreamLink<StreamLink>);
static_assert(!Vub::PacketLink<StreamLink>);
static_assert(Vub::PacketLink<PacketLink>);
static_assert(!Vub::StreamLink<PacketLink>);
static_assert(Vub::LinkBlock<StreamLink>);
static_assert(Vub::LinkBlock<PacketLink>);
static_assert(!Vub::LinkBlock<NoTraitsLink>);
static_assert(!Vub::LinkBlock<int>);


void TestConceptsAccept() {
	SIM_EXPECT(Vub::TransformBlock<XorTransform>);
	SIM_EXPECT(Vub::LayerBlock<TestLayer>);
}


int main() {
	TestConceptsAccept();
	return SimFinish("TestVubConcepts");
}
