#include "CommandSim.h"
#include <Utilities/CommandLine/CommandMessages.h>
#include <Utilities/CommandLine/CommandStatusText.h>
#include <Utilities/CommandLine/CommandTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>


// Host tests of the status names of a failed command: the last status of the table prints its name, an ordinary status prints its
// name, a status above the table prints "unknown", whether it is given as a value or cast from a number outside the enumeration, and
// every entry of the table is a non-empty name.


namespace {


// The command writer only reads the set's HasFloat, and a set with no float argument does not link the float text.
struct TextSet {
	static constexpr bool HasFloat = false;
};


// Writes the failed command "fail" with the given status and returns the console text.
std::string FailedLine(ResultStatus status) {
	CommandSim::RecordingPrint out;
	CommandEvent event;
	event.kind = CommandEventKind::CommandFailed;
	event.command = "fail";
	event.status = status;
	CommandWriteEvent<TextSet>(out, event);
	return out.Text();
}


void CheckLastStatusName() {
	CommandExpect(FailedLine(lastResultStatus) == "fail: connectionReset\r\n");
	CommandExpect(CommandStatusName(lastResultStatus) == "connectionReset");
	CommandExpect(FailedLine(ResultStatus::tooManyTransactions) == "fail: tooManyTransactions\r\n");
}


void CheckOrdinaryStatusName() {
	CommandExpect(FailedLine(ResultStatus::ok) == "fail: ok\r\n");
	CommandExpect(FailedLine(ResultStatus::invalidParameter) == "fail: invalidParameter\r\n");
}


// The first value past the table: the table has lastResultStatus + 1 entries, so this value has no name.
void CheckJustAboveTable() {
	std::size_t firstPastTable = static_cast<std::size_t>(lastResultStatus) + 1;
	ResultStatus beyond = static_cast<ResultStatus>(static_cast<uint8>(firstPastTable));
	CommandExpect(FailedLine(beyond) == "fail: unknown\r\n");
	CommandExpect(CommandStatusName(beyond) == "unknown");
}


// A value at the top of the byte, as a corrupted status would be.
void CheckTopOfByte() {
	ResultStatus corrupt = static_cast<ResultStatus>(static_cast<uint8>(255));
	CommandExpect(FailedLine(corrupt) == "fail: unknown\r\n");
}


// Every status from zero to the last one has a name, so no entry of the table is left empty.
void CheckEveryNameNonEmpty() {
	for (std::size_t index = 0; index <= static_cast<std::size_t>(lastResultStatus); index++) {
		CommandExpect(!CommandStatusNames[index].empty());
	}
}


}


int main() {
	CheckLastStatusName();
	CheckOrdinaryStatusName();
	CheckJustAboveTable();
	CheckTopOfByte();
	CheckEveryNameNonEmpty();
	return CommandSim::Finish("CommandStatusName");
}
