// expect: the Help line copy is shorter than the longest help line
#include "CommandErrorApp.h"
#include <Utilities/CommandLine/CommandHelp.h>
#include <Utilities/CommandLine/CommandLine.h>


// A group whose name, with help and -h, is longer than the default Help copy. The set needs HelpModule with a larger copy; the
// default Help is a compile error. Process forces the line end, where Help checks the copy against the set.
using Child = CommandSet<+[] {
	return CommandSetBuilder()
		.Command("go", "go there", &ErrKey, Argument<uint8>("code"));
}>;


using Set = CommandSet<+[] {
	return CommandSetBuilder()
		.Group<Child>("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "a long group");
}>;


void Use(ErrApp& app, Print& out) {
	CommandLine<Set, ErrApp, Help> console(app, out);
	console.Process();
}
