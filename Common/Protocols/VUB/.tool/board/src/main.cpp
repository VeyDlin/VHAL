// vubcheck: the PC side of the VUB demo board (.demo/STM32G4, DemoVub). It opens one link to the board, runs the chain of that link with
// VUB::Reliable, sends payloads of random sizes and checks that each one comes back with the same bytes and that every delivery outcome is
// ok. It prints one summary line and exits 0 when the run passes, 1 when it fails and 2 on a usage or open error.
//
// The check is run by hand against the board. It opens a serial port, a USB interface or a HID device, so no test runs it.
#include <DemoProducts.h>
#include "Chains.h"
#include "DecimalArgument.h"
#include "EchoCheck.h"
#include "LossyLink.h"
#include "Pacing.h"
#include "RequestCheck.h"
#include "RequestChains.h"
#include "Run.h"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <timeapi.h>
#endif


namespace VubBoard {
	// The largest --inflight of the echo check. The board's echo queue has four slots, so a larger limit lets the queue overflow (see Pacing.h).
	constexpr std::uint64_t MaxInflight = 4;
	// The largest --inflight of the requests check: the requester's open requests, which the board's requests layer serves up to eight.
	constexpr std::uint64_t MaxRequestInflight = 8;
	// The largest --timeout: one day in seconds, so the run's deadline does not overflow.
	constexpr std::uint64_t MaxTimeoutSeconds = 86400;
	// Asks the system for a 1 ms timer period for the run. On Windows a sleep lasts the timer period, 15.6 ms by default, so the run's loop
	// would be paced by it. The period is given back when the run ends.
	class TimerPeriod {
	public:
		TimerPeriod() {
#ifdef _WIN32
			timeBeginPeriod(1);
#endif
		}


		~TimerPeriod() {
#ifdef _WIN32
			timeEndPeriod(1);
#endif
		}
	};


	void PrintUsage() {
		std::fprintf(stderr,
			"usage: vubcheck --link uart|cdc|bulk|hid [--port COMn] [--count N] [--seed N] [--loss K] [--inflight N] [--timeout S] [--requests]\n"
			"       vubcheck --link uart|cdc [--port COMn] [--loss K] [--timeout S] --download N | --upload N\n"
			"       vubcheck --link bulk --target p4 [--timeout S] --list PATH | --get PATH --out FILE\n"
			"       vubcheck --link bulk --target p4|f411 [--timeout S] --upload-file FILE\n"
			"  Every number is decimal digits only: no sign, no space, no other text.\n"
			"  --link     the link of the board: uart (USART1 on COM3, COBS and CRC-16/MODBUS), cdc (the USB serial port, COBS),\n"
			"             bulk (the vendor bulk interface, by its interface GUID, LengthPrefix<2>), hid (the vendor HID interface, by\n"
			"             VID 1209 and PID 0007 and the usage page 0xFF00, no framing)\n"
			"  --port     the COM port: COM3 for uart, the COM port of the USB serial port for cdc. Not used for bulk or hid\n"
			"  --count    payloads to send (or requests with --requests), 1 to 65536, default 200\n"
			"  --seed     seed of the payload sizes and content, 0 to 4294967295, default from the random device (it is printed)\n"
			"  --loss     drop every K-th outgoing frame or packet on this side, to exercise the resends; 0 (none, the default) or more.\n"
			"             Not with --download or --upload on --link bulk: that chain has no delivery layer, so nothing resends a dropped packet\n"
			"  --inflight payloads sent and not yet echoed at once, 1 to 4, default 4 (the delivery layer's window). Above 4 the\n"
			"             board's echo queue, which has four slots, overflows and drops echoes. With --requests, requests open at\n"
			"             once, 1 to 8\n"
			"  --timeout  seconds to wait for all echoes and outcomes, 1 to 86400 (one day), default 120\n"
			"  --requests the requests check instead of the echo check: random requests of the actuator demo, each final counted\n"
			"             once, the replies compared, the interims checked in order, sweeps cancelled at three points, the device's\n"
			"             events and pings checked, and the device's counters compared at the end.\n"
			"             Only uart and cdc have the requests on the board (VHAL_VUB_MODE=Requests)\n"
			"  --download N  downloads N bytes (1 to 16777216) of the device's pattern into a file in the temporary folder, and checks\n"
			"             every byte of the file. The file is removed. Not with --requests, and only uart, cdc and bulk\n"
			"  --upload N    uploads N bytes of the pattern to the device. The device checks them (DemoVub) or keeps them in its\n"
			"             PSRAM (DemoVubPsram, --target f411), or on its microSD card (DemoVubSd, --target p4), where a --download of the\n"
			"             same size reads them back. Not with\n"
			"             --requests, and only uart, cdc and bulk\n"
			"             --download and --upload are one transfer each, and print the bytes, the time, the rate and the result\n"
			"  --target      the demo of the bulk link: g431 (DemoVub, the default), f411 (DemoVubPsram) or p4 (DemoVubSd).\n"
			"             Only with --link bulk\n"
			"  --list PATH   lists the directory PATH of the P4 demo's volume (the microSD card): one line per entry, the kind (d for a\n"
			"             directory, - for a file), the size, the time and the name, and a tilde after a name the device cut. Only the P4 demo\n"
			"  --get PATH --out FILE  gets the file PATH of the volume into FILE. When FILE holds the start of the file, the get resumes from\n"
			"             its size. Only the P4 demo\n"
			"  --upload-file FILE  uploads the bytes of the local file FILE to the device (DemoVubPsram or DemoVubSd), as --upload sends the\n"
			"             pattern. Only the F411 and P4 demos\n"
			"             --list, --get and --upload-file are one run each, on --link bulk only, with no --loss, --requests, --download or\n"
			"             --upload. Each prints one summary line, and a get prints the bytes it moved and the bytes it resumed from\n");
	}


