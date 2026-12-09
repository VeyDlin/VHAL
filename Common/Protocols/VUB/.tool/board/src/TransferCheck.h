#pragma once
#include "Pacing.h"
#include <Protocols/VUB/.tool/common/ActuatorCommands.h>
#include <Protocols/VUB/.tool/common/TransferPattern.h>
#include <Protocols/VUB/PC/FileSink.h>
#include <Protocols/VUB/PC/FileSource.h>
#include <Protocols/VUB/Requests.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <system_error>
#include <thread>


// The transfer run of vubcheck: --download N downloads N bytes of the device's pattern into a file on the PC and checks every byte, and
// --upload N sends N bytes of the pattern to the device, which checks them. Both run over the requests layer of the stack, as the requests
// check does, and print one summary line. The download's file is removed when the run ends.
namespace VubBoard {
	// What the run moves: nothing (the requests check), a download, or an upload.
	enum class TransferMode : uint8 {
		none,
		download,
		upload
	};


	// The largest transfer of vubcheck: 16 MiB.
	constexpr std::uint64_t MaxTransferBytes = 16u * 1024u * 1024u;


	namespace TransferCheck {
		using Status = Actuator::ActuatorStatus;


		// The final of the transfer, as the requester got it: how many finals came, the result of the last one, and its status.
		inline std::size_t finals = 0;
		inline ResultStatus finalResult = ResultStatus::notAvailable;
		inline Status finalStatus = Status::applied;


		inline void OnTransferFinal(const VUB::Final<Status, VUB::NoBody>& reply) {
			finals++;
			finalResult = reply.result;
			finalStatus = reply.status;
		}


		// Sends the download with the sink, and retries it while the layer is busy, until the deadline. The stack is processed between the
		// tries, and the link waits between them, so the layer can free the slot or the transfer that made it busy.
		template<typename HandleType, typename StackType, typename LinkType>
		ResultStatus SendDownload(HandleType& handle, StackType& stack, LinkType& link, VUB::ISink& sink, uint32 bytes, std::chrono::steady_clock::time_point deadline) {
			while (true) {
				Result<VUB::RequestId> sent = handle.template Send<Actuator::ActuatorCommand::download, &OnTransferFinal>(Actuator::SizeBody{bytes}, sink);
				if (sent.IsOk()) {
					return ResultStatus::ok;
				}

				if (sent.Error() != ResultStatus::busy || std::chrono::steady_clock::now() >= deadline) {
					return sent.Error();
				}

				stack.Process();
				WaitRound(link);
			}
		}


		// Sends the upload with the source, and retries it while the layer is busy, until the deadline. The stack is processed between the tries,
		// and the link waits between them.
		template<typename HandleType, typename StackType, typename LinkType>
		ResultStatus SendUpload(HandleType& handle, StackType& stack, LinkType& link, VUB::ISource& source, uint32 bytes, std::chrono::steady_clock::time_point deadline) {
			while (true) {
				Result<VUB::RequestId> sent = handle.template Send<Actuator::ActuatorCommand::upload, &OnTransferFinal>(Actuator::SizeBody{bytes}, source);
				if (sent.IsOk()) {
					return ResultStatus::ok;
				}

				if (sent.Error() != ResultStatus::busy || std::chrono::steady_clock::now() >= deadline) {
					return sent.Error();
				}

				stack.Process();
				WaitRound(link);
			}
		}


		// The number of bytes of the file that differ from the pattern, for the bytes the transfer declared. The file is read in chunks, so no
		// buffer of its size is needed. A file that is short or cannot be read counts the missing bytes as different.
		inline std::uint64_t PatternMismatches(const std::filesystem::path& path, std::uint64_t bytes) {
			std::ifstream in(path, std::ios::in | std::ios::binary);
			if (!in.is_open()) {
				return bytes;
			}

			std::array<uint8, 4096> chunk{};
			std::uint64_t mismatches = 0;
			std::uint64_t offset = 0;
			while (offset < bytes) {
				const std::uint64_t left = bytes - offset;
				const std::size_t length = left < chunk.size() ? static_cast<std::size_t>(left) : chunk.size();
				in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(length));
				if (in.gcount() != static_cast<std::streamsize>(length)) {
					return mismatches + (bytes - offset);
				}

				for (std::size_t index = 0; index < length; index++) {
					if (chunk[index] != Actuator::PatternByte(static_cast<uint32>(offset + index))) {
						mismatches++;
					}
				}

				offset += length;
			}

