#pragma once
#include <VHAL.h>
#include <span>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// The place where the application keeps the bond of the nRF8001. The chip keeps the bond in its dynamic data and forgets it at
// a reset, so the adapter saves it when a peer finishes pairing (the chip's bond status event, then its disconnect), and writes
// it back at the next start. The bytes are opaque to the application: they are the chunks the chip reads, each one preceded by
// its length, as the old driver stores them (nRF8001.h:834 to :842, :876 to :882 and :899 to :905).
//
// Write() replaces the stored bond; an empty span clears it. Read() copies the stored bond into data and sets length to its
// size, or to 0 when no bond is stored; outOfRange when data is too small for it, in which case length is the size needed.
class INrf8001BondStorage {
public:
	virtual ~INrf8001BondStorage() = default;

	virtual ResultStatus Write(std::span<const uint8> data) = 0;
	virtual ResultStatus Read(std::span<uint8> data, uint16 &length) = 0;
};
