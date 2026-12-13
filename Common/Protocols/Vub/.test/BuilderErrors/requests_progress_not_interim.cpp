// expect: an interim handler names a command that is not Interim() or Cancellable()
#include <Protocols/Vub/Requests/Handlers.h>


enum class SnippetCommand : uint8 {
	stop = 0x13
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::stop>()
			.Reply<SnippetStatus>();
}>;


void OnStopProgress(const Vub::Progress<SnippetStatus>& progress);
static_assert(Vub::CheckProgress<Set, SnippetCommand::stop, &OnStopProgress>());
