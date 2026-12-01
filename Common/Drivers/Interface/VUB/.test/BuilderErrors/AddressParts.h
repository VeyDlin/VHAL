#pragma once
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Address/Contract.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// Each part declares one required member of an address block. The snippets join the parts, and leave out the part that the snippet
// shows missing. The members are declared only: the checks read their signatures, and nothing calls them.
struct HeaderPart {
	static constexpr std::size_t header = 2;
};


struct PeerCountPart {
	static constexpr std::size_t peerCount = 4;
};


struct AddressBytesPart {
	static constexpr std::size_t addressBytes = 1;
};


struct FingerprintPart {
	static constexpr uint32 fingerprint = 1;
};


struct AddMetaPart {
	Result<std::size_t> Add(const VUB::AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out);
};


struct ReadPart {
	Result<VUB::Arrival> Read(uint8 port, std::span<const uint8> packet, uint32 nowUs);
};


struct PeerOfPart {
	Result<uint8> PeerOf(std::span<const uint8> address) const;
};


struct AddressOfPart {
	Result<std::span<const uint8>> AddressOf(uint8 peer) const;
};


struct AddTablePart {
	Result<uint8> Add(std::span<const uint8> address);
};


struct RemovePart {
	ResultStatus Remove(uint8 peer);
};


struct OwnPart {
	Result<std::span<const uint8>> Own() const;
};


struct SetOwnPart {
	ResultStatus SetOwn(std::span<const uint8> own);
};
