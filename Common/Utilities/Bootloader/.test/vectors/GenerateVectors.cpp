#include "GoldenScript.h"
#include <cstdio>
#include <string>


// Writes the golden vector file of the bootloader's VUB chain. The argument is the output path; the tool's build script passes
// .tool/test/vectors/bootloader.json.
int main(int argc, char** argv) {
	if (argc != 2) {
		std::fprintf(stderr, "usage: vboot-vectors <output.json>\n");
		return 2;
	}

	std::string json = GoldenVectors::GoldenVectorsJson();
	std::FILE* file = std::fopen(argv[1], "wb");

	if (file == nullptr) {
		std::fprintf(stderr, "vboot-vectors: cannot write %s\n", argv[1]);
		return 1;
	}

	std::size_t written = std::fwrite(json.data(), 1, json.size(), file);
	std::fclose(file);

	if (written != json.size()) {
		std::fprintf(stderr, "vboot-vectors: short write to %s\n", argv[1]);
		return 1;
	}

	std::printf("wrote %zu records to %s\n", GoldenVectors::records.size(), argv[1]);
	return 0;
}
