#include "Download.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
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


struct FileCloser {
	void operator()(std::FILE* file) const {
		if (file != nullptr) {
			std::fclose(file);
		}
	}
};


using ScopedFile = std::unique_ptr<std::FILE, FileCloser>;


// The region bytes received so far. The consumer runs on the transfer thread and is the only writer of the image; the progress loop reads
// received, and the image is read only after the transfer thread has been joined. The synchronizer finds the stream header in the bytes and
// passes the region bytes on to the image.
struct Receive {
	StreamSynchronizer& synchronizer;
	std::vector<std::uint8_t> image;
	std::atomic<std::uint64_t> received {0};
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
	std::fprintf(csv, "unixMs,latitude,longitude,gyro_x,gyro_y,gyro_z,accel_x,accel_y,accel_z,heartRate,altitude\n");
}


void WriteCsvRow(std::FILE* csv, const SensorRecord& record) {
	std::fprintf(
		csv,
		"%llu,%d,%d,%d,%d,%d,%d,%d,%d,%u,%d\n",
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
	switch (info.state) {
		case RingStoreDownloadProtocol::State::Streaming:
			std::printf("the device was still streaming for an earlier run; stopped it\n");
			if (!AbortDevice(*backend, error)) {
				PrintError(error);
				return ExitDevice;
			}

			break;

		case RingStoreDownloadProtocol::State::Error:
			std::printf("the device was in an error state from an earlier run; cleared it\n");
			if (!AbortDevice(*backend, error)) {
				PrintError(error);
				return ExitDevice;
			}

			break;

		case RingStoreDownloadProtocol::State::Filling:
		case RingStoreDownloadProtocol::State::Formatting:
			PrintFillProgress(info);
			PrintError("a fill is running: wait for it to finish, or run ringstore abort");
			return ExitDevice;

		case RingStoreDownloadProtocol::State::Idle:
			if (!backend->DrainBulkIn(error)) {
				PrintError(error);
				return ExitDevice;
			}

			break;
	}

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
	if (!SendRequest(*backend, RingStoreDownloadProtocol::Request::StartRead, request, error)) {
		PrintError(error);
		return ExitDevice;
	}

	// The stream is the header, then the region bytes: the lane carries both.
	const std::uint64_t laneBytes = static_cast<std::uint64_t>(RingStoreDownloadProtocol::StreamHeaderBytes) + length;
	StreamSynchronizer synchronizer(streamId, 0U, static_cast<std::uint32_t>(length));
	Receive receive {synchronizer, {}, 0U};
	receive.image.reserve(static_cast<std::size_t>(length));
	BulkLane lane(BulkDirection::In, laneBytes, TransferBytes, SlotCount);
	lane.SetConsumer(&ReceiveChunk, &receive);

	Transfer transfer;
	transfer.backend = backend.get();
	transfer.lane = &lane;

	const Clock::time_point start = Clock::now();
	std::thread worker([&transfer]() {
		RunTransfer(transfer);
	});

	// The loop only reads the counter; the transfer thread owns the lane until it is joined.
	while (!transfer.finished.load(std::memory_order_acquire)) {
		const std::uint64_t done = receive.received.load(std::memory_order_acquire);
		RedrawLine(FormatDownloadLine(done, length, ToMicroseconds(Clock::now() - start)));
		std::this_thread::sleep_for(std::chrono::milliseconds(RedrawMs));
	}

	worker.join();
	const std::uint64_t elapsedUs = ToMicroseconds(Clock::now() - start);
	RedrawLine(FormatDownloadLine(receive.received.load(), length, elapsedUs));
	EndLine();

	if (!transfer.ok) {
		return StopAfterFailure(*backend, transfer.error);
	}

	if (synchronizer.Failed()) {
		return StopAfterFailure(*backend, synchronizer.GetError());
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

	std::printf(
		"received %s MB in %s, %s Mbit/s average\n",
		FormatMegabytes(length).c_str(),
		FormatSeconds(elapsedUs).c_str(),
		FormatMbitPerSecond(length, elapsedUs).c_str());

	const DecodeTotals totals = DecodeStoreImage(
		std::span<const std::uint8_t>(receive.image),
		info.eraseUnitBytes,
		[&csv](std::uint32_t, std::uint32_t, const SensorRecord& record) {
			if (csv) {
				WriteCsvRow(csv.get(), record);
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


}