	// Reads the arguments. Returns false on a bad or missing argument, after printing nothing (the caller prints the usage).
	bool ParseOptions(int argc, char** argv, Options& options) {
		for (int index = 1; index < argc; index++) {
			std::string argument = argv[index];
			bool hasValue = index + 1 < argc;
			if (argument == "--link" && hasValue) {
				options.link = argv[++index];
			} else if (argument == "--port" && hasValue) {
				options.port = argv[++index];
			} else if (argument == "--count" && hasValue) {
				if (!ParseDecimalInto(argv[++index], EchoCheck::MaxIndex + 1, options.count)) {
					return false;
				}
			} else if (argument == "--seed" && hasValue) {
				if (!ParseDecimalInto(argv[++index], std::numeric_limits<uint32>::max(), options.seed)) {
					return false;
				}

				options.seedGiven = true;
			} else if (argument == "--loss" && hasValue) {
				if (!ParseDecimalInto(argv[++index], std::numeric_limits<std::size_t>::max(), options.loss)) {
					return false;
				}
			} else if (argument == "--inflight" && hasValue) {
				if (!ParseDecimalInto(argv[++index], MaxRequestInflight, options.inflight)) {
					return false;
				}
			} else if (argument == "--timeout" && hasValue) {
				if (!ParseDecimalInto(argv[++index], MaxTimeoutSeconds, options.timeoutSeconds)) {
					return false;
				}
			} else if (argument == "--target" && hasValue) {
				options.target = argv[++index];
			} else if (argument == "--list" && hasValue && options.fileMode == FileMode::none) {
				options.fileMode = FileMode::list;
				options.filePath = argv[++index];
			} else if (argument == "--get" && hasValue && options.fileMode == FileMode::none) {
				options.fileMode = FileMode::get;
				options.filePath = argv[++index];
			} else if (argument == "--upload-file" && hasValue && options.fileMode == FileMode::none) {
				options.fileMode = FileMode::uploadFile;
				options.filePath = argv[++index];
			} else if (argument == "--out" && hasValue) {
				options.outPath = argv[++index];
			} else if (argument == "--requests") {
				options.requests = true;
			} else if ((argument == "--download" || argument == "--upload") && hasValue && options.transfer == TransferMode::none) {
				options.transfer = argument == "--download" ? TransferMode::download : TransferMode::upload;
				if (!ParseDecimalInto(argv[++index], MaxTransferBytes, options.transferBytes) || options.transferBytes == 0) {
					return false;
				}
			} else {
				return false;
			}
		}

		bool knownLink = options.link == "uart" || options.link == "cdc" || options.link == "bulk" || options.link == "hid";
		if (!knownLink || options.count == 0 || options.inflight == 0 || options.timeoutSeconds == 0) {
			return false;
		}

		// A transfer is a requests-mode run of its own: it is not the requests check, and only uart, cdc and bulk have the transfers on the board.
		if (options.transfer != TransferMode::none && (options.requests || options.link == "hid")) {
			return false;
		}

		// A file operation is a run of its own: it is not the requests check, a transfer or a loss run, and it runs on the bulk link only.
		if (options.fileMode != FileMode::none) {
			if (options.requests || options.transfer != TransferMode::none || options.link != "bulk" || options.loss > 0) {
				return false;
			}

			if (options.filePath.empty() || options.filePath.size() > VUB::FilePathBytes) {
				return false;
			}

			// Only the P4 demo serves the file commands (list and get). The F411 demo takes uploads, as it takes --upload.
			const bool uploadTarget = options.target == "p4" || options.target == "f411";
			const bool listTarget = options.target == "p4";
			if (options.fileMode == FileMode::uploadFile ? !uploadTarget : !listTarget) {
				return false;
			}

			// Only a get takes --out: the local file it writes.
			const bool isGet = options.fileMode == FileMode::get;
			if ((isGet && options.outPath.empty()) || (!isGet && !options.outPath.empty())) {
				return false;
			}
		}

		// The target picks the demo the bulk link talks to. Only the bulk link has more than one.
		bool knownTarget = options.target == "g431" || options.target == "f411" || options.target == "p4";
		if (!knownTarget || (options.target != "g431" && options.link != "bulk")) {
			return false;
		}

		// The transfers on bulk are the F411 and P4 demos': the G431 demo's bulk link is the echo chain, with no requests layer.
		bool transfersTarget = options.target == "f411" || options.target == "p4";
		if (options.transfer != TransferMode::none && options.link == "bulk" && !transfersTarget) {
			return false;
		}

		// The bulk transfer chain has no delivery layer, so nothing resends a REQUEST or a FINAL that --loss drops. Loss is refused with it.
		if (options.transfer != TransferMode::none && options.link == "bulk" && options.loss > 0) {
			return false;
		}

		// The echo check's limit is the echo queue's; the requests check has its own (see MaxRequestInflight).
		if (!options.requests && options.inflight > MaxInflight) {
			return false;
		}

		if (options.requests && (options.link == "bulk" || options.link == "hid")) {
			return false;
		}

		bool needsPort = options.link == "uart" || options.link == "cdc";
		return !needsPort || !options.port.empty();
	}


}


