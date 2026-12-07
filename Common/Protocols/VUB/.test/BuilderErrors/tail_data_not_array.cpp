// expect: a Tail's data is a std::array<uint8, N>: N is the most bytes the tail can hold
#include <Protocols/VUB/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct SnippetBody {
	uint8 kind = 0;
	uint8 data = 0;
	uint8 size = 0;
};


namespace VUB {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>()
			.Field<&SnippetBody::kind>()
			.Tail<&SnippetBody::data, &SnippetBody::size>();
	}
};

}


using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::start>()
			.Request<SnippetBody>()
			.NoReply();
}>;


static_assert(Set::commandCount == 1);
