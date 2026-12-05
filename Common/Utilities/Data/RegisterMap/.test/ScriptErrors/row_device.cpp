// expect: RegisterScript: the row device does not match the script
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Other = RegisterDescriptor<uint8>(0x69, 0x01).ReadWrite();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Other>(0x01)
	.Build();
