// expect: VUB: an address block needs AddressOf(peer)
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, FingerprintPart, AddMetaPart, ReadPart, PeerOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
