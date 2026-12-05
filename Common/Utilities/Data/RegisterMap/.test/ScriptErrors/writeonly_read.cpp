// expect: RegisterScript: a write-only register cannot be read by this step
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Command = RegisterDescriptor<uint8>(0x68, 0x30).WriteOnly();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Expect<Command>(0x01)
	.Build();