			return mismatches;
		}
	}


	// Runs the transfer of the mode, with bytes bytes, over the stack, and prints the summary line. The line's result is PASS when the transfer
	// ends with done and, for a download, the file holds the pattern. Returns the exit code.
	template<typename StackType, typename LinkType>
	int RunTransfer(StackType& stack, LinkType& link, const char* linkName, TransferMode mode, std::uint64_t bytes, std::size_t loss, std::size_t timeoutSeconds) {
		using namespace TransferCheck;
		link.SetDropEvery(loss);
		finals = 0;
		finalResult = ResultStatus::notAvailable;
		finalStatus = Status::applied;
		const bool download = mode == TransferMode::download;
		const uint32 size = static_cast<uint32>(bytes);
		const std::filesystem::path path = std::filesystem::temp_directory_path() / "vubcheck-download.bin";
		const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
		const std::chrono::steady_clock::time_point deadline = start + std::chrono::seconds(timeoutSeconds);
		auto handle = stack.Requests();

		// The sink of a download is a file, which is checked after the run. An upload's source is the pattern itself.
		VUB::PC::FileSink sink(path);
		Actuator::PatternSource source(size);
		if (download && sink.Open() != ResultStatus::ok) {
			std::fprintf(stderr, "vubcheck: cannot open %s for the download\n", path.string().c_str());
			return 2;
		}

		ResultStatus sendError = download ? SendDownload(handle, stack, link, sink, size, deadline) : SendUpload(handle, stack, link, source, size, deadline);
		// The run ends with the final of the request. A download's sink finishes with the transfer, so it is awaited only when the final says
		// the transfer ran to its end: a request that the device refused gets a final, and no Finish.
		if (sendError == ResultStatus::ok) {
			while (std::chrono::steady_clock::now() < deadline) {
				const bool finishedOk = finals > 0 && (!download || sink.Finished() || finalStatus != Status::done || finalResult != ResultStatus::ok);
				if (finishedOk) {
					break;
				}

				stack.Process();
				WaitRound(link);
			}
		}

		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		const double rate = seconds > 0.0 ? static_cast<double>(bytes) / seconds : 0.0;
		std::uint64_t mismatches = 0;
		bool sinkOk = true;
		if (download) {
			sinkOk = sink.Finished() && sink.FinalResult() == ResultStatus::ok && sink.FinalSize() == size;
			mismatches = PatternMismatches(path, bytes);
			std::error_code error;
			std::filesystem::remove(path, error);
		}

		if (sendError != ResultStatus::ok) {
			std::fprintf(stderr, "vubcheck: the requests layer refused the transfer with status %d\n", static_cast<int>(sendError));
		}

		bool pass = sendError == ResultStatus::ok && finals == 1 && finalResult == ResultStatus::ok && finalStatus == Status::done && sinkOk &&
			mismatches == 0;
		std::printf(
			"vubcheck link=%s transfer=%s bytes=%llu seconds=%.2f rate=%.0f B/s finals=%zu final=%d status=%d mismatched=%llu dropped=%zu result=%s\n",
			linkName, download ? "download" : "upload", static_cast<unsigned long long>(bytes), seconds, rate, finals,
			static_cast<int>(finalResult), static_cast<int>(finalStatus), static_cast<unsigned long long>(mismatches), link.Dropped(),
			pass ? "PASS" : "FAIL");
		return pass ? 0 : 1;
	}
}