int main(int argc, char** argv) {
	using namespace VubBoard;
	TimerPeriod timerPeriod;
	Options options;
	if (!ParseOptions(argc, argv, options)) {
		PrintUsage();
		return 2;
	}

	if (options.link == "uart" || options.link == "cdc") {
		VUB::PC::SerialLink serial;
		VUB::PC::SerialLink::Settings settings;
		if (serial.Open(options.port, settings) != ResultStatus::ok) {
			std::fprintf(stderr, "vubcheck: cannot open %s\n", options.port.c_str());
			return 2;
		}

		// A transfer runs over the requests layer as the requests check does, so it takes the requests chain.
		bool requestsChain = options.requests || options.transfer != TransferMode::none;
		if (options.link == "uart") {
			UartLinkType link(serial);
			if (requestsChain) {
				UartRequestsChain stack(link);
				return RunRequestsOf(stack, link, options);
			}

			UartChain stack(link);
			return RunStack(stack, link, options);
		}

		CdcLinkType link(serial);
		if (requestsChain) {
			CdcRequestsChain stack(link);
			return RunRequestsOf(stack, link, options);
		}

		CdcChain stack(link);
		return RunStack(stack, link, options);
	}

	if (options.link == "bulk") {
		VUB::PC::BulkLink bulk;
		VUB::PC::BulkLink::Settings settings;
		settings.vendorId = DemoProducts::VendorId;
		if (options.target == "p4") {
			settings.interfaceGuid = DemoProducts::P4StorageInterfaceGuid;
			settings.productId = DemoProducts::P4StorageProductId;
			settings.interfaceNumber = DemoProducts::P4StorageVendorBulkInterface;
			settings.inEndpoint = DemoProducts::P4StorageVendorBulkInAddress;
			settings.outEndpoint = DemoProducts::P4StorageVendorBulkOutAddress;
		} else if (options.target == "f411") {
			settings.interfaceGuid = DemoProducts::VubPsramF411InterfaceGuid;
			settings.productId = DemoProducts::VubPsramF411ProductId;
			settings.interfaceNumber = DemoProducts::VubPsramF411VendorBulkInterface;
			settings.inEndpoint = DemoProducts::VubPsramF411VendorBulkInAddress;
			settings.outEndpoint = DemoProducts::VubPsramF411VendorBulkOutAddress;
		} else {
			settings.interfaceGuid = DemoProducts::VubInterfaceGuid;
			settings.productId = DemoProducts::VubProductId;
			settings.interfaceNumber = DemoProducts::VubVendorBulkInterface;
			settings.inEndpoint = DemoProducts::VubVendorBulkInAddress;
			settings.outEndpoint = DemoProducts::VubVendorBulkOutAddress;
		}

		if (bulk.Open(settings) != ResultStatus::ok) {
			std::fprintf(stderr, "vubcheck: cannot open the vendor bulk interface of %s\n", settings.interfaceGuid.c_str());
			return 2;
		}

		BulkLinkType link(bulk);
		// A transfer runs over the requests layer, with no delivery layer below it. The P4 demo runs the same chain as the F411 demo: the same
		// part size and length prefix.
		if (options.transfer != TransferMode::none || options.fileMode != FileMode::none) {
			BulkRequestsChain stack(link);
			return RunBulkTransfer(stack, link, options);
		}

		BulkChain stack(link);
		return RunStack(stack, link, options);
	}

	VUB::PC::HidLink<64> hid;
	if (hid.Open(DemoProducts::VendorId, DemoProducts::VubProductId, DemoProducts::VubHidUsagePage) != ResultStatus::ok) {
		std::fprintf(stderr, "vubcheck: cannot open the vendor HID device 1209:0007 with usage page 0xFF00\n");
		return 2;
	}

	HidLinkType link(hid);
	HidChain stack(link);
	return RunStack(stack, link, options);
}
