// expect: VUB: an address block needs SetOwn(address)
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, FingerprintPart, AddMetaPart, ReadPart, PeerOfPart, AddressOfPart, AddTablePart, RemovePart, OwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
