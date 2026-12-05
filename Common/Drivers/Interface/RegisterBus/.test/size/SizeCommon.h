#pragma once
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The bus and the System functions of the interpreter size probes. The definitions are in SizeMain.cpp, so the baseline and the
// programs link the same bodies and the row is the interpreter, not the stand-ins.
class SizeBus {
public:
	ResultStatus ReadRegs(RegisterRef where, std::span<uint8> in);
	ResultStatus WriteRegs(RegisterRef where, std::span<const uint8> out);
};


void TouchStubs(SizeBus& bus);


void Measure();
