#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

#include "Options.h"

namespace {


int checks = 0;
int failures = 0;


void Expect(bool condition, const char* what) {
	checks++;
	if (!condition) {
		failures++;
		std::printf("FAIL: %s\n", what);
	}
}


// Parses a command line given as words, without the program name. Returns the parse result and the error text.
ParseResult ParseWords(const std::vector<std::string>& words, Options& options, std::string& error) {
	std::vector<std::string> storage;
	storage.push_back("usbbench");
	storage.insert(storage.end(), words.begin(), words.end());

	std::vector<char*> argv;
	for (std::string& word : storage) {
		argv.push_back(word.data());
	}

	return ParseOptions(static_cast<int>(argv.size()), argv.data(), options, error);
}


// Parses the words and checks the result. The error is only checked to be non-empty when a failure is expected.
void CheckParse(const char* what, const std::vector<std::string>& words, ParseResult expected) {
	Options options;
	std::string error;
	ParseResult result = ParseWords(words, options, error);
	Expect(result == expected, what);
	if (expected == ParseResult::Error) {
		Expect(!error.empty(), what);
	}
}


void CheckList() {
	Options options;
	std::string error;
	Expect(ParseWords({ "list" }, options, error) == ParseResult::Ok, "list parses");
	Expect(options.command == Command::List, "list selects the list command");
	Expect(options.serial.empty(), "list has no serial by default");
	Expect(!options.allDevices, "list has no --all by default");

	CheckParse("list takes no argument", { "list", "extra" }, ParseResult::Error);
	CheckParse("list refuses --serial", { "list", "--serial", "ABC" }, ParseResult::Error);
	CheckParse("list refuses --all", { "list", "--all" }, ParseResult::Error);
}


void CheckSerial() {
	Options options;
	std::string error;
	Expect(ParseWords({ "in", "64k" }, options, error) == ParseResult::Ok, "in without --serial parses");
	Expect(options.serial.empty(), "without --serial the serial is empty");
	Expect(!options.allDevices, "without --all the switch is off");

	Options spaced;
	Expect(ParseWords({ "in", "64k", "--serial", "0A1B2C" }, spaced, error) == ParseResult::Ok, "--serial with a separate value");
	Expect(spaced.serial == "0A1B2C", "--serial takes the value after it");

	Options joined;
	Expect(ParseWords({ "--serial=0A1B2C", "info" }, joined, error) == ParseResult::Ok, "--serial=value parses");
	Expect(joined.serial == "0A1B2C", "--serial=value takes the value");
	Expect(joined.command == Command::Info, "--serial before the command still selects it");

	CheckParse("--serial needs a value", { "info", "--serial" }, ParseResult::Error);
	CheckParse("--serial needs a non-empty value", { "in", "64k", "--serial", "" }, ParseResult::Error);
	CheckParse("--serial= needs a non-empty value", { "in", "64k", "--serial=" }, ParseResult::Error);

	// "--serial --all" must not take the switch as the serial number: the value is refused, and the switch is not applied.
	Options swallowed;
	ParseResult swallowedResult = ParseWords({ "in", "64k", "--serial", "--all" }, swallowed, error);
	Expect(swallowedResult == ParseResult::Error, "--serial followed by --all is refused");
	Expect(error.find("--serial needs a value") != std::string::npos, "the refusal says --serial needs a value");
	Expect(swallowed.serial.empty() && !swallowed.allDevices, "the refused --serial sets neither the serial nor --all");

	CheckParse("--serial=--all is refused", { "in", "64k", "--serial=--all" }, ParseResult::Error);
	CheckParse("--serial followed by another option is refused", { "info", "--serial", "--backend" }, ParseResult::Error);
}


void CheckAll() {
	Options options;
	std::string error;
	Expect(ParseWords({ "in", "64k", "--all" }, options, error) == ParseResult::Ok, "in --all parses");
	Expect(options.allDevices, "--all sets the switch");
	Expect(options.serial.empty(), "--all leaves the serial empty");

	Options first;
	Expect(ParseWords({ "--all", "out", "64k" }, first, error) == ParseResult::Ok, "--all before the command parses");
	Expect(first.allDevices && first.command == Command::Out, "--all before the command sets the switch");

	Options loopback;
	Expect(ParseWords({ "loopback", "64k", "--all" }, loopback, error) == ParseResult::Ok, "loopback --all parses");
	Expect(loopback.allDevices, "loopback --all sets the switch");

	Options sourceSink;
	Expect(ParseWords({ "sourcesink", "64k", "--all" }, sourceSink, error) == ParseResult::Ok, "sourcesink --all parses");
	Expect(sourceSink.allDevices, "sourcesink --all sets the switch");

	CheckParse("info refuses --all", { "info", "--all" }, ParseResult::Error);
	CheckParse("counters refuses --all", { "counters", "--all" }, ParseResult::Error);
	CheckParse("reconnect refuses --all", { "reconnect", "500", "--all" }, ParseResult::Error);
	CheckParse("--all and --serial together are refused", { "in", "64k", "--all", "--serial", "ABC" }, ParseResult::Error);
	CheckParse("--all does not take a value", { "in", "64k", "--all=1" }, ParseResult::Error);
}


void CheckFillFlash() {
	Options options;
	std::string error;
	Expect(ParseWords({ "fillflash", "16m" }, options, error) == ParseResult::Ok, "fillflash 16m parses");
	Expect(options.command == Command::FillFlash, "fillflash selects the fillflash command");
	Expect(options.bytes == 16777216U, "fillflash 16m is 16777216 bytes");
	Expect(FlashBlocksValue(options.bytes) == 4096, "fillflash 16m sends wValue 4096");

	Options small;
	Expect(ParseWords({ "fillflash", "4k" }, small, error) == ParseResult::Ok, "fillflash 4k parses");
	Expect(FlashBlocksValue(small.bytes) == 1, "fillflash 4k sends wValue 1");

	Options withSerial;
	Expect(ParseWords({ "--serial", "ABC", "fillflash", "20k" }, withSerial, error) == ParseResult::Ok, "fillflash with --serial parses");
	Expect(FlashBlocksValue(withSerial.bytes) == 5, "fillflash 20k sends wValue 5");

	CheckParse("fillflash needs a byte count", { "fillflash" }, ParseResult::Error);
	CheckParse("fillflash refuses zero", { "fillflash", "0" }, ParseResult::Error);
	CheckParse("fillflash refuses a length that is not whole blocks", { "fillflash", "4097" }, ParseResult::Error);
	CheckParse("fillflash refuses 100 bytes", { "fillflash", "100" }, ParseResult::Error);
	CheckParse("fillflash refuses more than the flash", { "fillflash", "17m" }, ParseResult::Error);
	CheckParse("fillflash refuses the whole flash plus one block", { "fillflash", "16781312" }, ParseResult::Error);
	CheckParse("fillflash takes one byte count", { "fillflash", "4k", "4k" }, ParseResult::Error);
	CheckParse("fillflash refuses --all", { "fillflash", "16m", "--all" }, ParseResult::Error);
}


void CheckSourceCommand() {
	Options flash;
	std::string error;
	Expect(ParseWords({ "source", "flash" }, flash, error) == ParseResult::Ok, "source flash parses");
	Expect(flash.command == Command::SelectSource, "source selects the source command");
	Expect(flash.source.value_or(BenchProtocol::Source::Ram) == BenchProtocol::Source::Flash, "source flash selects flash");
	Expect(SourceValue(flash.source.value_or(BenchProtocol::Source::Ram)) == 1, "source flash sends wValue 1");

	Options ram;
	Expect(ParseWords({ "source", "ram" }, ram, error) == ParseResult::Ok, "source ram parses");
	Expect(ram.source.value_or(BenchProtocol::Source::Flash) == BenchProtocol::Source::Ram, "source ram selects ram");
	Expect(SourceValue(ram.source.value_or(BenchProtocol::Source::Flash)) == 0, "source ram sends wValue 0");

	CheckParse("source needs a name", { "source" }, ParseResult::Error);
	CheckParse("source refuses an unknown name", { "source", "nope" }, ParseResult::Error);
	CheckParse("source names are lower case", { "source", "RAM" }, ParseResult::Error);
	CheckParse("source takes one name", { "source", "ram", "flash" }, ParseResult::Error);
	CheckParse("source refuses --all", { "source", "flash", "--all" }, ParseResult::Error);
	CheckParse("source refuses --source", { "source", "flash", "--source", "ram" }, ParseResult::Error);
}


void CheckSourceOption() {
	Options given;
	std::string error;
	Expect(ParseWords({ "in", "64k", "--source", "flash" }, given, error) == ParseResult::Ok, "in --source flash parses");
	Expect(given.command == Command::In, "in with --source keeps the in command");
	Expect(given.source.value_or(BenchProtocol::Source::Ram) == BenchProtocol::Source::Flash, "--source flash selects flash");

	Options joined;
	Expect(ParseWords({ "in", "64k", "--source=ram" }, joined, error) == ParseResult::Ok, "in --source=ram parses");
	Expect(joined.source.value_or(BenchProtocol::Source::Flash) == BenchProtocol::Source::Ram, "--source=ram selects ram");

	Options omitted;
	Expect(ParseWords({ "in", "64k" }, omitted, error) == ParseResult::Ok, "in without --source parses");
	Expect(!omitted.source.has_value(), "without --source no source is selected");

	Options withAll;
	Expect(ParseWords({ "in", "64k", "--all", "--source", "flash" }, withAll, error) == ParseResult::Ok, "in --all --source flash parses");
	Expect(withAll.allDevices, "in --all --source keeps --all");

	CheckParse("--source needs a name", { "in", "64k", "--source" }, ParseResult::Error);
	CheckParse("--source refuses an unknown name", { "in", "64k", "--source", "bogus" }, ParseResult::Error);
	CheckParse("--source works with in only: info", { "info", "--source", "flash" }, ParseResult::Error);
	CheckParse("--source works with in only: fillflash", { "fillflash", "16m", "--source", "flash" }, ParseResult::Error);
	CheckParse("--source works with in only: source", { "source", "flash", "--source", "ram" }, ParseResult::Error);
}


void CheckRequestValues() {
	Expect(SourceValue(BenchProtocol::Source::Ram) == 0, "the ram source is wValue 0");
	Expect(SourceValue(BenchProtocol::Source::Flash) == 1, "the flash source is wValue 1");
	Expect(FlashBlocksValue(4096U) == 1, "one 4 KB block is wValue 1");
	Expect(FlashBlocksValue(20480U) == 5, "five blocks are wValue 5");
	Expect(FlashBlocksValue(16777216U) == 4096, "the whole flash is wValue 4096");
}


void CheckExistingRulesStill() {
	CheckParse("in needs a byte count", { "in" }, ParseResult::Error);
	CheckParse("in byte count must be whole packets", { "in", "100" }, ParseResult::Error);
	CheckParse("unknown option is refused", { "in", "64k", "--nope" }, ParseResult::Error);
	CheckParse("help is recognised", { "--help" }, ParseResult::Help);
}


}


int main() {
	CheckList();
	CheckSerial();
	CheckAll();
	CheckExistingRulesStill();
	CheckFillFlash();
	CheckSourceCommand();
	CheckSourceOption();
	CheckRequestValues();

	std::printf("usbbench options test: %d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
