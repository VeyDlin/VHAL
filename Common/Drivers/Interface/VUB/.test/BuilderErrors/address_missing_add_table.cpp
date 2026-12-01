// expect: VUB: an address block needs Add(address) for its table (notSupported for a fixed one)
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, FingerprintPart, AddMetaPart, ReadPart, PeerOfPart, AddressOfPart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
