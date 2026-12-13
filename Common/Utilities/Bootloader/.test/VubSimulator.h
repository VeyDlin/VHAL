#pragma once
#include "SimulatorCore.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Requests.h>
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Bootloader/Vub/Device.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>
#include <cstddef>
#include <span>


// The device stack of the simulator's VUB protocol: the bootloader's chain of the size programs (SizeFlashVubDefault.cpp), with all the
// optional commands on, over any stream link. The simulator uses StdioStreamLink; the test uses a line end. The device binds the static
// simulatorCore, which the program emplaces a loader in before the stack runs.
namespace VubSimulatorDevice {


// The payload of the chain, and the packet size of the stream link: a 96-byte Reliable payload is a frame of about 100 bytes.
constexpr std::size_t PayloadBytes = 96;
constexpr std::size_t LinkPacketBytes = 128;


// The core of the simulator, bound by the device at compile time.
inline SimulatorCore simulatorCore;


using SimulatorDevice = VubBootloader::Device<SimulatorCore, simulatorCore, VubBootloader::AllOptions>;


// The clock of the stack, in microseconds. The program sets it before each step.
inline uint32 simulatorNowUs = 0;


inline uint32 SimulatorClockUs() {
	return simulatorNowUs;
}


// The stack's receive: the requests are answered by the device handlers, so the payload is not handled here.
inline void SimulatorReceive(const Vub::Meta&, std::span<const uint8>) {
}


// The stack of the device over a stream link of type LinkT, which the caller owns and passes to the stack's constructor. The chain is
// built in a struct, as the tests build theirs, so that the link type is a template argument of the builder.
// The chain as a named function template: a lambda in a header gives the stack a type with internal linkage (GCC's subobject-linkage).
template<typename LinkT>
constexpr auto SimulatorChain() {
	return Vub::Builder()
		.SendQueue(4)
		.template Layer<Vub::Requests<VubBootloader::BootloaderCommandsOf<VubBootloader::AllOptions>, VubBootloader::DeviceHandlersOf<SimulatorCore, simulatorCore, VubBootloader::AllOptions>>>().Tickets(VubBootloader::AllOptions.tickets).AnswerPing(16).Transfers(1).PartBytes(VubBootloader::TransferPartBytes)
		.template Layer<Vub::ReliableOf<PayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.template Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.template Framing<Vub::Cobs>()
		.template Link<LinkT>()
		.MaxPayload(PayloadBytes)
		.ReceiveRing(1024)
		.template OnReceive<&SimulatorReceive>()
		.template Clock<&SimulatorClockUs>();
}


template<typename LinkT>
struct StackOf {
	using Type = Vub::Stack<&SimulatorChain<LinkT>>;
};


template<typename LinkT>
using Stack = typename StackOf<LinkT>::Type;


}
