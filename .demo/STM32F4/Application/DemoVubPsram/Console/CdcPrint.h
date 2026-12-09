#pragma once
#include <Protocols/USB/Class/CDC/CdcAcmFunction.h>
#include <Utilities/Console/Print.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


namespace DemoVubPsram {
	// The transmit ring holds the longest reply whole. The console writes a reply in one Process pass, and the main loop never waits for
	// the host, so a reply longer than the ring loses its end. The longest reply of this demo is the top-level help, 183 bytes with the echo
	// of "help" and the prompt, measured on the host with the same command declarations; 256 holds it with room.
	constexpr uint16 ConsoleTxBytes = 256;
	// The receive ring holds one host write of a full bulk packet, two packets deep.
	constexpr uint16 ConsoleRxBytes = 256;
	// Packets per bulk transfer on the console's side.
	constexpr uint8 ConsolePacketsPerTransfer = 2;

	using ConsolePort = CdcAcmFunction<ConsoleTxBytes, ConsoleRxBytes, ConsolePacketsPerTransfer>;


	// Text to the serial port, with the formatting of the console (Print). The text is queued only while a terminal is open (DTR), so nothing
	// piles up while nobody reads it. When the transmit ring is full, the rest of the text is dropped and counted: the main loop never waits.
	class CdcPrint : public Print {
	private:
		ConsolePort& port;
		uint32 dropped = 0;


	public:
		explicit CdcPrint(ConsolePort& consolePort)
			: port(consolePort) {
		}


		// Bytes of text the transmit ring refused, since start.
		uint32 GetDropped() const {
			return dropped;
		}


		// Defined in CdcPrint.cpp, so the port call sites stay out of every print call.
		void WriteRaw(const char* data, size_t size) override;
	};
}
