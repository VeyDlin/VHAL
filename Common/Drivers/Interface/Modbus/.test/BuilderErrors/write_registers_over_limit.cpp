// expect: FC 10 writes at most 123 registers
#include <Drivers/Interface/Modbus/PDU/WriteMultipleRegisters.h>


void WriteTooMany() {
	WriteMultipleRegistersPdu::RequireCount<124>();
}
