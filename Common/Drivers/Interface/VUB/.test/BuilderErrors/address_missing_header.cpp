// expect: VUB: an address block needs a constant header: the packet bound is computed from it
#include "AddressParts.h"


struct Block : PeerCountPart, AddressBytesPart, FingerprintPart, AddMetaPart, ReadPart, PeerOfPart, AddressOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
