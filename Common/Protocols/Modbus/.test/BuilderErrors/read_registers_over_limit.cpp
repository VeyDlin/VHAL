// expect: FC 03 reads at most 125 registers
#include <Protocols/Modbus/Pdu/ReadHoldingRegisters.h>


void ReadTooMany() {
	ReadHoldingRegistersPdu::RequireCount<126>();
}
