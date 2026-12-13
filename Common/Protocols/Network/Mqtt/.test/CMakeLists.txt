# Host tests of MQTT. Each test is described above its vhal_test. All run everywhere; none needs a socket.

vhal_declared(Test*.cpp
  TestData.cpp
  TestTopic.cpp
  TestTransport.cpp
  TestWebSocketTransport.cpp
  TestPacket.cpp
  TestConnectPacket.cpp
  TestVersion5Properties.cpp
  TestVersion5ConnectPackets.cpp
  TestVersion5PublishPackets.cpp
  TestVersion5SubscribePackets.cpp
  TestPublishPacket.cpp
  TestSubscribePacket.cpp
  TestPacketReceiver.cpp
  TestListener.cpp
  TestClient.cpp
  TestClientSubscribe.cpp
  TestClientQualityOfService.cpp
  TestClientExactlyOnce.cpp
  TestClientSessionStore.cpp
  TestClientResume.cpp
  TestClientEbdbSessionStore.cpp
  TestClientReconnect.cpp
  TestClientInstantiation.cpp
  TestClientVersion5Connect.cpp
  TestClientVersion5Publish.cpp
  TestClientVersion5TopicAlias.cpp
  TestClientVersion5NoTopicAlias.cpp
  TestBroker.cpp
  TestBrokerRoute.cpp
  TestRetainedStore.cpp
  TestBrokerRetained.cpp
  TestBrokerEbdbRetainedStore.cpp
  TestBrokerWill.cpp
  TestBrokerAuthentication.cpp
  TestBrokerQualityOfService.cpp
  TestBrokerExactlyOnce.cpp
  TestBrokerSessionStore.cpp
  TestBrokerSession.cpp
  TestBrokerSessionQueue.cpp
  TestBrokerSessionGuard.cpp
  TestBrokerEbdbSessionStore.cpp
  TestBrokerSubscriptionCap.cpp
  TestBrokerInstantiation.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Data.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Topic.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Transport.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SocketTransport.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/WebSocketTransport.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Packet.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/ConnectPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Version5/ReasonCode.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Version5/Properties.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Version5/ConnectPackets.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Version5/PublishPackets.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Version5/SubscribePackets.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/PublishPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SubscribePacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/PacketReceiver.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Listener.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SocketListener.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/ClientBuilder.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SubscriptionTable.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/ClientSessionStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/ConnectionSessionStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/MemorySessionStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/EbdbSessionStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Client.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/BrokerBuilder.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Broker.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/BrokerSubscriptions.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/RetainedStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/MemoryRetainedStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/EbdbRetainedStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/BrokerAuthentication.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/BrokerSessionStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/MemoryBrokerSessionStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/NoBrokerSessionStore.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/EbdbBrokerSessionStore.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The integers, the Variable Byte Integer table, the stream decoder, the UTF-8 string rules, and the Writer and Reader at every buffer
# and packet length.
vhal_test(TestData.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The Topic Name and Topic Filter rules and the matcher, with the examples of the spec.
vhal_test(TestTopic.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The transport concepts at compile time, and SocketTransport over the scripted socket shared in .test/include.
vhal_test(TestTransport.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The WebSocket transport over the scripted socket: the handshake request with the mqtt subprotocol and the path and scheme, the answers that
# select another subprotocol or none, Write as masked binary frames, Read as a stream (a message read in pieces, two packets in one frame, one
# packet over two frames, several messages queued, a full buffer), a text frame, a peer close, a timeout, Close, and Mqtt::Client over it, which
# connects, publishes and receives a PUBLISH.
vhal_test(TestWebSocketTransport.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The fixed header: the first byte of every type, the flags table, the Remaining Length boundaries and the Encode refusals.
vhal_test(TestPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# CONNECT, CONNACK, PINGREQ, PINGRESP and DISCONNECT: the byte-exact encodings, the round trips, the MUST rules of the connect flags and
# payload, the short and trailing bodies, and the refusals.
vhal_test(TestConnectPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The MQTT 5.0 property codec: each data type written and read byte for byte, the Variable Byte Integer at its boundaries and the forms
# that are refused, the validation of a property block by packet, the repeats, the cursors, the User Property view and the writer's refusals.
vhal_test(TestVersion5Properties.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The MQTT 5.0 CONNECT, CONNACK, DISCONNECT and AUTH packets: the full packets byte for byte and back, the short forms, each value rule with
# its status, the body cut at every length, the Encode refusals, the reason codes of each packet, and PINGREQ and PINGRESP.
vhal_test(TestVersion5ConnectPackets.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# PUBLISH and its four acknowledgements: the byte-exact encodings at each QoS, EncodeHead against Encode, the round trips, the MUST
# rules in Decode and Encode, the body cut at every length, and the refusals.
vhal_test(TestPublishPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK: the byte-exact examples of the spec, the decoded lists, the round trips, the MUST rules
# in Decode and Encode, the body cut at every length, and the refusals.
vhal_test(TestSubscribePacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The MQTT 5.0 PUBLISH and its four acknowledgements: the byte-exact PUBLISH with every field and EncodeHead, the empty topic with a Topic Alias,
# the rules of PUBLISH with each status, the body cut in its variable header, the short and full forms of the acknowledgements, their reason codes,
# the flags of PUBREL, and the refusals of Encode that write nothing.
vhal_test(TestVersion5PublishPackets.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The MQTT 5.0 SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK: the byte-exact SUBSCRIBE with every field, each Subscription Option byte, the rules of
# SUBSCRIBE and UNSUBSCRIBE with each status, the Shared Subscription filter and its share name, the empty payloads, the reason codes of SUBACK and
# UNSUBACK, the body cut in UNSUBACK, and the refusals of Encode that write nothing.
vhal_test(TestVersion5SubscribePackets.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The packet receiver over the fake transport: the split at every byte, the release of several packets, the size limit, the Remaining
# Length and fixed header refusals, the timeouts, the peer close, Reset, and a Receive while a packet is held.
vhal_test(TestPacketReceiver.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The Listener concept at compile time, SocketListener over a fake SocketListenerAdapter, and FakeListener on its own.
vhal_test(TestListener.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client core over FakeTransport and a fake clock: the CONNECT bytes for each option, the CONNACK codes and their statuses, the timeout
# and the wrong first packet, Connect while connected, Publish (also a payload over MaxPacketSize in two writes), incoming PUBLISH, QoS 1
# refused, the keep-alive at its time and not before, PINGRESP and a missing PINGRESP, the clock wrapping during a keep-alive wait,
# Disconnect, a peer close, a packet over MaxPacketSize, and the write timeout.
vhal_test(TestClient.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client's subscriptions over FakeTransport and the fake clock: the SUBSCRIBE and UNSUBSCRIBE bytes, the SUBACK codes and the wrong
# SUBACK, the timeout, a PUBLISH before the SUBACK, a repeated filter, a full table, the filter length and validity, the dispatch to
# overlapping filters and to the catch-all, a PUBLISH between UNSUBSCRIBE and UNSUBACK, the table cleared by Disconnect and a peer close,
# the reentrancy of handlers, the keep-alive during a long wait, and the size of a client without subscriptions.
vhal_test(TestClientSubscribe.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client's QoS 1 module over FakeTransport and a fake clock: the PUBLISH bytes and the identifier, the PUBACK and the delivery handler, a full
# window, a PUBACK for an unknown identifier, Flush (acknowledged and timed out), a close that reports every entry, the identifier that skips
# one in flight across the wrap, the SUBSCRIBE at QoS 1, the incoming QoS 1 PUBLISH with its PUBACK, the DUP flag, a Disconnect in a handler,
# an incoming QoS 2 PUBLISH, the qualities above the built one, and the size of a client without the module.
vhal_test(TestClientQualityOfService.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client's QoS 2 module over FakeTransport and a fake clock: the PUBLISH, PUBREL and PUBCOMP bytes and the delivery handler, the PUBREC for an
# unknown identifier, a PUBREC twice, a PUBCOMP before the PUBREC, a PUBACK for a QoS 2 entry, a PUBREC for a QoS 1 entry, a window of QoS 1 and
# QoS 2 completed out of order, a close that reports both states, Flush through PUBREC and PUBCOMP, the inbound dispatch once with PUBREC, a
# resend before the PUBREL, the PUBREL that frees an identifier, a PUBREL for an unknown identifier, a full inbound table, a Disconnect in a
# handler, the inbound table cleared by a close, the SUBSCRIBE at QoS 2, and the sizes against the QoS 1 client.
vhal_test(TestClientExactlyOnce.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client's session store: the ClientSessionStore concept at compile time with a type that misses each member, ConnectionSessionStore on its
# own (the order, the states, the full store, the inbound identifiers, Clear), the empty-class cases, and a client with a store of the test's
# own that records every call: one QoS 1 and one QoS 2 flow, outbound and inbound, with the call sequence and the bytes on the wire checked
# against a client with the default store.
vhal_test(TestClientSessionStore.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client's session resume over FakeTransport and a fake clock: MemorySessionStore on its own (the copies, the order after a removal, outOfRange,
# full and Clear), a QoS 1 and a QoS 2 PUBLISH resent after a peer close with DUP and in their order, Session Present 0 reported and cleared, a
# Clean Session 1 Connect that discards the kept session, the subscriptions kept across a Clean Session 0 close and cleared by Clean Session 1, a
# SUBSCRIBE that got no SUBACK, Disconnect with Clean Session 0, the default store with Clean Session 0, the inbound QoS 2 identifiers across a
# reconnect, a write that fails during the resend, the identifiers after the wrap, and the size against the default store.
vhal_test(TestClientResume.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client's EBDB session store (EbdbSessionStore.h) over an EBDB database on the fault-injecting file system: the concept at compile time, every
# change persisted and reloaded by a second store, nothing written before Load, the reboot resume of a QoS 1 and a QoS 2 PUBLISH (the database is
# closed and opened again, and both are resent with DUP 1 in order), the identity check after the reboot, a failed AddOutbound that leaves the RAM
# store as it was, a failed SetOutboundState that sets the persistence status, Clear keeping the identity, and a payload over the bound.
vhal_test(TestClientEbdbSessionStore.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common/Utilities/Database/EBDB/.test")

# The client's reconnect module over FakeTransport and the simulated clock: the first attempt at the initial delay and no sooner, failed attempts
# doubling to the maximum and staying there, a success that resets the delay, Disconnect that stops it, a caller's Connect that resets it, a Poll that
# waits no longer than the next attempt, the resubscribe after a Clean Session 1 loss (bytes checked), no resubscribe with Session Present 1, a 0x80
# that frees its slot, the order of the connection events and a handler that publishes, the clock wrapping past 2^32 during the wait, a QoS 1 entry
# that a store keeps and the reconnect resends, and the size with the module off and on.
vhal_test(TestClientReconnect.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The MQTT 5.0 client over FakeTransport and the simulated clock: the CONNECT byte for byte with every property and the Will Properties, the defaults,
# each CONNACK property that is honored and the spec defaults without them, a CONNACK refusal, the Assigned Client Identifier used by the reconnect
# and one too long for the buffer, a server DISCONNECT, the client's DISCONNECT in both forms and a refused reason, the Receive Maximum exceeded, a
# packet too large and a malformed packet of the server, the QoS 1 and QoS 2 failure codes, the SUBACK codes, the session expiry of 0 and above 0,
# the basic QoS 0, 1 and 2 flows, and the server's limits on what the client sends.
vhal_test(TestClientVersion5Connect.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The MQTT 5.0 client's PUBLISH and SUBSCRIBE with properties over FakeTransport and the simulated clock: the PUBLISH properties at QoS 0, 1 and 2 byte
# for byte, the refusals that send nothing, the resend after a reconnect with the properties kept (QoS 1 and QoS 2, MemorySessionStore), the inbound
# PUBLISH with every property in order and its malformed properties, the SUBSCRIBE options byte for byte and their refusals, the resubscribe after a
# reconnect with the options, and the UNSUBACK reason codes.
vhal_test(TestClientVersion5Publish.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The MQTT 5.0 client's Topic Aliases (TopicAliases()) over FakeTransport and the simulated clock: the CONNECT with the Topic Alias Maximum, and without it
# when the module is off; the inbound aliases, a topic that sets one, an empty topic that uses one, an unknown alias (0x82), an alias of 0 or above the
# maximum (0x94), a topic longer than the table (0x97), and the table cleared on a reconnect; the outbound policy, define then use, the least recently
# used redefinition, the server's maximum as the cap and zero as none, a long topic, QoS 1, a PUBLISH that does not fit the server's packet size, and the
# resend after a reconnect with the full topic.
vhal_test(TestClientVersion5TopicAlias.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# A 5.0 client built without TopicAliases() sends no Topic Alias Maximum, so a PUBLISH from the server with a Topic Alias (even 0) is a Protocol Error:
# DISCONNECT 0x94, and a PUBLISH without one is still delivered.
vhal_test(TestClientVersion5NoTopicAlias.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The client's explicit instantiation, template class Mqtt::Client<build>, for every module off, each module on alone (subscriptions, QoS 1,
# QoS 2, the session store with QoS 1, reconnect) and everything on. The file must compile for each one; the check constructs the client with
# every module off. The builders are named variables, so their lambdas are compiled even at -O0, and the Require calls in them then reach
# CompileTimeError, which is declared and never defined (Utilities/CompileTime/Require.h). At -O1 those calls fold away and nothing links to it.
# The checks are compile-time checks, so the level changes only the code the test links, not what it proves.
vhal_test(TestClientInstantiation.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -O1)

# The broker core over FakeListener and a fake clock: the accept limit, the CONNACK codes and the CONNECT rules (level 3, the empty and the long
# identifiers, the assigned identifiers, the takeover, a first or second packet that is wrong), the connect timeout, the keep-alive at 1.5 times
# its Keep Alive and not before, PINGREQ, DISCONNECT, a peer close, a malformed and an oversize packet, a freed slot, Poll(0), the idle wait as
# the timeout of Accept and Read, the clock wrapping during a keep-alive, the statistics, Close(), and the write and read errors.
vhal_test(TestBroker.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's routing over FakeListener and a fake clock with several clients: SUBSCRIBE return codes in order, a full pool, a filter
# replaced, UNSUBSCRIBE, overlapping subscribers at one copy each, the publisher's own topic, the $ rule, RETAIN 0, QoS 1 in, QoS 2 closing,
# an invalid Topic Name, the largest payload that fits, a failed write, the publisher closed by its own routing, freed entries, the message
# handler, the application's Publish, a handler that publishes or polls, the statistics, and a broker with no subscriptions.
vhal_test(TestBrokerRoute.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The retained store: the RetainedStore concept at compile time with a type that misses each member, MemoryRetainedStore with a store, a
# replace and a delete that keep the indices dense, a full store, a topic and a payload one byte too large, Clear, and the views after a replace.
vhal_test(TestRetainedStore.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's retained messages over FakeListener and a fake clock with a RAM store: a retained PUBLISH stored and sent to a later subscriber
# with RETAIN 1 (bytes checked), an established subscriber with RETAIN 0, an empty payload that deletes and is still routed, a wildcard, $SYS
# that # does not get, a refused filter, a replaced subscription, a full store that routes and counts the miss, a message larger than
# MaxPacketSize that is skipped, the application's Publish with retain, the statistics, a broker without a store, and the size of that broker.
vhal_test(TestBrokerRetained.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's EBDB retained store (EbdbRetainedStore.h) over an EBDB database on the fault-injecting file system: the concept at compile time and a
# store that is not default-constructible, every change persisted and reloaded by a second store, the order after a Load, nothing written before Load,
# the reboot of a broker with it (a retained QoS 1 PUBLISH is sent after a SUBSCRIBE at QoS 1 and at QoS 0, bytes checked), failed writes that leave
# RAM as it was and set the persistence status, and a topic over the key limit or a payload over the bound that gets outOfRange.
vhal_test(TestBrokerEbdbRetainedStore.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common/Utilities/Database/EBDB/.test")

# The broker's will messages over FakeListener and a fake clock with a RAM store: a will published on a peer close, a keep-alive timeout, a protocol
# error and a takeover (bytes checked), no will after DISCONNECT or on Close, a retained will stored with its QoS, the handler's client identifier,
# an invalid will topic with no CONNACK, a will too large with CONNACK 0x03, a will closed during routing that goes out after it, a chain of two
# wills, the pending slots that hold their wills, the three counters, and a broker without Will() that accepts and ignores a will, with its size.
vhal_test(TestBrokerWill.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's authentication and authorization over FakeListener and a fake clock: the concepts at compile time, StaticCredentials for each login
# case, TopicPrefixAuthorizer with its wildcard filters, a refused CONNECT with CONNACK 4 and 5 and its close, a refused client that does not take
# over, a SUBSCRIBE with granted and refused filters, a refused PUBLISH that is acknowledged and dropped, the will refused at CONNECT and an allowed
# will published, the application's Publish not checked, the statistics, and a broker with the policies off with its size.
vhal_test(TestBrokerAuthentication.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's outbound QoS 1 module over FakeListener and a fake clock: the SUBACK grants, a message at the lower of its QoS and the grant, one copy
# at the highest grant, the PUBACK that frees an identifier and the one that closes, a full window that skips only its subscriber, the identifiers
# across the wrap, a close that clears the table, a retained and a will message at QoS 1, the application's Publish with its cap, and the module off
# with its size and its PUBACK that closes.
vhal_test(TestBrokerQualityOfService.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's QoS 2 module over FakeListener and a fake clock: an inbound PUBLISH routed once and answered with PUBREC, a resend that is answered and not
# routed, PUBREL answered with PUBCOMP and freeing its identifier, a full inbound table that closes, the outbound flow to a subscriber granted 2 with
# its PUBREL and PUBCOMP, a grant of 1 that sends at QoS 1, the protocol errors of the outbound flow, a mixed window, a retained and a will message at
# QoS 2, a refused publish that is answered and not routed, a close that clears both tables, the statistics, and the sizes with and without the modules.
vhal_test(TestBrokerExactlyOnce.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's session store on its own: the BrokerSessionStore concept at compile time with a type that misses each member, NoBrokerSessionStore,
# and MemoryBrokerSessionStore with Find, Create and Discard, a full store, the subscriptions (replace, remove, full, and the order of the visits),
# the held QoS 2 identifiers (hold, release, full), and a handle that is reused only after its Discard, the messages (add and their order, the sent
# states by identifier, remove with its bytes, full by count and by bytes, outOfRange, Discard), the visit of the sessions in use, and the sizes.
vhal_test(TestBrokerSessionStore.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's session store over FakeListener and a fake clock: the CONNECT matrix with each CONNACK byte, a Clean Session 0 subscription kept across a
# reconnect and the same with Clean Session 1, an UNSUBSCRIBE that removes the stored filter, a QoS 2 identifier held across a reconnect, a Clean Session 0
# takeover that resumes the session, the refusals of a full store and of a full pool with the session kept, a broker without a store, and the empty
# identifier, with the statistics and the sizes.
vhal_test(TestBrokerSession.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The messages of a kept session over FakeListener and a fake clock: an offline subscriber's queue delivered in order on the resume, the resend with DUP
# of an in-flight QoS 1 and QoS 2 message, and the PUBREL of a QoS 2 message after its PUBREC, the window of two with the queue and the PUBACK that sends
# the next, the Clean Session 1 skip-and-count, the QoS 0 and grant 0 that are not stored, the full store for an offline and an online session, the discard
# of the queue, a will queued for an offline session, and the refusal of a resume with more in flight than the window.
vhal_test(TestBrokerSessionQueue.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The builders: a snippet per compile-time error of ClientBuilder, BrokerBuilder and Subscribe without a table.
# The restore check and the session expiry of the broker's session store: a refused stored filter is not restored, is removed and is counted, the expiry at
# its time and not before with Create and the Poll scan, a connected session never expires, a resume restarts the idle time, and the clock wraps past 2^32
# during the wait, with the sizes of the brokers with the module off.
vhal_test(TestBrokerSessionGuard.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's session store on EBDB (EbdbBrokerSessionStore.h) over an EBDB database on the fault-injecting file system: the concept at compile time, every
# change persisted and reloaded by a second store (sessions, subscriptions, held identifiers, messages in order, last-seen times), a reboot that resumes
# a Clean Session 0 subscriber with its subscription and its queued messages in order and Session Present 1, a reboot that resends a PUBREL for a QoS 2
# message that waits for its PUBCOMP, a failed create that leaves no session, a failed message add that leaves RAM as it was, a failed state change that
# sets the persistence status, a key over the database's limit and a record over its value limit, both outOfRange, and nothing written before Load.
vhal_test(TestBrokerEbdbSessionStore.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common/Utilities/Database/EBDB/.test")

# The per-client cap on the broker's subscription pool over FakeListener and a fake clock: a SUBSCRIBE over the cap gets 0x80 for its extra filter, an
# identical filter replaces at the cap, an UNSUBSCRIBE frees room, each client reaches its own cap, one client at its cap does not fail another's SUBSCRIBE
# or restore with GuaranteeRestore(), a stored session over the cap is refused with CONNACK 0x03 and kept, a restore within the cap counts its entries, and
# a broker without the cap has no cap counter.
vhal_test(TestBrokerSubscriptionCap.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The broker's explicit instantiation, template class Mqtt::Broker<build>, for every module off, each module on alone (the retained store, the will, QoS 1,
# QoS 2, the authenticator, the authenticator with the authorizer, the session store, the session store with the session expiry) and everything on. The
# file must compile for each one; the check constructs the broker with every module off. The builders are named variables, so their lambdas are compiled
# even at -O0, and the Require calls in them then reach CompileTimeError, which is declared and never defined (Utilities/CompileTime/Require.h). At -O1
# those calls fold away and nothing links to it. The checks are compile-time checks, so the level changes only the code the test links, not what it proves.
vhal_test(TestBrokerInstantiation.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -O1)

vhal_fail(BuilderErrors INCLUDES
  "${VHAL_ROOT}/Common"
  "${VHAL_TEST_DIR}/shim"
  "${VHAL_ROOT}/Periphery")

# The wiki snippet check of the MQTT overview page: every C++ block compiles as its own translation unit.
vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/Mqtt/README.md)

# The wiki snippet check of the transports page: the socket wrappers, and a user's transport with its static_assert.
vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/Mqtt/Transports.md)

# The wiki snippet check of the packets page: the PUBLISH round trip and the packet receiver.
vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/Mqtt/Packets.md)

# The wiki snippet check of the client page: the builder chain, and a complete client that subscribes, publishes and polls.
vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/Mqtt/Client.md)

# The wiki snippet check of the broker page: the builder chain, and a complete broker over the socket listener that polls and publishes.
vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/Mqtt/Broker.md)

# The size rows of the client and the broker, on the Cortex-M4 and the Cortex-M0+, at -Os: each row is a program over the fake transport or the
# fake listener, minus its baseline with no MQTT. A module that is off is the core row of its kind. The limits are the measured costs, and the
# script fails when a row grows past one, or when a row links abort or an exception (__throw_*).
vhal_size(size/Size.cmake FORBID abort "__throw_*")
