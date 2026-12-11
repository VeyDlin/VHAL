#include "Harness.h"
#include "../vectors/GoldenScript.h"
#include <TestRunner.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>


// The committed vector file is the C++ stack's output for the fixed script. This test runs the script once and compares the text with
// the file, so the vectors cannot drift from the stack. The file is .tool/test/vectors/bootloader.json, found from this source file's
// folder. The script runs once per process: the simulator's core takes one loader.
namespace {


std::filesystem::path VectorFilePath() {
	return std::filesystem::path(__FILE__).parent_path() / ".." / ".." / ".tool" / "test" / "vectors" / "bootloader.json";
}


// The committed file is compared with its line ends as LF: a checkout with core.autocrlf writes CRLF, and the stack writes LF.
std::string ReadWholeFile(const std::filesystem::path& path) {
	std::ifstream file(path, std::ios::binary);
	std::ostringstream text;
	text << file.rdbuf();
	std::string content = text.str();
	std::string lf;
	lf.reserve(content.size());
	for (char character : content) {
		if (character != '\r') {
			lf.push_back(character);
		}
	}
	return lf;
}


}


TEST_CASE(GoldenVectorsAreReproduced) {
	Harness::ResetSystem();
	std::string committed = ReadWholeFile(VectorFilePath());
	CHECK(!committed.empty());

	std::string produced = GoldenVectors::GoldenVectorsJson();

	CHECK(produced.find("\"scriptCompleted\": true") != std::string::npos);
	CHECK(produced.find("\"crc\": \"mismatch\"") == std::string::npos);
	CHECK(produced.find("\"error\"") == std::string::npos);
	CHECK(GoldenVectors::records.size() >= 20);
	CHECK(produced.find("\"kind\": \"INTERIM\"") != std::string::npos);
	CHECK(produced == committed);
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("GoldenVectors");
}
