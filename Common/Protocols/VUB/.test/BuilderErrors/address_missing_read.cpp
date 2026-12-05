// expect: VUB: an address block needs Read(port, packet, nowUs) returning Arrival
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, FingerprintPart, AddMetaPart, PeerOfPart, AddressOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
