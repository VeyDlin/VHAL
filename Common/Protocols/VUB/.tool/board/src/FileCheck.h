#pragma once
#include "Listing.h"
#include "Pacing.h"
#include "TransferCheck.h"
#include <Protocols/VUB/.tool/common/ActuatorCommands.h>
#include <Protocols/VUB/Files/FileCommands.h>
#include <Protocols/VUB/PC/FileSink.h>
#include <Protocols/VUB/PC/FileSource.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <system_error>
#include <vector>


// The file runs of vubcheck, over the bulk chain's requests layer: --list PATH lists a directory of the P4 demo's volume and prints its entries,
// --get PATH --out FILE gets a file of the volume into FILE (resumed from the bytes FILE already has), and --upload-file FILE sends the bytes of a
// local file to the device. Each run prints one summary line.
namespace VubBoard {
	// The file operation of a run: none, a listing of a directory, a get of a file, or an upload of a local file.
	enum class FileMode : uint8 {
		none,
		list,
		get,
		uploadFile
	};


	namespace FileCheck {
		// The final of a list or a get, as the requester got it: how many finals came, the result of the last one, and its status.
		inline std::size_t fileFinals = 0;
		inline ResultStatus fileResult = ResultStatus::notAvailable;
		inline VUB::FileStatus fileStatus = VUB::FileStatus::ioError;


		inline void OnFileFinal(const VUB::Final<VUB::FileStatus, VUB::NoBody>& reply) {
			fileFinals++;
			fileResult = reply.result;
			fileStatus = reply.status;
		}


		inline void ResetFileFinal() {
			fileFinals = 0;
			fileResult = ResultStatus::notAvailable;
			fileStatus = VUB::FileStatus::ioError;
		}


		// The largest listing a run keeps: the largest transfer of vubcheck.
		constexpr std::size_t MaxListingBytes = static_cast<std::size_t>(MaxTransferBytes);


		// A sink that keeps the bytes of a listing in memory. The parts may arrive in any order, so Write grows the buffer to the end of each part.
		class ListingSink : public VUB::ISink {
		public:
			std::vector<uint8> bytes;


		private:
			bool finished = false;
			ResultStatus finishedResult = ResultStatus::notAvailable;
			uint32 finishedSize = 0;


		public:
			ResultStatus Write(uint32 offset, std::span<const uint8> data) override {
				const std::size_t end = static_cast<std::size_t>(offset) + data.size();
				if (end > MaxListingBytes) {
					return ResultStatus::outOfRange;
				}

				if (end > bytes.size()) {
					bytes.resize(end);
				}

				for (std::size_t index = 0; index < data.size(); index++) {
					bytes[static_cast<std::size_t>(offset) + index] = data[index];
				}

				return ResultStatus::ok;
			}


			void Finish(ResultStatus result, uint32 size, Result<uint32>) override {
				finished = true;
				finishedResult = result;
				finishedSize = size;
			}


			bool Finished() const {
				return finished;
			}


			ResultStatus FinalResult() const {
				return finishedResult;
			}


			uint32 FinalSize() const {
				return finishedSize;
			}
		};


		// The parent of a path: "/" for an entry of the root, and the path without its last component otherwise.
		inline std::string ParentPath(std::string_view path) {
			const std::size_t slash = path.find_last_of('/');
			if (slash == std::string_view::npos || slash == 0) {
				return "/";
			}

			return std::string(path.substr(0, slash));
		}


		// The last component of a path: GAMMA.BIN for /SUB/GAMMA.BIN.
		inline std::string_view LastComponent(std::string_view path) {
			const std::size_t slash = path.find_last_of('/');
			if (slash == std::string_view::npos) {
				return path;
			}

			return path.substr(slash + 1);
		}


		// The size of the file at path, or 0 when there is no such file.
		inline std::uint64_t ExistingBytes(const std::filesystem::path& path) {
			std::error_code error;
			if (!std::filesystem::is_regular_file(path, error)) {
				return 0;
			}

			const std::uintmax_t size = std::filesystem::file_size(path, error);
			if (error) {
				return 0;
			}

			return static_cast<std::uint64_t>(size);
		}


