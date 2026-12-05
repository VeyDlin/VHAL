// expect: VUB: an address block needs peerCount, 1 to 254 (255 is the no-peer index)
#include "AddressParts.h"


struct PeerCountTooMany {
	static constexpr std::size_t peerCount = 255;
};


struct Block : HeaderPart, PeerCountTooMany, AddressBytesPart, FingerprintPart, AddMetaPart, ReadPart, PeerOfPart, AddressOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
