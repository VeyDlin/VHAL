// expect: an enum field is at most 4 bytes
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};

enum class WideMode : uint64 {
	off = 0
};


struct SnippetBody {
	WideMode mode = WideMode::off;
};


namespace Vub {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>().Field<&SnippetBody::mode>();
	}
};

}


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::start>()
			.Request<SnippetBody>()
			.NoReply();
}>;


static_assert(Set::commandCount == 1);
