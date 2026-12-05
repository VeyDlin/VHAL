// expect: VUB: an address block needs Add(meta, in, out) returning the length
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, FingerprintPart, ReadPart, PeerOfPart, AddressOfPart, AddTablePart, RemovePart, OwnPart, SetOwnPart {
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
