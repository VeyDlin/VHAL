// expect: FC 10 writes at most 123 registers
#include <Protocols/Modbus/Pdu/WriteMultipleRegisters.h>


void WriteTooMany() {
	WriteMultipleRegistersPdu::RequireCount<124>();
}
