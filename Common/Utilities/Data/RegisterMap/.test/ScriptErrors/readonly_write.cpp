// expect: RegisterScript: a read-only register cannot be written
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Status = RegisterDescriptor<uint8>(0x68, 0x1E).ReadOnly();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Status>(0x01)
	.Build();
