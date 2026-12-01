#pragma once
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>


// A remote is the client side of one protocol: it reads and writes the values of a described map by id, over the wire. The remote's
// type names its description, so the free functions need no map argument:
//
//   ModbusRemote<MotorDescription, Plc> remote(plc);
//   Result<uint16> setpoint = Read<Value::setpoint>(remote);
//   ResultStatus status = Write<Value::setpoint>(remote, 300);
//
// A remote needs a described map, so the description and the shared form (a RegisterMapBinding) both fit. The free Read and Write
// here do not compete with the driver's Read and Write of RegisterAccess.h, which need a RegisterBus.


template<typename Remote>
concept RegisterMapRemote = requires {
	typename Remote::Description;
} && DescribedRegisterMap<typename Remote::Description>;


// The value with the id, read through the remote.
template<auto Id, RegisterMapRemote Remote>
Result<typename Remote::Description::template TypeOf<Id>> Read(Remote& remote) {
	return remote.template Read<Id>();
}


// Writes the value with the id through the remote.
template<auto Id, RegisterMapRemote Remote>
ResultStatus Write(Remote& remote, typename Remote::Description::template TypeOf<Id> value) {
	return remote.template Write<Id>(value);
}
