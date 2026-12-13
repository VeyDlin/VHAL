#pragma once
#include <Protocols/Usb/Class/Dfu/UsbDfuProtocol.h>
#include <Protocols/Usb/UsbProtocol.h>
#include <Utilities/Console/Print.h>


// The names the status line prints. They follow the DFU 1.1 names, so a line can be read against the specification.
namespace DemoUsbDfu {
	inline const char* DfuStateName(DfuState state) {
		switch (state) {
			case DfuState::appIdle: {
				return "appIDLE";
			}

			case DfuState::appDetach: {
				return "appDETACH";
			}

			case DfuState::dfuIdle: {
				return "dfuIDLE";
			}

			case DfuState::dfuDNLOAD_SYNC: {
				return "dfuDNLOAD-SYNC";
			}

			case DfuState::dfuDnbusy: {
				return "dfuDNBUSY";
			}

			case DfuState::dfuDNLOAD_IDLE: {
				return "dfuDNLOAD-IDLE";
			}

			case DfuState::dfuMANIFEST_SYNC: {
				return "dfuMANIFEST-SYNC";
			}

			case DfuState::dfuManifest: {
				return "dfuMANIFEST";
			}

			case DfuState::dfuMANIFEST_WAIT_RESET: {
				return "dfuMANIFEST-WAIT-RESET";
			}

			case DfuState::dfuUPLOAD_IDLE: {
				return "dfuUPLOAD-IDLE";
			}

			case DfuState::dfuError: {
				return "dfuERROR";
			}
		}

		return "Unknown";
	}


	inline const char* DfuStatusName(DfuStatus status) {
		switch (status) {
			case DfuStatus::OK: {
				return "OK";
			}

			case DfuStatus::errTarget: {
				return "errTARGET";
			}

			case DfuStatus::errFile: {
				return "errFILE";
			}

			case DfuStatus::errWrite: {
				return "errWRITE";
			}

			case DfuStatus::errErase: {
				return "errERASE";
			}

			case DfuStatus::errCHECK_ERASED: {
				return "errCHECK_ERASED";
			}

			case DfuStatus::errProg: {
				return "errPROG";
			}

			case DfuStatus::errVerify: {
				return "errVERIFY";
			}

			case DfuStatus::errAddress: {
				return "errADDRESS";
			}

			case DfuStatus::errNotdone: {
				return "errNOTDONE";
			}

			case DfuStatus::errFirmware: {
				return "errFIRMWARE";
			}

			case DfuStatus::errVendor: {
				return "errVENDOR";
			}

			case DfuStatus::errUsbr: {
				return "errUSBR";
			}

			case DfuStatus::errPor: {
				return "errPOR";
			}

			case DfuStatus::errUnknown: {
				return "errUNKNOWN";
			}

			case DfuStatus::errStalledpkt: {
				return "errSTALLEDPKT";
			}
		}

		return "Unknown";
	}


	// Writes a 32-bit value as 0x and eight hex digits. A CRC printed this way reads the same as the one a PC tool prints.
	inline void WriteHex32(Print& out, uint32 value) {
		static constexpr char digits[] = "0123456789ABCDEF";
		out.Write("0x");
		for (int shift = 28; shift >= 0; shift -= 4) {
			out.Write(&digits[(value >> shift) & 0xF], 1);
		}
	}
}
