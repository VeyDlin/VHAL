// expect: VUB: an address block needs Remove(peer) (notSupported for a fixed table)
#include "AddressParts.h"


struct Block : HeaderPart, PeerCountPart, AddressBytesPart, FingerprintPart, AddMetaPart, ReadPart, PeerOfPart, AddressOfPart, AddTablePart, OwnPart, SetOwnPart {
	using AddMetaPart::Add;
	using AddTablePart::Add;
};


static_assert(VUB::CheckAddressBlock<Block>());
