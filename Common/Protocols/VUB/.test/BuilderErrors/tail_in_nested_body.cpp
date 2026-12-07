// expect: a nested body has a Tail: a Tail ends a top-level body only
#include <Protocols/VUB/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct SnippetInner {
	uint8 kind = 0;
	std::array<uint8, 4> data{};
	uint8 size = 0;
};


struct SnippetBody {
	uint8 outer = 0;
	SnippetInner inner{};
};


namespace VUB {

template<>
struct BodyOf<SnippetInner> {
	static consteval auto Layout() {
		return Fields<SnippetInner>()
			.Field<&SnippetInner::kind>()
			.Tail<&SnippetInner::data, &SnippetInner::size>();
	}
};


template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>()
			.Field<&SnippetBody::outer>()
			.Field<&SnippetBody::inner>();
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
