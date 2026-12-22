#pragma once
#include <VHAL.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <span>


// The contract of a transport of a LED strip, checked at compile time: a transport needs no base class and no virtual call.
// Send() starts a frame and ends it with the reset. It returns busy while a frame runs, and it reads the bytes until IsBusy() is
// false, so the caller keeps them unchanged until then. IsBusy() is true from the start of a frame until its last bit and its reset
// have been sent.
template<typename T>
concept LedStripTransport = requires(T& transport, std::span<const uint8> bytes) {
	{ transport.Send(bytes) } -> std::same_as<ResultStatus>;
	{ transport.IsBusy() } -> std::same_as<bool>;
};
