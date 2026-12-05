// expect: a send on a chain with an address block names its peer: pass the AddressMeta that holds the peer
#include <Drivers/Interface/VUB/Outbox.h>
#include <array>
#include <span>


ResultStatus SnippetSend(void*, std::span<const uint8>, const VUB::AddressMeta&) {
	return ResultStatus::ok;
}


// The outbox of an addressed layer sends without a meta: the send names no peer, so it is refused at compile time.
void SnippetUse() {
	VUB::OutboxOf<VUB::AddressMeta> outbox(nullptr, &SnippetSend, nullptr, nullptr);
	const std::array<uint8, 1> packet{0x01};
	(void)outbox.Send(packet);
}
