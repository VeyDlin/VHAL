// expect: VUB: an address block needs addressBytes: the route table keys on it
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, FingerprintPart, AddMetaPart, ReadPart, PeerOfPart, AddressOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
