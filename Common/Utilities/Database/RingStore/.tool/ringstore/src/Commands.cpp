#include "Commands.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <span>
#include <string>
#include <thread>

#include "Console.h"
#include "Device.h"
#include "ExitCodes.h"
#include "DownloadProtocol.h"
#include "StoreImage.h"
#include "Progress.h"
#include "UsbBackend.h"


namespace RingStoreTool {


namespace {


using Clock = std::chrono::steady_clock;


std::uint64_t ToMicroseconds(Clock::duration elapsed) {
	return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
}


// The records the region holds without a wrap: the capacity of the device, from its own GetInfo values.
std::uint64_t CapacityRecords(const DeviceInfo& info) {
	return UsableRecordCount(info.regionBytes, info.eraseUnitBytes, info.recordBytes);
}


// Opens the device and reads its info. On failure the error is printed and the exit code is returned through code.
std::unique_ptr<IUsbBackend> OpenAndRead(const std::string& serial, DeviceInfo& info, int& code) {
	std::string error;
	std::unique_ptr<IUsbBackend> backend = OpenStoreDevice(serial, error);
	if (!backend) {
		PrintError(error);
		code = ExitDevice;
		return nullptr;
	}

	if (!ReadInfo(*backend, info, error)) {
		PrintError(error);
		code = ExitDevice;
		return nullptr;
	}

	code = ExitOk;
	return backend;
}


}


int RunInfo(const CommandLine& line) {
	DeviceInfo info;
	int code = ExitOk;
	std::unique_ptr<IUsbBackend> backend = OpenAndRead(line.serial, info, code);
	if (!backend) {
		return code;
	}

	std::string error;
	if (!CheckLayout(info, error)) {
		PrintError(error);
		return ExitData;
	}

	std::printf("version %u\n", static_cast<unsigned int>(info.version));
	std::printf("region start 0x%08X\n", static_cast<unsigned int>(info.regionStart));
	std::printf(
		"region size %s MB (%u bytes)\n",
		FormatMegabytes(info.regionBytes).c_str(),
		static_cast<unsigned int>(info.regionBytes));
	std::printf(
		"erase unit %u KB (%u bytes)\n",
		static_cast<unsigned int>(info.eraseUnitBytes / 1024U),
		static_cast<unsigned int>(info.eraseUnitBytes));
	std::printf(
		"record %u bytes, slot %u bytes\n",
		static_cast<unsigned int>(info.recordBytes),
		static_cast<unsigned int>(info.slotBytes));
	std::printf("state %s\n", StateName(info.state));
	if (info.state == RingStoreDownloadProtocol::State::Formatting) {
		std::printf(
			"erase units done %u of %u\n",
			static_cast<unsigned int>(info.eraseUnitsDone),
			static_cast<unsigned int>(info.eraseUnitsTotal));
	}

	std::printf(
		"records written %u of %u requested\n",
		static_cast<unsigned int>(info.recordsWritten),
		static_cast<unsigned int>(info.recordsRequested));
	std::printf("error status %u\n", static_cast<unsigned int>(info.errorStatus));
	std::printf("stream bytes sent %llu\n", static_cast<unsigned long long>(info.streamBytesSent));
	std::printf("oldest position %llu\n", static_cast<unsigned long long>(info.oldestPosition));
	std::printf("end position %llu\n", static_cast<unsigned long long>(info.endPosition));
	std::printf(
		"capacity %llu records (every usable slot, erase-ahead spare left out)\n",
		static_cast<unsigned long long>(CapacityRecords(info)));
	return ExitOk;
}


int RunFill(const CommandLine& line) {
	DeviceInfo info;
	int code = ExitOk;
	std::unique_ptr<IUsbBackend> backend = OpenAndRead(line.serial, info, code);
	if (!backend) {
		return code;
	}

	std::string error;
	if (!CheckLayout(info, error)) {
		PrintError(error);
		return ExitData;
	}

	if (info.state != RingStoreDownloadProtocol::State::Idle) {
		PrintError(
			std::string("the device is ") + StateName(info.state) + "; run ringstore abort to return it to idle");
		return ExitDevice;
	}

	const std::uint64_t requested = line.records != 0 ? line.records : CapacityRecords(info);
	if (requested == 0) {
		PrintError("the region holds no record");
		return ExitData;
	}

	std::array<std::uint8_t, RingStoreDownloadProtocol::FillRequestBytes> count {};
	WriteLittleEndian32(static_cast<std::uint32_t>(requested), count, 0);
	if (!SendRequest(*backend, RingStoreDownloadProtocol::Request::StartFill, count, error)) {
		PrintError(error);
		return ExitDevice;
	}

	std::printf("filling %llu records\n", static_cast<unsigned long long>(requested));
	const Clock::time_point start = Clock::now();
	bool haveFirstErase = false;
	Clock::time_point firstErase = start;
	bool haveFirstRecord = false;
	Clock::time_point firstRecord = start;
	for (;;) {
		DeviceInfo progress;
		if (!ReadInfo(*backend, progress, error)) {
			EndLine();
			PrintError(error);
			return ExitDevice;
		}

		if (progress.state == RingStoreDownloadProtocol::State::Error) {
			EndLine();
			PrintError(
				"the fill failed with error status " + std::to_string(progress.errorStatus) +
				" after " + std::to_string(progress.recordsWritten) + " records; run ringstore abort");
			return ExitDevice;
		}

		if (progress.state == RingStoreDownloadProtocol::State::Streaming) {
			EndLine();
			PrintError("the device is streaming during the fill; run ringstore abort");
			return ExitDevice;
		}

		const Clock::time_point now = Clock::now();
		std::uint64_t writingUs = 0;
		if (progress.state == RingStoreDownloadProtocol::State::Formatting) {
			// The erase rate counts from the first unit erased, so the time before it does not lower the estimate.
			if (!haveFirstErase && progress.eraseUnitsDone > 0) {
				haveFirstErase = true;
				firstErase = now;
			}

			const std::uint64_t erasingUs = haveFirstErase ? ToMicroseconds(now - firstErase) : 0;
			RedrawLine(FormatEraseLine(
				progress.eraseUnitsDone,
				progress.eraseUnitsTotal,
				EraseEtaSeconds(progress.eraseUnitsDone, progress.eraseUnitsTotal, erasingUs)));
		}
		else {
			if (!haveFirstRecord && progress.recordsWritten > 0) {
				haveFirstRecord = true;
				firstRecord = now;
			}

			writingUs = haveFirstRecord ? ToMicroseconds(now - firstRecord) : 0;
			RedrawLine(FormatFillLine(progress.recordsWritten, requested, writingUs));
		}

		// The device reports Idle again when the fill has ended. Its count of requested records shows this is the fill just started.
		if (progress.state == RingStoreDownloadProtocol::State::Idle && progress.recordsRequested == requested) {
			EndLine();
			if (progress.recordsWritten != requested) {
				PrintError(
					"the fill stopped at " + std::to_string(progress.recordsWritten) + " of " + std::to_string(requested) +
					" records");
				return ExitDevice;
			}

			const std::uint64_t totalUs = ToMicroseconds(Clock::now() - start);
			const std::uint64_t recordsPerSecond = writingUs == 0 ? 0U : requested * 1000000U / writingUs;
			std::printf(
				"fill done: elapsed %s (%s writing), %llu records/s while writing\n",
				FormatSeconds(totalUs).c_str(),
				FormatSeconds(writingUs).c_str(),
				static_cast<unsigned long long>(recordsPerSecond));
			return ExitOk;
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(RedrawMs));
	}
}


int RunAbort(const CommandLine& line) {
	std::string error;
	std::unique_ptr<IUsbBackend> backend = OpenStoreDevice(line.serial, error);
	if (!backend) {
		PrintError(error);
		return ExitDevice;
	}

	if (!AbortDevice(*backend, error)) {
		PrintError(error);
		return ExitDevice;
	}

	DeviceInfo info;
	if (!ReadInfo(*backend, info, error)) {
		PrintError(error);
		return ExitDevice;
	}

	std::printf("state %s\n", StateName(info.state));
	return ExitOk;
}


}
