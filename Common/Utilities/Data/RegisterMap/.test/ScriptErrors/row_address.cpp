// expect: RegisterScript: the row address does not fit the address width
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Wide = RegisterDescriptor<uint8>(0x68, 0x0100).AddressWidth(1).ReadWrite();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Wide>(0x01)
	.Build();
