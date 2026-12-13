#include "Download.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "BulkLane.h"
#include "Console.h"
#include "Device.h"
#include "ExitCodes.h"
#include "DownloadProtocol.h"
#include "Resume.h"
#include "StoreImage.h"
#include "Progress.h"
#include "SensorRecord.h"
#include "StreamSync.h"
#include "UsbBackend.h"


namespace RingStoreTool {


namespace {


using Clock = std::chrono::steady_clock;


// Bulk IN transfers of this size, with this many in flight at once. The lane hands them to the consumer in the order they were sent.
constexpr std::size_t TransferBytes = 16384U;
constexpr std::size_t SlotCount = 8U;
// How long a StartSectors may take to find its sectors on the device, and how often GetInfo is asked meanwhile.
constexpr std::uint32_t PreparingTimeoutMs = 10000U;
constexpr std::uint32_t PreparingPollMs = 5U;


struct FileCloser {
	void operator()(std::FILE* file) const {
		if (file != nullptr) {
			std::fclose(file);
		}
	}
};


using ScopedFile = std::unique_ptr<std::FILE, FileCloser>;


// The stream bytes received so far. The consumer runs on the transfer thread and is the only writer of the image; the progress loop reads
// received and records, and the image is read only after the transfer thread has been joined. The synchronizer finds the stream header in the
// bytes and passes the region bytes on to the image. Every whole sector of the image is counted into records as it arrives.
struct Receive {
	StreamSynchronizer& synchronizer;
	std::uint32_t eraseUnitBytes = 0;
	std::vector<std::uint8_t> image;
	std::size_t countedSectors = 0;
	std::atomic<std::uint64_t> received {0};
	std::atomic<std::uint64_t> records {0};
};


// The transfer thread: RunBulk returns only after every transfer it started has finished.
struct Transfer {
	IUsbBackend* backend = nullptr;
	BulkLane* lane = nullptr;
	std::string error;
	bool ok = false;
	std::atomic<bool> finished {false};
};


std::uint64_t ToMicroseconds(Clock::duration elapsed) {
	return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
}


// The consumer of the IN lane: the synchronizer takes the bytes, and the region bytes after the stream header reach the image. A failed
// synchronizer is reported after the lane has finished, so the bytes that follow it are ignored here.
void ReceiveChunk(void* context, const std::uint8_t* data, std::size_t length) {
	Receive& receive = *static_cast<Receive*>(context);
	receive.synchronizer.Feed(std::span<const std::uint8_t>(data, length), receive.image);
	receive.received.store(static_cast<std::uint64_t>(receive.image.size()), std::memory_order_release);
	const std::size_t sectorBytes = receive.eraseUnitBytes;
	while (sectorBytes > 0 && (receive.countedSectors + 1U) * sectorBytes <= receive.image.size()) {
		std::span<const std::uint8_t> sector(receive.image.data() + receive.countedSectors * sectorBytes, sectorBytes);
		receive.records.fetch_add(CountSectorRecords(sector, receive.eraseUnitBytes), std::memory_order_acq_rel);
		receive.countedSectors++;
	}
}


void RunTransfer(Transfer& transfer) {
	transfer.ok = transfer.backend->RunBulk(transfer.lane, nullptr, transfer.error);
	transfer.finished.store(true, std::memory_order_release);
}


// A stream id for this run: any 32-bit value but zero, drawn at random, so a stream of an earlier run is told apart by its id.
std::uint32_t DrawStreamId() {
	std::random_device device;
	std::mt19937 generator(device());
	std::uniform_int_distribution<std::uint32_t> distribution(1U, 0xFFFFFFFFU);
	return distribution(generator);
}


// The download line with the records counted so far: the bar, MB, rate and ETA, then the records.
std::string FormatStreamLine(std::uint64_t doneBytes, std::uint64_t totalBytes, std::uint64_t elapsedUs, std::uint64_t records) {
	return FormatDownloadLine(doneBytes, totalBytes, elapsedUs) + "  " + std::to_string(records) + " records";
}


// The progress of a fill the device is still running, for the user who asked for a download meanwhile.
void PrintFillProgress(const DeviceInfo& info) {
	if (info.state == RingStoreDownloadProtocol::State::Formatting) {
		std::printf("%s\n", FormatEraseLine(info.eraseUnitsDone, info.eraseUnitsTotal, std::nullopt).c_str());
		return;
	}

	std::printf("%s\n", FormatFillLine(info.recordsWritten, info.recordsRequested, 0U).c_str());
}


// Reports a failed stream and stops the device, so it does not keep streaming into the next run. Returns the exit code of a device failure.
int StopAfterFailure(IUsbBackend& backend, const std::string& failure) {
	PrintError(failure);
	std::string abortError;
	if (!AbortDevice(backend, abortError)) {
		PrintError("abort failed too: " + abortError + "; run ringstore abort");
	}

	return ExitDevice;
}


// A Unix time in milliseconds as UTC text: "2025-12-13 00:00:00.000 UTC".
std::string FormatUtc(std::uint64_t unixMs) {
	const std::chrono::sys_time<std::chrono::milliseconds> point {std::chrono::milliseconds(static_cast<std::int64_t>(unixMs))};
	const std::chrono::sys_days day = std::chrono::floor<std::chrono::days>(point);
	const std::chrono::year_month_day date {day};
	const std::chrono::hh_mm_ss<std::chrono::milliseconds> timeOfDay {point - day};

	std::array<char, 64> text {};
	std::snprintf(
		text.data(),
		text.size(),
		"%04d-%02u-%02u %02lld:%02lld:%02lld.%03lld UTC",
		static_cast<int>(date.year()),
		static_cast<unsigned int>(date.month()),
		static_cast<unsigned int>(date.day()),
		static_cast<long long>(timeOfDay.hours().count()),
		static_cast<long long>(timeOfDay.minutes().count()),
		static_cast<long long>(timeOfDay.seconds().count()),
		static_cast<long long>(timeOfDay.subseconds().count()));
	return text.data();
}


void WriteCsvHeader(std::FILE* csv) {
	std::fprintf(csv, "%s\n", std::string(CsvHeaderLine).c_str());
}


void WriteCsvRow(std::FILE* csv, std::uint64_t position, const SensorRecord& record) {
	std::fprintf(
		csv,
		"%llu,%llu,%d,%d,%d,%d,%d,%d,%d,%d,%u,%d\n",
		static_cast<unsigned long long>(position),
		static_cast<unsigned long long>(record.unixMs),
		record.latitude,
		record.longitude,
		record.gyro[0],
		record.gyro[1],
		record.gyro[2],
		record.accel[0],
		record.accel[1],
		record.accel[2],
		static_cast<unsigned int>(record.heartRate),
		record.altitude);
}


// Reads a whole file. A missing file is not an error: exists is false and content is empty.
bool ReadWholeFile(const std::string& path, std::string& content, bool& exists, std::string& error) {
	std::error_code code;
	exists = std::filesystem::exists(path, code);
	content.clear();
	if (!exists) {
		return true;
	}

	ScopedFile file(std::fopen(path.c_str(), "rb"));
	if (!file) {
		error = "cannot read " + path;
		return false;
	}

	std::array<char, 65536> chunk {};
	std::size_t count = 0;
	while ((count = std::fread(chunk.data(), 1, chunk.size(), file.get())) > 0) {
		content.append(chunk.data(), count);
	}

	if (std::ferror(file.get()) != 0) {
		error = "cannot read " + path;
		return false;
	}

	return true;
}


// Runs the lane of a stream into receive, and redraws the progress until the transfer thread ends. The records of the progress are the good
// records of the whole sectors received. On a failure the device is stopped, and the exit code is returned in exitCode.
bool ReceiveStream(
	IUsbBackend& backend,
	BulkLane& lane,
	Receive& receive,
	std::uint64_t regionBytes,
	std::uint64_t& elapsedUs,
	int& exitCode)
{
	Transfer transfer;
	transfer.backend = &backend;
	transfer.lane = &lane;

	const Clock::time_point start = Clock::now();
	std::thread worker([&transfer]() {
		RunTransfer(transfer);
	});

	// The loop only reads the counters; the transfer thread owns the lane and the image until it is joined.
	while (!transfer.finished.load(std::memory_order_acquire)) {
		const std::uint64_t done = receive.received.load(std::memory_order_acquire);
		RedrawLine(FormatStreamLine(done, regionBytes, ToMicroseconds(Clock::now() - start), receive.records.load(std::memory_order_acquire)));
		std::this_thread::sleep_for(std::chrono::milliseconds(RedrawMs));
	}

	worker.join();
	elapsedUs = ToMicroseconds(Clock::now() - start);
	RedrawLine(FormatStreamLine(receive.received.load(), regionBytes, elapsedUs, receive.records.load()));
	EndLine();

	if (!transfer.ok) {
		exitCode = StopAfterFailure(backend, transfer.error);
		return false;
	}

	return true;
}


// The line after a download of the device's own totals: the bytes and the rate of the transfer.
void PrintReceived(std::uint64_t regionBytes, std::uint64_t elapsedUs) {
	std::printf(
		"received %s MB in %s, %s Mbit/s average\n",
		FormatMegabytes(regionBytes).c_str(),
		FormatSeconds(elapsedUs).c_str(),
		FormatMbitPerSecond(regionBytes, elapsedUs).c_str());
}


// Brings the device to idle before a download. A stream or an error of an earlier run is stopped and cleared; a fill is left to finish, and
// the download is refused. Returns ExitOk when the device is idle, or the exit code of the refusal.
int PrepareDevice(IUsbBackend& backend, const DeviceInfo& info) {
	std::string error;
	switch (info.state) {
		case RingStoreDownloadProtocol::State::Streaming:
			std::printf("the device was still streaming for an earlier run; stopped it\n");
			if (!AbortDevice(backend, error)) {
				PrintError(error);
				return ExitDevice;
			}

			return ExitOk;

		case RingStoreDownloadProtocol::State::Error:
			std::printf("the device was in an error state from an earlier run; cleared it\n");
			if (!AbortDevice(backend, error)) {
				PrintError(error);
				return ExitDevice;
			}

			return ExitOk;

		case RingStoreDownloadProtocol::State::Preparing:
			std::printf("the device was still finding the sectors of an earlier run; stopped it\n");
			if (!AbortDevice(backend, error)) {
				PrintError(error);
				return ExitDevice;
			}

			return ExitOk;

		case RingStoreDownloadProtocol::State::Filling:
		case RingStoreDownloadProtocol::State::Formatting:
			PrintFillProgress(info);
			PrintError("a fill is running: wait for it to finish, or run ringstore abort");
			return ExitDevice;

		case RingStoreDownloadProtocol::State::Idle:
			if (!backend.DrainBulkIn(error)) {
				PrintError(error);
				return ExitDevice;
			}

			return ExitOk;
	}

	return ExitOk;
}


// The raw dump: the whole region, or the first --mb, to --out, and the decoded records to --csv when it is given.
int RunDump(const CommandLine& line, const DeviceInfo& info, IUsbBackend& backend) {
	std::string error;
	const std::uint64_t length = line.megabytes != 0 ? line.megabytes * BytesPerMb : info.regionBytes;
	if (length > info.regionBytes) {
		PrintError("--mb " + std::to_string(line.megabytes) + " is more than the region of " + FormatMegabytes(info.regionBytes) + " MB");
		return ExitUsage;
	}

	// The files are opened before the device starts, so a path that cannot be written fails before any data moves.
	ScopedFile out(std::fopen(line.outPath.c_str(), "wb"));
	if (!out) {
		PrintError("cannot write " + line.outPath);
		return ExitData;
	}

	ScopedFile csv;
	if (!line.csvPath.empty()) {
		csv.reset(std::fopen(line.csvPath.c_str(), "wb"));
		if (!csv) {
			PrintError("cannot write " + line.csvPath);
			return ExitData;
		}

		WriteCsvHeader(csv.get());
	}

	const std::uint32_t streamId = DrawStreamId();
	std::array<std::uint8_t, RingStoreDownloadProtocol::ReadRequestBytes> request {};
	WriteLittleEndian32(0U, request, 0);
	WriteLittleEndian32(static_cast<std::uint32_t>(length), request, 4);
	WriteLittleEndian32(streamId, request, 8);
	if (!SendRequest(backend, RingStoreDownloadProtocol::Request::StartRead, request, error)) {
		PrintError(error);
		return ExitDevice;
	}

	// The stream is the header, then the region bytes: the lane carries both.
	const std::uint64_t laneBytes = static_cast<std::uint64_t>(RingStoreDownloadProtocol::StreamHeaderBytes) + length;
	StreamSynchronizer synchronizer(streamId, 0U, static_cast<std::uint32_t>(length));
	Receive receive {synchronizer, info.eraseUnitBytes, {}, 0U, {0U}, {0U}};
	receive.image.reserve(static_cast<std::size_t>(length));
	BulkLane lane(BulkDirection::In, laneBytes, TransferBytes, SlotCount);
	lane.SetConsumer(&ReceiveChunk, &receive);

	std::uint64_t elapsedUs = 0;
	int exitCode = ExitOk;
	if (!ReceiveStream(backend, lane, receive, length, elapsedUs, exitCode)) {
		return exitCode;
	}

	if (synchronizer.Failed()) {
		return StopAfterFailure(backend, synchronizer.GetError());
	}

	if (lane.GetVerifiedBytes() != laneBytes || receive.image.size() != length) {
		PrintError(
			"the device sent " + std::to_string(lane.GetVerifiedBytes()) + " bytes, expected " + std::to_string(laneBytes));
		return ExitDevice;
	}

	if (std::fwrite(receive.image.data(), 1, receive.image.size(), out.get()) != receive.image.size() || std::fflush(out.get()) != 0) {
		PrintError("cannot write " + line.outPath);
		return ExitData;
	}

	PrintReceived(length, elapsedUs);

	const std::uint32_t slotsPerSector = SlotsPerSector(info.eraseUnitBytes);
	const DecodeTotals totals = DecodeStoreImage(
		std::span<const std::uint8_t>(receive.image),
		info.eraseUnitBytes,
		[&csv, slotsPerSector](std::uint32_t sequence, std::uint32_t slot, const SensorRecord& record) {
			if (csv) {
				WriteCsvRow(csv.get(), SlotPosition(sequence, slot, slotsPerSector), record);
			}
		});

	if (csv && std::fflush(csv.get()) != 0) {
		PrintError("cannot write " + line.csvPath);
		return ExitData;
	}

	std::printf(
		"sectors valid %u, blank %u, damaged %u\n",
		static_cast<unsigned int>(totals.sectorsValid),
		static_cast<unsigned int>(totals.sectorsBlank),
		static_cast<unsigned int>(totals.sectorsDamaged));
	std::printf("good records %llu\n", static_cast<unsigned long long>(totals.records));
	std::printf("CRC failures %llu\n", static_cast<unsigned long long>(totals.crcFailures));
	if (totals.haveRecords) {
		std::printf("first position %llu\n", static_cast<unsigned long long>(totals.firstPosition));
		std::printf("last position %llu\n", static_cast<unsigned long long>(totals.lastPosition));
		std::printf("first record %llu ms, %s\n", static_cast<unsigned long long>(totals.firstRecordMs), FormatUtc(totals.firstRecordMs).c_str());
		std::printf("last record %llu ms, %s\n", static_cast<unsigned long long>(totals.lastRecordMs), FormatUtc(totals.lastRecordMs).c_str());
		for (const TimeStep& step : totals.timeSteps) {
			std::printf(
				"time moved back %llu ms at position %llu\n",
				static_cast<unsigned long long>(step.movedBackMs),
				static_cast<unsigned long long>(step.position));
		}
	} else {
		std::printf("first position none\nlast position none\n");
		std::printf("first record none\nlast record none\n");
	}

	if (totals.sectorsValid > 0) {
		std::printf(
			"first sequence %u, last sequence %u\n",
			static_cast<unsigned int>(totals.firstSequence),
			static_cast<unsigned int>(totals.lastSequence));
	} else {
		std::printf("first sequence none, last sequence none\n");
	}

	return ExitOk;
}


// The sectors from a position on: the start is the position, or after the last row of the CSV for --resume. The device sends the sectors
// that hold the start, and the records below the start are dropped; the CSV gets the rows from the start on, appended to the rows that are kept.
int RunSectorDownload(const CommandLine& line, const DeviceInfo& info, IUsbBackend& backend) {
	std::string error;
	if (info.slotsPerSector == 0U) {
		PrintError("the store is not mounted on the device: it has no positions to read");
		return ExitDevice;
	}

	if (info.slotsPerSector != SlotsPerSector(info.eraseUnitBytes)) {
		PrintError(
			"the device's sectors hold " + std::to_string(info.slotsPerSector) + " slots, ringstore reads " +
			std::to_string(SlotsPerSector(info.eraseUnitBytes)));
		return ExitData;
	}

	// The start: --from, or the position after the last complete row of the CSV. A torn last row is dropped from the file here, before the
	// device is asked, so the rows that follow it are the ones of this run.
	std::uint64_t from = line.fromPosition;
	std::size_t keepBytes = 0;
	if (line.resume) {
		std::string content;
		bool exists = false;
		if (!ReadWholeFile(line.csvPath, content, exists, error)) {
			PrintError(error);
			return ExitData;
		}

		ResumePoint point;
		if (!ReadResumePoint(content, point, error)) {
			PrintError(error + ": " + line.csvPath);
			return ExitData;
		}

		from = point.fromOldest ? info.oldestPosition : point.lastPosition + 1U;
		keepBytes = point.keepBytes;
		if (exists && keepBytes < content.size()) {
			std::error_code code;
			std::filesystem::resize_file(line.csvPath, keepBytes, code);
			if (code) {
				PrintError("cannot cut the torn last row of " + line.csvPath);
				return ExitData;
			}
		}
	}

	// The CSV is opened before the device starts, so a path that cannot be written fails before any data moves. A new file gets the header; a
	// resumed one keeps its rows and gets the new ones appended.
	ScopedFile csv(std::fopen(line.csvPath.c_str(), keepBytes == 0 ? "wb" : "ab"));
	if (!csv) {
		PrintError("cannot write " + line.csvPath);
		return ExitData;
	}

	if (keepBytes == 0) {
		WriteCsvHeader(csv.get());
	}

	const std::uint32_t streamId = DrawStreamId();
	std::array<std::uint8_t, RingStoreDownloadProtocol::SectorsRequestBytes> request {};
	WriteLittleEndian32(static_cast<std::uint32_t>(from & 0xFFFFFFFFU), request, 0);
	WriteLittleEndian32(static_cast<std::uint32_t>(from >> 32U), request, 4);
	WriteLittleEndian32(streamId, request, 8);
	if (!SendRequest(backend, RingStoreDownloadProtocol::Request::StartSectors, request, error)) {
		PrintError(error);
		return ExitDevice;
	}

	// The device finds its sectors in its main loop, then it starts the stream. The stream's length is in GetInfo, which the host reads to size
	// the lane.
	DeviceInfo progress;
	const Clock::time_point preparing = Clock::now();
	while (true) {
		if (!ReadInfo(backend, progress, error)) {
			PrintError(error);
			return ExitDevice;
		}

		if (progress.state != RingStoreDownloadProtocol::State::Preparing) {
			break;
		}

		if (ToMicroseconds(Clock::now() - preparing) > static_cast<std::uint64_t>(PreparingTimeoutMs) * 1000U) {
			return StopAfterFailure(backend, "the device did not find the sectors within " + std::to_string(PreparingTimeoutMs) + " ms");
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(PreparingPollMs));
	}

	if (progress.state == RingStoreDownloadProtocol::State::Error) {
		return StopAfterFailure(backend, "the device could not find the sectors: error status " + std::to_string(progress.errorStatus));
	}

	if (progress.state != RingStoreDownloadProtocol::State::Streaming) {
		PrintError(std::string("the device is ") + StateName(progress.state) + " after the request, not streaming; run ringstore abort");
		return ExitDevice;
	}

	const std::uint32_t sectorCount = progress.streamSectorCount;
	const std::uint64_t regionBytes = static_cast<std::uint64_t>(sectorCount) * info.eraseUnitBytes;
	const std::uint64_t laneBytes = static_cast<std::uint64_t>(RingStoreDownloadProtocol::SectorStreamHeaderBytes) + regionBytes;

	StreamSynchronizer synchronizer(streamId, 65536U);
	Receive receive {synchronizer, info.eraseUnitBytes, {}, 0U, {0U}, {0U}};
	receive.image.reserve(static_cast<std::size_t>(regionBytes));
	BulkLane lane(BulkDirection::In, laneBytes, TransferBytes, SlotCount);
	lane.SetConsumer(&ReceiveChunk, &receive);

	std::uint64_t elapsedUs = 0;
	int exitCode = ExitOk;
	if (!ReceiveStream(backend, lane, receive, regionBytes, elapsedUs, exitCode)) {
		return exitCode;
	}

	if (synchronizer.Failed()) {
		return StopAfterFailure(backend, synchronizer.GetError());
	}

	if (lane.GetVerifiedBytes() != laneBytes || receive.image.size() != regionBytes) {
		PrintError("the device sent " + std::to_string(lane.GetVerifiedBytes()) + " bytes, expected " + std::to_string(laneBytes));
		return ExitDevice;
	}

	using Header = RingStoreDownloadProtocol::SectorStreamHeaderLayout;
	const std::array<std::uint8_t, RingStoreDownloadProtocol::StreamHeaderBytes>& header = synchronizer.GetHeader();
	const std::uint32_t headerSectorCount = static_cast<std::uint32_t>(header[Header::sectorCount]) | (static_cast<std::uint32_t>(header[Header::sectorCount + 1]) << 8U);
	if (headerSectorCount != sectorCount) {
		PrintError("the device's stream header has " + std::to_string(headerSectorCount) + " sectors, GetInfo said " + std::to_string(sectorCount));
		return ExitData;
	}

	const std::uint32_t flags = static_cast<std::uint32_t>(header[Header::flags]) | (static_cast<std::uint32_t>(header[Header::flags + 1]) << 8U);
	const bool clamped = (flags & RingStoreDownloadProtocol::SectorFlagStartClamped) != 0U;
	const std::uint32_t slotsPerSector = info.slotsPerSector;

	// The sectors are in ring order, which is the order of their sequences: the decoder reads them as the image of the store's sectors.
	std::uint64_t written = 0;
	std::optional<std::uint64_t> firstWritten;
	std::uint64_t lastWritten = 0;
	const DecodeTotals totals = DecodeStoreImage(
		std::span<const std::uint8_t>(receive.image),
		info.eraseUnitBytes,
		[&](std::uint32_t sequence, std::uint32_t slot, const SensorRecord& record) {
			const std::uint64_t position = SlotPosition(sequence, slot, slotsPerSector);
			if (position < from) {
				return;
			}

			WriteCsvRow(csv.get(), position, record);
			written++;
			if (!firstWritten.has_value()) {
				firstWritten = position;
			}

			lastWritten = position;
		});

	if (std::fflush(csv.get()) != 0) {
		PrintError("cannot write " + line.csvPath);
		return ExitData;
	}

	if (clamped && info.oldestPosition > from) {
		std::printf("%s\n", OverwrittenText(from, info.oldestPosition).c_str());
	}

	if (sectorCount == 0) {
		std::printf("%s\n", NothingNewText(info.endPosition).c_str());
		return ExitOk;
	}

	PrintReceived(regionBytes, elapsedUs);
	std::printf("sectors %u, first sequence %u, last sequence %u\n", static_cast<unsigned int>(sectorCount),
		static_cast<unsigned int>(totals.firstSequence), static_cast<unsigned int>(totals.lastSequence));
	std::printf("good records %llu, CRC failures %llu\n", static_cast<unsigned long long>(totals.records), static_cast<unsigned long long>(totals.crcFailures));
	std::printf("records written %llu\n", static_cast<unsigned long long>(written));
	if (firstWritten.has_value()) {
		std::printf("first position %llu\n", static_cast<unsigned long long>(firstWritten.value()));
		std::printf("last position %llu\n", static_cast<unsigned long long>(lastWritten));
	}
	else {
		std::printf("first position none\nlast position none\n");
	}

	return ExitOk;
}


}


int RunDownload(const CommandLine& line) {
	std::string error;
	std::unique_ptr<IUsbBackend> backend = OpenStoreDevice(line.serial, error);
	if (!backend) {
		PrintError(error);
		return ExitDevice;
	}

	DeviceInfo info;
	if (!ReadInfo(*backend, info, error)) {
		PrintError(error);
		return ExitDevice;
	}

	if (!CheckLayout(info, error)) {
		PrintError(error);
		return ExitData;
	}

	// The device is brought to idle first. A stream or an error of an earlier run is stopped and cleared; a fill is left to finish.
	const int prepared = PrepareDevice(*backend, info);
	if (prepared != ExitOk) {
		return prepared;
	}

	if (line.hasFrom || line.resume) {
		return RunSectorDownload(line, info, *backend);
	}

	return RunDump(line, info, *backend);
}


}
