// expect: VUB: an address block needs a fingerprint (stage 6 sums it)
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, AddMetaPart, ReadPart, PeerOfPart, AddressOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
