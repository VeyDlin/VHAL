#pragma once
// The retained messages of the MQTT broker (MQTT 3.1.1 section 3.3.1.3). A store keeps the last retained message of each topic, and the broker
// reads them back when a client subscribes. A store is any type that satisfies the concept below. The check is at compile time: the broker calls
// the type's members by name, with no virtual call. A type that misses one of them, or returns another type from one, does not satisfy it.
//
// RetainedStore<S> has these members:
//   Store(topic, payload, quality)  keeps a message for the topic, or removes it, and returns ResultStatus. The store keeps its own copy of the
//                                   topic and the payload, so the arguments need not outlive the call. The rules are listed below.
//   GetCount() const                the number of messages held. Returns std::size_t.
//   Get(index) const                the message at index, for index below GetCount(). Returns RetainedMessage, whose views are into the store.
//   Clear()                         removes every message. Returns void.
//
// The rules of Store, one by one:
//   1. One message is kept per topic. A Store for a topic that has a message replaces it (MQTT-3.3.1-5).
//   2. An empty payload removes the topic's message and returns ok, whether or not there was one (MQTT-3.3.1-10). A zero-byte message is never
//      kept as a retained message (MQTT-3.3.1-11).
//   3. A new topic, when the store has no room for it, returns filled and keeps nothing. The message of an existing topic always has room,
//      since it replaces its own entry.
//   4. A topic or a payload larger than the store holds returns outOfRange and keeps nothing. This is checked first, so it also applies to an
//      empty payload with a topic that is too long to be kept.
//   5. A Store that fails removes the topic's older message as well, so no message is sent after a newer one for that topic was refused. The
//      spec allows the server to lose a QoS 0 message this way: the server MUST discard the older message, and it MAY discard the new one, and then
//      there is no retained message for the topic (MQTT-3.3.1-7). A QoS 1 message MUST be stored (MQTT-3.3.1-5), so a store that cannot keep it
//      breaks that rule. The store must be sized for the largest QoS 1 retained message that its publishers send.
//   6. The indices are dense. After a Store that removes a message, the messages are at indices 0 to GetCount() minus 1 with no hole, though a
//      message may move to another index. The broker walks that range.
//   7. The quality of a message is kept with it. The broker sends a message at the lower of that quality and the granted QoS.
//
// The views of Get are valid until the next Store or Clear. A store that keeps the views' bytes elsewhere must copy them on each call.
//
// A user's store is a class with these members, written the same way as MemoryRetainedStore.h. The broker holds the store by value and builds
// it with no argument, so the storage that the store uses is reached through a static object, not through a constructor argument:
//
//   class FlashRetainedStore {
//   public:
//       ResultStatus Store(std::string_view topic, std::span<const uint8> payload, QualityOfService quality) { ... }
//       std::size_t GetCount() const { ... }
//       RetainedMessage Get(std::size_t index) const { ... }
//       void Clear() { ... }
//   };
//
//   static_assert(Mqtt::RetainedStore<FlashRetainedStore>);
//
// The members are not virtual, so the type is used as a template argument and no base class is needed.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <span>
#include <string_view>


namespace Mqtt {


// A message of a store, as Get returns it. The views are valid until the store's next Store or Clear, as the rules above give.
struct RetainedMessage {
	std::string_view topic;
	std::span<const uint8> payload;
	QualityOfService quality = QualityOfService::AtMostOnce;
};


template <typename S>
concept RetainedStore = requires(S& store, const S& view, std::string_view topic, std::span<const uint8> payload, QualityOfService quality, std::size_t index) {
	{ store.Store(topic, payload, quality) } -> std::same_as<ResultStatus>;
	{ view.GetCount() } -> std::same_as<std::size_t>;
	{ view.Get(index) } -> std::same_as<RetainedMessage>;
	{ store.Clear() } -> std::same_as<void>;
};


// The store of a broker with no retained module, which is the default. It has no members, so the broker holds it at no cost, and the broker
// never calls it: a retained PUBLISH is routed as an ordinary one, and nothing is kept.
class NoRetainedStore {
};


}
