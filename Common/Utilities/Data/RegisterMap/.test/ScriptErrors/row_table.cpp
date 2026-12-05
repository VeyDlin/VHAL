// expect: RegisterScript: the row table does not match the script
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Input = RegisterDescriptor<uint8>(0x68, 0x01).Table(RegisterTable::Input).ReadWrite();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Input>(0x01)
	.Build();
