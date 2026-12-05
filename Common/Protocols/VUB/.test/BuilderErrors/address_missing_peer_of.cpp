// expect: VUB: an address block needs PeerOf(address)
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, FingerprintPart, AddMetaPart, ReadPart, AddressOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
