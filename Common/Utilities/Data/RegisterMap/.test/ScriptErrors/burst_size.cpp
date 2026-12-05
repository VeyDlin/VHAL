// expect: RegisterScript: a burst is at most 255 bytes
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include <array>


constexpr auto Block = RegisterDescriptor<uint8>(0x68, 0x20).ReadWrite();


constexpr std::array<uint8, 256> LongBurst() {
	std::array<uint8, 256> bytes{};
	return bytes;
}

constexpr auto bytes = LongBurst();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.BurstWrite<Block>(bytes)
	.Build();