		// Calls send until the layer takes the request, or the deadline passes. The stack is processed between the tries, and the link waits
		// between them, so the layer can free the slot that made it busy.
		template<typename SendType, typename StackType, typename LinkType>
		ResultStatus SendUntilAccepted(SendType send, StackType& stack, LinkType& link, std::chrono::steady_clock::time_point deadline) {
			while (true) {
				Result<VUB::RequestId> sent = send();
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


		// Runs the stack until done() holds, or the deadline passes.
		template<typename StackType, typename LinkType, typename DoneType>
		void AwaitUntil(StackType& stack, LinkType& link, DoneType done, std::chrono::steady_clock::time_point deadline) {
			while (std::chrono::steady_clock::now() < deadline && !done()) {
				stack.Process();
				WaitRound(link);
			}
		}


		// Lists the directory of the body into listing, and waits for its final. Returns the status of the send.
		template<typename HandleType, typename StackType, typename LinkType>
		ResultStatus ListInto(HandleType& handle, StackType& stack, LinkType& link, const VUB::FilePathBody& body, ListingSink& listing, std::chrono::steady_clock::time_point deadline) {
			ResetFileFinal();
			ResultStatus sendError = SendUntilAccepted([&]() {
				return handle.template Send<Actuator::ActuatorCommand::list, &OnFileFinal>(body, listing);
			}, stack, link, deadline);
			if (sendError == ResultStatus::ok) {
				AwaitUntil(stack, link, [&]() {
					return fileFinals > 0 && (listing.Finished() || fileStatus != VUB::FileStatus::done || fileResult != ResultStatus::ok);
				}, deadline);
			}

			return sendError;
		}


		// True when a listing ended with done: the send was taken, the final came once with ok and done, and the sink finished with ok.
		inline bool ListingIsDone(ResultStatus sendError, const ListingSink& listing) {
			return sendError == ResultStatus::ok && fileFinals == 1 && fileResult == ResultStatus::ok && fileStatus == VUB::FileStatus::done &&
				listing.Finished() && listing.FinalResult() == ResultStatus::ok;
		}


		// Lists the directory at path, prints one line per entry and the summary line. Returns the exit code.
		template<typename StackType, typename LinkType>
		int RunList(StackType& stack, LinkType& link, const char* linkName, const std::string& path, std::size_t loss, std::size_t timeoutSeconds) {
			link.SetDropEvery(loss);
			const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
			const std::chrono::steady_clock::time_point deadline = start + std::chrono::seconds(timeoutSeconds);
			VUB::FilePathBody body{};
			if (!VUB::SetFilePath(body, path)) {
				std::fprintf(stderr, "vubcheck: the path is longer than %zu bytes\n", VUB::FilePathBytes);
				return 2;
			}

			auto handle = stack.Requests();
			ListingSink listing;
			const ResultStatus sendError = ListInto(handle, stack, link, body, listing, deadline);
			const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			const std::size_t listed = listing.bytes.size() < listing.FinalSize() ? listing.bytes.size() : listing.FinalSize();
			std::vector<ListingEntry> entries;
			const bool decoded = DecodeListing(std::span<const uint8>(listing.bytes.data(), listed), entries) && listed == listing.FinalSize();
			for (const ListingEntry& entry : entries) {
				std::printf("%s\n", FormatListingLine(entry).c_str());
			}

			const double rate = seconds > 0.0 ? static_cast<double>(listed) / seconds : 0.0;
			const bool pass = ListingIsDone(sendError, listing) && decoded;
			if (sendError != ResultStatus::ok) {
				std::fprintf(stderr, "vubcheck: the requests layer refused the list with status %d\n", static_cast<int>(sendError));
			}

			std::printf("vubcheck link=%s transfer=list path=%s entries=%zu bytes=%u seconds=%.2f rate=%.0f B/s final=%d status=%d result=%s\n",
				linkName, path.c_str(), entries.size(), static_cast<unsigned>(listing.FinalSize()), seconds, rate, static_cast<int>(fileResult),
				static_cast<int>(fileStatus), pass ? "PASS" : "FAIL");
			return pass ? 0 : 1;
		}


		// Gets the file at path into outPath. When outPath already holds the start of the file, the get resumes from its size: the file's size and
		// tag come from a listing of the parent directory, because the get's reply has neither. A file that the listing does not show, or whose
		// size is not larger than outPath's, is got from the start. Returns the exit code.
		template<typename StackType, typename LinkType>
		int RunGet(StackType& stack, LinkType& link, const char* linkName, const std::string& path, const std::string& outPath, std::size_t loss, std::size_t timeoutSeconds) {
			link.SetDropEvery(loss);
			const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
			const std::chrono::steady_clock::time_point deadline = start + std::chrono::seconds(timeoutSeconds);
			VUB::FilePathBody body{};
			if (!VUB::SetFilePath(body, path)) {
				std::fprintf(stderr, "vubcheck: the path is longer than %zu bytes\n", VUB::FilePathBytes);
				return 2;
			}

			auto handle = stack.Requests();
			const std::filesystem::path out(outPath);
			const std::uint64_t existing = ExistingBytes(out);
			bool resuming = false;
			VUB::ResumeAt resume{};
			if (existing > 0) {
				VUB::FilePathBody parent{};
				if (!VUB::SetFilePath(parent, ParentPath(path))) {
					std::fprintf(stderr, "vubcheck: the path is longer than %zu bytes\n", VUB::FilePathBytes);
					return 2;
				}

				ListingSink listing;
				const ResultStatus listError = ListInto(handle, stack, link, parent, listing, deadline);
				const std::size_t listed = listing.bytes.size() < listing.FinalSize() ? listing.bytes.size() : listing.FinalSize();
				std::vector<ListingEntry> entries;
				if (!ListingIsDone(listError, listing) || !DecodeListing(std::span<const uint8>(listing.bytes.data(), listed), entries)) {
					const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
					std::fprintf(stderr, "vubcheck: cannot list the parent of %s for the resume\n", path.c_str());
					std::printf("vubcheck link=%s transfer=get path=%s bytes=0 resumed=0 seconds=%.2f rate=0 B/s final=%d status=%d result=FAIL\n",
						linkName, path.c_str(), seconds, static_cast<int>(fileResult), static_cast<int>(fileStatus));
					return 1;
				}

				const ListingEntry* entry = FindListingEntry(entries, LastComponent(path));
				if (entry != nullptr && !entry->directory && existing < entry->size) {
					resume.size = entry->size;
					resume.dataTag = ListingTag(*entry);
					resume.base = static_cast<uint32>(existing);
					resuming = true;
				}
			}

			VUB::PC::FileSink sink(out);
			if (sink.Open() != ResultStatus::ok) {
				std::fprintf(stderr, "vubcheck: cannot open %s for the get\n", outPath.c_str());
				return 2;
			}

			ResetFileFinal();
			const ResultStatus sendError = SendUntilAccepted([&]() {
				return resuming
					? handle.template Send<Actuator::ActuatorCommand::get, &OnFileFinal>(body, sink, resume)
					: handle.template Send<Actuator::ActuatorCommand::get, &OnFileFinal>(body, sink);
			}, stack, link, deadline);
			if (sendError == ResultStatus::ok) {
				AwaitUntil(stack, link, [&]() {
					return fileFinals > 0 && (sink.Finished() || fileStatus != VUB::FileStatus::done || fileResult != ResultStatus::ok);
				}, deadline);
			}

			const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			const std::uint64_t bytes = sink.Finished() ? static_cast<std::uint64_t>(sink.FinalSize()) : 0;
			const std::uint64_t resumed = resuming ? existing : 0;
			const std::uint64_t moved = bytes > resumed ? bytes - resumed : 0;
			const double rate = seconds > 0.0 ? static_cast<double>(moved) / seconds : 0.0;
			const bool pass = sendError == ResultStatus::ok && fileFinals == 1 && fileResult == ResultStatus::ok && fileStatus == VUB::FileStatus::done &&
				sink.Finished() && sink.FinalResult() == ResultStatus::ok;
			if (sendError != ResultStatus::ok) {
				std::fprintf(stderr, "vubcheck: the requests layer refused the get with status %d\n", static_cast<int>(sendError));
			}

			std::printf("vubcheck link=%s transfer=get path=%s bytes=%llu resumed=%llu seconds=%.2f rate=%.0f B/s final=%d status=%d result=%s\n",
				linkName, path.c_str(), static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(resumed), seconds, rate,
				static_cast<int>(fileResult), static_cast<int>(fileStatus), pass ? "PASS" : "FAIL");
			return pass ? 0 : 1;
		}


		// Uploads the bytes of the local file at sourcePath to the device, through the same upload request as --upload. Returns the exit code.
		template<typename StackType, typename LinkType>
		int RunFileUpload(StackType& stack, LinkType& link, const char* linkName, const std::string& sourcePath, std::size_t loss, std::size_t timeoutSeconds) {
			link.SetDropEvery(loss);
			VUB::PC::FileSource source{std::filesystem::path(sourcePath)};
			if (source.Open() != ResultStatus::ok) {
				std::fprintf(stderr, "vubcheck: cannot open %s for the upload\n", sourcePath.c_str());
				return 2;
			}

			const uint32 size = source.Size();
			if (size == 0 || static_cast<std::uint64_t>(size) > MaxTransferBytes) {
				std::fprintf(stderr, "vubcheck: %s must hold from 1 to %llu bytes\n", sourcePath.c_str(),
					static_cast<unsigned long long>(MaxTransferBytes));
				return 2;
			}

			const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
			const std::chrono::steady_clock::time_point deadline = start + std::chrono::seconds(timeoutSeconds);
			TransferCheck::finals = 0;
			TransferCheck::finalResult = ResultStatus::notAvailable;
			TransferCheck::finalStatus = TransferCheck::Status::applied;
			auto handle = stack.Requests();
			const ResultStatus sendError = TransferCheck::SendUpload(handle, stack, link, source, size, deadline);
			if (sendError == ResultStatus::ok) {
				AwaitUntil(stack, link, [&]() {
					return TransferCheck::finals > 0;
				}, deadline);
			}

			const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			const double rate = seconds > 0.0 ? static_cast<double>(size) / seconds : 0.0;
			if (sendError != ResultStatus::ok) {
				std::fprintf(stderr, "vubcheck: the requests layer refused the upload with status %d\n", static_cast<int>(sendError));
			}

			const bool pass = sendError == ResultStatus::ok && TransferCheck::finals == 1 && TransferCheck::finalResult == ResultStatus::ok &&
				TransferCheck::finalStatus == TransferCheck::Status::done;
			std::printf("vubcheck link=%s transfer=upload-file path=%s bytes=%llu seconds=%.2f rate=%.0f B/s final=%d status=%d dropped=%zu result=%s\n",
				linkName, sourcePath.c_str(), static_cast<unsigned long long>(size), seconds, rate, static_cast<int>(TransferCheck::finalResult),
				static_cast<int>(TransferCheck::finalStatus), static_cast<std::size_t>(link.Dropped()), pass ? "PASS" : "FAIL");
			return pass ? 0 : 1;
		}
	}
}
