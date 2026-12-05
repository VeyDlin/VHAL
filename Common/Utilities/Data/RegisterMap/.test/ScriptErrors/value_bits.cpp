// expect: RegisterScript: a value is 8 or 16 bits
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Wide = RegisterDescriptor<uint32>(0x68, 0x01).ReadWrite();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Wide>(0x12345678)
	.Build();
