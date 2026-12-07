// expect: a field follows the Tail: a Tail is the last field of its body
#include <Protocols/VUB/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct SnippetBody {
	uint8 kind = 0;
	std::array<uint8, 4> data{};
	uint8 size = 0;
	uint8 late = 0;
};


namespace VUB {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>()
			.Field<&SnippetBody::kind>()
			.Tail<&SnippetBody::data, &SnippetBody::size>()
			.Field<&SnippetBody::late>();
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
