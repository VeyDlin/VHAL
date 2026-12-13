#include "SimCheck.h"
#include "RequestsMotor.h"
#include <Protocols/Vub/Requests/Handlers.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <type_traits>


// The handler lists of the motor set, checked against it. The ticket is the layer's class; this test gives it an empty stub, so that the
// handlers can be defined with empty bodies. The test never calls a handler: every function is named by its address at compile time.


namespace Vub {

template<typename Commands, auto Id>
class Ticket {
};

}


namespace Motor {

using StartTicket = Vub::Ticket<MotorCommands, MotorCommand::start>;
using StopTicket = Vub::Ticket<MotorCommands, MotorCommand::stop>;

void OnStart(StartTicket ticket, const MotorStart& body) {
	(void)ticket;
	(void)body;
}

void OnStartCancel(StartTicket ticket) {
	(void)ticket;
}

void OnStop(StopTicket ticket) {
	(void)ticket;
}

void OnReset() {
}

void FillHealth(MotorHealth& health) {
	(void)health;
}

using DeviceHandlers = Vub::Handlers<
	Vub::On<MotorCommand::start, &OnStart>,
	Vub::OnCancel<MotorCommand::start, &OnStartCancel>,
	Vub::On<MotorCommand::stop, &OnStop>,
	Vub::On<MotorCommand::reset, &OnReset>>;


void OnStartInterim(const Vub::Progress<MotorStatus>& progress) {
	(void)progress;
}

void OnStartFinal(const Vub::Final<MotorStatus, MotorReport>& reply) {
	(void)reply;
}

void OnStopFinal(const Vub::Final<MotorStatus, Vub::NoBody>& reply) {
	(void)reply;
}

void OnResetDelivered(ResultStatus result) {
	(void)result;
}

void OnFault(const MotorFault& fault) {
	(void)fault;
}

using PcHandlers = Vub::Handlers<
	Vub::OnEvent<MotorEvent::fault, &OnFault>>;

}


// The device and PC lists satisfy the checks of their kinds against the motor set. A wrong signature is a builder error snippet.
static_assert(Vub::CheckHandlers<Motor::MotorCommands, Motor::DeviceHandlers>());
static_assert(Vub::CheckHandlers<Motor::MotorCommands, Motor::PcHandlers>());

// The requester's finals and interims: Send's Final and Interim arguments are checked by the same functions.
static_assert(Vub::CheckFinal<Motor::MotorCommands, Motor::MotorCommand::start, &Motor::OnStartFinal>());
static_assert(Vub::CheckFinal<Motor::MotorCommands, Motor::MotorCommand::stop, &Motor::OnStopFinal>());
static_assert(Vub::CheckFinal<Motor::MotorCommands, Motor::MotorCommand::reset, &Motor::OnResetDelivered>());
static_assert(Vub::CheckProgress<Motor::MotorCommands, Motor::MotorCommand::start, &Motor::OnStartInterim>());


// The lookups by id and kind: the layer finds the handler of a command, and the handler's function is the one declared.
static_assert(Vub::HasHandler<Motor::DeviceHandlers, Vub::HandlerKind::on, Motor::MotorCommand::start>());
static_assert(Vub::HasHandler<Motor::DeviceHandlers, Vub::HandlerKind::onCancel, Motor::MotorCommand::start>());
static_assert(!Vub::HasHandler<Motor::DeviceHandlers, Vub::HandlerKind::onCancel, Motor::MotorCommand::stop>());
static_assert(!Vub::HasHandler<Motor::DeviceHandlers, Vub::HandlerKind::on, Motor::MotorEvent::fault>());
static_assert(Vub::HasHandler<Motor::PcHandlers, Vub::HandlerKind::onEvent, Motor::MotorEvent::fault>());
static_assert(Vub::HandlerEntryOf<Motor::DeviceHandlers, Vub::HandlerKind::on, Motor::MotorCommand::start>::Type::fn == &Motor::OnStart);
static_assert(Vub::HandlerEntryOf<Motor::DeviceHandlers, Vub::HandlerKind::onCancel, Motor::MotorCommand::start>::Type::fn == &Motor::OnStartCancel);
static_assert(Vub::HandlerEntryOf<Motor::DeviceHandlers, Vub::HandlerKind::on, Motor::MotorCommand::reset>::Type::fn == &Motor::OnReset);
static_assert(Vub::HandlerEntryOf<Motor::PcHandlers, Vub::HandlerKind::onEvent, Motor::MotorEvent::fault>::Type::fn == &Motor::OnFault);


int main() {
	return SimFinish("TestVubRequestsHandlers");
}
