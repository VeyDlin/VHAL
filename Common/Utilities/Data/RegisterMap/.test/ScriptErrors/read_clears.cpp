// expect: RegisterScript: a read-to-clear register cannot be read by this step
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Clear = RegisterDescriptor<uint8>(0x68, 0x1D).ReadWrite().ReadClears();

constexpr auto Wrong = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Expect<Clear>(0x01)
	.Build();
