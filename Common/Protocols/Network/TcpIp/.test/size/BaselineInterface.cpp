// The baseline of the interface rows: the fake link with the same calls the interface makes on it, and no interface. A row is its program minus
// this program, so the cost of a row is the interface's own code and data. The link is a global, as the interface's object is in the configs,
// so that both programs hold their objects in the image's data and bss, which is where the RAM of a row is counted.
#include "SizeLink.h"


SizeLink sizeLink;


void SizeRun() {
	std::span<const uint8> first = sizeLink.PeekFrame();
	SizeSink(static_cast<uint32>(first.size()));
	SizeSink(static_cast<uint32>(sizeLink.ReleaseFrame(first)));

	std::span<const uint8> second = sizeLink.PeekFrame();
	SizeSink(static_cast<uint32>(second.size()));
	SizeSink(static_cast<uint32>(sizeLink.ReleaseFrame(second)));

	SizeSink(static_cast<uint32>(sizeLink.GetMacAddress().bytes[5]));
	SizeSink(static_cast<uint32>(sizeLink.GetMtu()));
	SizeSink(static_cast<uint32>(sizeLink.IsLinkUp()));
	SizeSink(static_cast<uint32>(sizeLink.SendFrame(std::span<const uint8>(sizeEchoRequestToA)) == ResultStatus::ok));
	SizeSink(SizeNowMs());
}
