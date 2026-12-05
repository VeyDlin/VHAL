#include "SizeCommon.h"


ResultStatus SizeBus::ReadRegs(RegisterRef where, std::span<uint8> in) {
	(void)where;
	for (std::size_t index = 0; index < in.size(); index++) {
		in[index] = 0;
	}
	return ResultStatus::ok;
}


ResultStatus SizeBus::WriteRegs(RegisterRef where, std::span<const uint8> out) {
	(void)where;
	(void)out;
	return ResultStatus::ok;
}


uint64 System::GetMs() {
	return 0;
}


void System::DelayMs(uint32 delay) {
	(void)delay;
}


void System::DelayUs(uint32 delay) {
	(void)delay;
}


// Every stub is called from this one function, which both the baseline and the programs call, so the stub bodies are linked in both
// images and cancel in the row subtraction. The RunScript calls to the same stubs remain.
void TouchStubs(SizeBus& bus) {
	std::array<uint8, 1> byte{ 0 };
	(void)bus.ReadRegs(RegisterRef{}, byte);
	(void)bus.WriteRegs(RegisterRef{}, byte);
	(void)System::GetMs();
	System::DelayMs(0);
	System::DelayUs(0);
}


int main() {
	Measure();
	return 0;
}
