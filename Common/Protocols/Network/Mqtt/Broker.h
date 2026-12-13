#pragma once
// The MQTT broker core, for MQTT 3.1.1 (sections 3.1, 3.2, 3.3, 3.8 to 3.14, 4.3, and the rules of 3.1.4 and 4.8 that they use). It accepts
// connections, runs the CONNECT handshake, serves the keep-alive, answers PINGREQ, closes on DISCONNECT, takes SUBSCRIBE and UNSUBSCRIBE
// into one subscription pool, and routes PUBLISH at QoS 0 to the matching clients, and at QoS 1 and QoS 2 too when QualityOfService() chooses them
// (the QoS 1 and QoS 2 modules, see Quality of service below). With AtLeastOnce, a QoS 2 PUBLISH from a client closes the connection (see
// HandlePublish). The subscriptions are described at HandleSubscribe, the routing at RouteMessage, and the application's side at Publish and
// SetMessageHandler.
//
// The broker is built by BrokerBuilder, as Broker<+[] { return Mqtt::BrokerBuilder().Listener<L>().Clock<&fn>().MaxClients(4U); }>. Nothing
// is allocated and no exception is thrown. The broker has one slot per client: the connection, a PacketReceiver of MaxPacketSize bytes, the
// state, the Client Identifier in fixed storage, the Keep Alive and the times of the accept and of the last packet. All slots share one
// send buffer, since one task drives the broker. The broker is not thread-safe, and it has no task of its own: one task calls Poll. With the
// QoS 2 module, each slot also has the inbound table of QoS 2 identifiers, and its outbound entries have a state (see Quality of service).
//
// The listener is the Mqtt::Listener concept of Listener.h, and the connections are the Mqtt::Connection concept of Transport.h. Every
// call goes through the type's own members, with no virtual call. The destructor does not close the connections: call Close() first.
//
// Poll(timeoutMs) runs passes until timeoutMs has passed on the clock. Each pass does this, in order:
//   1. Accept. When a slot is free, the listener's Accept is called once, with the idle wait below. With every slot taken, Accept is not
//      called. A connection that comes is put in a free slot, in the state "waiting for CONNECT", and its accept time is kept.
//   2. Receive. Each occupied slot is read once with timeout 0 (PacketReceiver, one read at most). A complete packet is handled (below),
//      and then released. With no free slot, the first occupied slot's Receive takes the idle wait instead, so the first read waits.
//   3. Timers. A slot still waiting for CONNECT past ConnectTimeout is closed. A connected slot whose keep-alive has run out is closed.
//   4. The pass reports whether it handled anything (a connection, a packet, or a close). An idle pass sets the next pass to wait:
//      its Accept (or its first Receive, when no slot is free) waits min(time left, IdleWait) ms. So an idle broker waits on its listener
//      or connection rather than spinning. A busy pass waits for nothing. The first pass of each Poll waits only when the previous pass
//      was idle, so Poll(0) makes exactly one pass and does not wait.
//   Poll returns ok when timeoutMs has passed. A listener error other than timeout and busy (for example noConnection, when the listener is
//   closed) is returned at the end of the pass that saw it. Errors of one client are never returned: they close that client's connection.
//
// The CONNECT handshake (MQTT 3.1.1 section 3.1, and 3.1.4 for the order of the checks). The first packet of a connection must be CONNECT:
//   - Any other first packet closes the connection with no CONNACK (MQTT-3.1.0-1, section 4.8).
//   - A malformed CONNECT, a wrong protocol name, or a reserved flag closes the connection with no CONNACK (MQTT-3.1.4-1, section 4.8).
//   - A protocol level other than 4 is answered with CONNACK 0x01 and the connection is closed (MQTT-3.1.2-2).
//   - An empty Client Identifier with Clean Session 0 is answered with CONNACK 0x02 and the connection is closed (MQTT-3.1.3-8).
//   - An empty Client Identifier with Clean Session 1 gets an identifier assigned by the broker (MQTT-3.1.3-6, MQTT-3.1.3-7). The scheme is
//     given at AssignIdentifier. The new client is then served as if it had sent that identifier.
//   - A Client Identifier longer than MaxClientIdentifierLength is answered with CONNACK 0x02 and the connection is closed (MQTT-3.1.3-9).
//     The default of 23 bytes is the minimum a server MUST allow (MQTT-3.1.3-5), and the builder refuses a smaller maximum.
//   - A Client Identifier that the client chose and that begins with "auto-" (assignedIdentifierPrefix) is answered with CONNACK 0x02 and the
//     connection is closed (MQTT-3.1.3-9). The server MUST allow only identifiers of letters and digits (MQTT-3.1.3-5), and the hyphen puts
//     these outside that set, so refusing them is allowed. The assigned identifiers are the broker's own namespace.
//     An empty identifier still gets an assigned one, as below.
//   - A CONNECT whose identifier is already held by a connected client closes that client's connection first, then the new one is
//     accepted (MQTT-3.1.4-2). The closed client gets no packet. The takeover is not counted in Statistics.
//   - A valid CONNECT is answered with CONNACK 0x00 (MQTT-3.1.4-4). Session Present is 0 unless a session store keeps the session (see Sessions).
//   - A second CONNECT on a connected client is a protocol violation, and the connection is closed (MQTT-3.1.0-2).
//   - With Authenticator<T>(), the policy checks the CONNECT after the identifier rules and before the takeover (section 3.1.4, step 3). Its
//     refusal is answered with CONNACK 0x04 or 0x05, and the connection is closed. The refused client takes over nothing (see Authentication
//     below). Without it, every user name and password is accepted, as before the module was built.
//   - A will is parsed, so a malformed one is refused. With Will() it is kept and published (see Will messages below). Without Will() it is
//     ignored, so no will is published, and section 3.1.2.5 is not met. The module is off by default.
//
// Session Present (section 3.2.2.2) is 0 for every accepted connection without a session store, which is the default: the server has no stored
// session state to report, so MQTT-3.2.2-2 and MQTT-3.2.2-3 are not met by a value of 1. With a store that keeps sessions it is set as Sessions
// below describes. The client rule MQTT-3.2.2-1 is checked by the client, which refuses Session Present with Clean Session 1.
//
// The identifier that is assigned (AssignIdentifier): the text "auto-" followed by the decimal number of a counter that starts at 1 and is
// increased by one for each try. A try whose text is the identifier of a connected client is skipped, and the next number is tried. The
// counter is deterministic and uses no randomness. Two clients with a zero-byte identifier therefore get "auto-1" and "auto-2", and they
// are unique among the connected clients. A client cannot choose an identifier that begins with "auto-" (see the CONNECT rules above), so the
// assigned text is never a client's own choice, and a connection can take over no client that holds an assigned identifier.
// The text is at most 15 bytes ("auto-" and ten digits), within the 23-byte minimum.
//
// The keep-alive (MQTT 3.1.2.10). A Keep Alive of K seconds, with K above 0, closes the connection when no packet has arrived for 1.5 times
// K seconds (MQTT-3.1.2-24). The time is measured from the last complete packet received, and a PINGREQ counts as one. A Keep Alive of 0
// turns the keep-alive off, so the connection is not closed for inactivity. A PINGREQ is answered with a PINGRESP (section 3.12.4).
// A DISCONNECT (section 3.14.4) closes the connection, and nothing is sent. A DISCONNECT with a malformed body is a protocol error.
//
// The connect timeout (section 3.1.4, step 1). A connection that has not sent CONNECT within ConnectTimeout is closed. The spec says
// "a reasonable amount of time" and gives no number, so the default of 10 seconds is the broker's choice.
//
// Packets a server must never receive close the connection (section 4.8, MQTT-4.8.0-1). These are CONNECT after the first packet, CONNACK,
// PINGRESP, SUBACK and UNSUBACK. Their direction is server to client in the table of section 2.2.1 (Table 2.1). The packets a client may
// send and that this part handles are PUBLISH (HandlePublish), SUBSCRIBE and UNSUBSCRIBE. The acknowledgements PUBACK, PUBREC, PUBREL and
// PUBCOMP answer a PUBLISH that the server sent at QoS 1 or 2, or, for PUBREL, a PUBREC that the server sent. Without the QoS 1 module the
// server sends none, so each one closes the connection (section 4.8). With it, PUBACK is taken (HandlePublishAcknowledgement). With the QoS 2
// module, PUBREC and PUBCOMP answer the server's QoS 2 messages, and PUBREL is answered with PUBCOMP (HandlePublishReceived, HandlePublishComplete
// and HandlePublishRelease). Without it, the other three close the connection.
//
// Errors close the connection of the client that caused them, and the other clients stay connected. These close it: a malformed packet
// (decoder error, or a fixed header that the flags table refuses), a packet larger than MaxPacketSize (PacketReceiver, outOfRange), a read
// error, a peer close (noConnection), a write error or write timeout, and a timer that has run out. Each close is counted in Statistics.
//
// Authentication and authorization (MQTT 3.1.1 sections 3.1.4, 3.2.2.3, 3.3.5, 3.9.3 and 5.4). The policies are the concepts of
// BrokerAuthentication.h, and the rules of each are written there. The broker's part is this:
//   - A CONNECT that the authenticator refuses gets CONNACK 0x04 or 0x05, and the connection is closed. The check comes after the identifier rules
//     and before the takeover, so the refused client does not close the connection of a client that holds its identifier. A will whose topic the
//     authorizer refuses for the client is refused the same way, with CONNACK 0x05, when the CONNECT is checked (section 3.1.4, step 3).
//   - A PUBLISH from a client that the authorizer refuses is acknowledged as usual: a QoS 1 message gets its PUBACK, and a QoS 2 message gets its
//     PUBREC and then its PUBCOMP (MQTT-3.3.5-2 allows this). Then it is dropped. It is not routed, not stored as a retained message (so an empty
//     payload does not delete the topic's message either), and not given to the handler. It is not counted in messagesReceived. A refused QoS 2
//     identifier is still kept in the inbound table, so that a resend of it is not routed either (see Quality of service).
//   - Each filter of a SUBSCRIBE that the authorizer refuses gets 0x80 (section 3.9.3), and the other filters are handled as usual. A filter that the
//     policy refuses is not counted in subscribeRefusals. Its retained messages are sent only when the client holds an entry for it, so a refused
//     filter gets none when it has no earlier grant (see GrantSubscription).
//   - The application's Publish is not checked, since the application is trusted.
// Statistics (GetStatistics) counts each outcome once, and the messages and subscriptions besides:
//   accepted                    a CONNECT that got CONNACK 0x00
//   refused                     a CONNECT that got a non-zero CONNACK, and was closed
//   closedByProtocolError       a protocol violation, a malformed or oversize packet, a PUBACK that is not in flight, or a packet that the broker does not take
//   closedByTimeout             the connect timeout, or the keep-alive timeout
//   closedByPeer                the peer closed the connection (noConnection on read)
//   closedByTransportError      a read error other than the above, or a write that failed
//   closedByQualityOfServiceTwo a PUBLISH at QoS 2 without the QoS 2 module. With the module it counts nothing, since a QoS 2 PUBLISH is taken
//   messagesReceived            a PUBLISH from a client that was accepted, and routed
//   messagesDelivered           one message written to one subscriber in full (the publisher counts too, when it matches)
//   subscribeRefusals           one Topic Filter of a SUBSCRIBE that got 0x80 for being invalid, too long, or without a free entry
// With Subscriptions() and a perClient above 0, also:
//   subscribeCapRefusals        one Topic Filter of a SUBSCRIBE that got 0x80 because its client was at the per-client cap (not in subscribeRefusals)
// With a store (RetainedStatistics), also:
//   retainedStored              a retained message kept, new or replacing an older one of its topic
//   retainedDeleted             a retained message removed by an empty payload
//   retainedStoreMisses         a retained message the store refused (filled, outOfRange)
//   retainedSent                a retained message written to a subscriber in full
//   retainedSkipped             a retained message too large for MaxPacketSize, not sent
// With Will(), also:
//   willsPublished              a will that was published (see Will messages)
//   willsDiscarded              a will that a DISCONNECT discarded
//   willsRefused                a CONNECT whose will was too large for the slot, answered with CONNACK 0x03 (it is also in refused)
// With Authenticator(), also:
//   authenticationRefusals      a CONNECT that the authenticator refused (it is also in refused)
// With Authorizer(), also:
//   subscribePolicyRefusals     one Topic Filter of a SUBSCRIBE that the authorizer refused, got 0x80 (not in subscribeRefusals)
//   publishPolicyDrops          a PUBLISH from a client that the authorizer refused, acknowledged and dropped
//   willPolicyRefusals          a CONNECT whose will topic the authorizer refused, answered with CONNACK 0x05 (it is also in refused)
// With a session store that keeps sessions (Sessions), also:
//   sessionsResumed             a CONNECT with Clean Session 0 whose stored session was restored, answered with Session Present 1
//   sessionsCreated             a CONNECT with Clean Session 0 that created an empty session
//   sessionsDiscarded           a stored session that a CONNECT with Clean Session 1 discarded
//   sessionsRefused             a CONNECT whose stored session could not be restored, or could not be created, answered with CONNACK 0x03 (it is also in refused)
//   messagesQueuedOffline       a message queued in the store for an offline session (a message at QoS 1 or QoS 2 with a grant above 0)
//   messagesResent              a PUBLISH resent after a reconnect with DUP 1, from the messages of the store (MQTT-4.4.0-1)
//   messagesDroppedStoreFull    a message that the store of a session refused as full: it is dropped for an offline session, and not sent to an online one
// With QualityOfService() at AtLeastOnce or ExactlyOnce, also:
//   messagesSentAtQualityOne    a message written at QoS 1 to a subscriber, forwarded or retained (it is also in messagesDelivered or retainedSent)
//   acknowledgementsReceived    a PUBACK from a client that freed an identifier in flight
//   messagesWindowFull          a message not sent to a subscriber whose window of messages in flight was full (not counted as delivered)
// With QualityOfService() at ExactlyOnce, also:
//   messagesSentAtQualityTwo         a message written at QoS 2 to a subscriber, forwarded or retained (it is also in messagesDelivered or retainedSent)
//   pubcompsReceived                 a PUBCOMP from a client that freed an identifier in flight
//   messagesAcceptedAtQualityTwo     a QoS 2 PUBLISH from a client that was accepted and routed, once, with its identifier new (it is also in messagesReceived)
//   duplicatesNotRouted              a QoS 2 PUBLISH from a client whose identifier was in the inbound table, answered with PUBREC and not routed
//   closedByInboundFull              a connection closed because its inbound table of QoS 2 identifiers was full (no other close count includes it)
// A DISCONNECT, the takeover of a duplicate identifier and Close() are not errors, and are not counted, except that a DISCONNECT counts
// willsDiscarded when it discards a will.
//
// Subscriptions (MQTT 3.1.1 sections 3.8, 3.9, 3.10 and 3.11). The pool (BrokerSubscriptions.h) holds the subscriptions of all the clients,
// with the slot that owns each one. A SUBSCRIBE is handled as a sequence of single subscriptions, with one SUBACK (MQTT-3.8.4-4): each
// Topic Filter in order gets one return code, in the same order (MQTT-3.9.3-1). Each code is 0x00 (granted at QoS 0) or 0x80 (failure).
// A filter gets 0x80 when Topic::IsValidFilter refuses it, when it is longer than the Subscriptions() maxFilterLength, or when the pool has no
// free entry (section 3.8.4 permits a failure code for a subscription, MQTT-3.8.4-5). A filter that is identical to one the same client
// already holds replaces that entry, with the QoS granted now (MQTT-3.8.4-3). Each granted filter gets the lower of its Requested QoS and
// the built QoS (MQTT 3.8.4 and 3.9.3, see GrantSubscription), so QoS 0 without the QoS module. The SUBACK carries
// the packet identifier of the SUBSCRIBE (MQTT-3.8.4-2).
// The per-client cap, with Subscriptions(count, maxFilterLength, perClient) above 0. A slot holds at most perClient entries of the pool. A new filter
// that would take the slot over the cap gets 0x80 (MQTT-3.8.4-5), counted in subscribeCapRefusals. A filter identical to one the slot holds replaces
// it, so it does not count against the cap (MQTT-3.8.4-3). A Clean Session 0 restore with more filters than the cap fails with CONNACK 0x03, and the
// session is kept, as for a full pool (Sessions). The count is the number of the slot's entries in the pool (CountEntries), which needs no RAM.
// Without the cap nothing is counted. The guarantee, GuaranteeRestore(), is a build-time check and changes nothing at run time: when maxClients times
// perClient is at most count, a SUBSCRIBE within the cap and a restore within the cap never fail because the pool is full. The reason is that each
// slot holds at most perClient entries, that a slot's entries are freed by its close (CloseSlot), and that an offline session lives only in the store.
// So the slots that hold entries, the connected ones and the one in its CONNECT, are at most maxClients, and the other slots hold at most
// (maxClients - 1) times perClient, which leaves perClient free. A store that refuses a grant still gives 0x80 (Sessions), as before.
// An UNSUBSCRIBE removes the entries of its client whose filter is equal to each Topic Filter, character by character (MQTT-3.10.4-1), and
// answers with an UNSUBACK that has the same packet identifier even when nothing matched (MQTT-3.10.4-4, MQTT-3.10.4-5). A Topic Filter
// of an UNSUBSCRIBE is decoded by the strict Decode, so an invalid one is a malformed packet and closes the connection.
// A slot that closes frees its entries (RemoveSlot). Without a session store, a Clean Session 0 connection has no stored session, so its
// subscriptions live only while it is connected. With a store that keeps sessions, they are kept for the next connection (Sessions below).
//
// Routing (MQTT 3.1.1 sections 3.3 and 4.3). A PUBLISH from a client is checked by Decode (MQTT-3.3.2-2 and MQTT-4.7.3-1: a Topic Name
// with no wildcard and not empty, otherwise a protocolError that closes the connection). A QoS 0 message is routed. A QoS 1 message is
// acknowledged with PUBACK, carrying its packet identifier (section 4.3.2, MQTT-4.3.2-2), and then routed: once the PUBACK is written, the
// server has taken ownership of the message. A QoS 2 message is handled by HandleExactlyOncePublish when the QoS 2 module is built (section
// 4.3.3). Without it, it closes the connection and is counted (closedByQualityOfServiceTwo).
// Each subscriber gets the message at the lower of its QoS and the QoS granted to it (MQTT-3.8.4-6, see Quality of service below). A forwarded
// message always has RETAIN 0 (MQTT-3.3.1-9).
//
// Retained messages (MQTT 3.1.1 section 3.3.1.3), when the builder has Retained<Store>(). A PUBLISH with RETAIN 1 is kept in the store, and it
// replaces the older message of its topic (MQTT-3.3.1-5). An empty payload removes that message, and the PUBLISH is still routed
// (MQTT-3.3.1-10 and MQTT-3.3.1-11). The store is filled before the handler is called. When a SUBSCRIBE is answered, each granted filter gets
// the stored messages that match it, after its SUBACK, with RETAIN 1, at the lower of each message's QoS and the grant (MQTT-3.3.1-6,
// MQTT-3.3.1-8, MQTT-3.8.4-3). A refused filter gets none.
// A store that refuses a message counts it as a store miss (RetainedStore.h). A message that does not fit MaxPacketSize is skipped and counted.
// Without a store, the RETAIN flag is ignored, and a retained message is routed as an ordinary one.
//
// Will messages (MQTT 3.1.1 sections 3.1.2.5 to 3.1.2.7, 3.1.3.2, 3.1.3.3 and 3.14.4), when the builder has Will(). A CONNECT with the Will Flag
// copies its will into the slot once the CONNACK 0x00 is written: the topic, the payload, the QoS and the retain flag. A will topic that is not a
// Topic Name is refused by Decode, which closes the connection with no CONNACK (MQTT-3.1.3-10, MQTT-4.7.1-1 and MQTT-4.7.3-1: no wildcard, at least
// one character). A will whose topic or payload is larger than the slot's storage is answered with CONNACK 0x03 (Server unavailable), and the
// connection is closed and counted in willsRefused as well. Section 3.2.2.3 has no code for a will that is too large, so 0x03 is the closest one.
// The will is published when the connection closes for any reason except a DISCONNECT (MQTT-3.1.2-8). The list of section 3.1.2.5 gives the
// I/O error, the keep-alive failure, a close without DISCONNECT and a protocol error, and a takeover is one more case, since MQTT-3.1.4-2 closes
// the old connection. So a peer close, a read or write error, the keep-alive timeout, a protocol error, an oversize packet and a takeover publish
// the will. A DISCONNECT discards it without publishing (MQTT-3.1.2-10 and MQTT-3.14.4-3), and counts willsDiscarded. Close() publishes no will:
// section 3.1.2.5 allows a server to defer wills at shutdown, and the spec's list does not name a shutdown, so this broker drops them (a choice).
// A slot that never completed its CONNECT has no will.
// A will is published as a PUBLISH from the client's identifier. It is stored when its RETAIN flag is set and the retained module is on
// (MQTT-3.1.2-17), the handler sees it, and it is routed with RETAIN 0 at the lower of its QoS and each grant (see Quality of service). Its QoS is kept in the Message the handler gets. The closed
// client does not get it, since its slot is no longer connected.
//
// Reentrancy of wills. A will is never published inside routing or inside a handler. A close during routing (a failed write, for example) leaves
// the closed client's will in its slot, in SlotState::willPending. Such a slot holds no connection, but it keeps its identifier and its will, and
// it is not free, so no connection takes it before the will is published. PublishPendingWills publishes the waiting wills at these safe points:
// after each slot's receive, once that packet is released (no buffer is held any more); at the end of the timers of a pass; and after Publish,
// when Publish is not called from the handler. Each will that is published may close other slots, whose wills then wait, and PublishPendingWills
// repeats until none waits. It terminates: a slot becomes willPending only from connected, and only the receive step makes a connection, so no
// connection is made during the repeat. Each repeat publishes one will and frees its slot, so at most one will per connected slot is published.
//
// Each client that matches receives one copy of a message, even when several of its filters match. MQTT-3.3.5-1 asks for delivery at the
// maximum QoS of all the matching subscriptions, and section 3.3.5 allows one further copy for each additional matching subscription, so
// one copy at the QoS that is granted here is a valid choice. The publisher is a client like the others: it receives its own message when
// one of its filters matches, since version 3.1.1 has no "no local" option.
//
// Quality of service (MQTT 3.1.1 sections 2.3.1, 3.3.5, 3.8.4, 3.9.3, 4.3.2, 4.3.3, 4.4, 4.6 and 4.8), when the builder has QualityOfService(AtLeastOnce)
// for the QoS 1 module, or QualityOfService(ExactlyOnce) for the QoS 1 and QoS 2 modules. The default, QualityOfService(AtMostOnce), builds none of
// this, and every grant is QoS 0 as before.
//   The grant. A SUBSCRIBE filter is granted the lower of its Requested QoS and the built QoS (MQTT 3.8.4 and 3.9.3). Its return code is that QoS, 0, 1
//     or 2.
//   The delivery. A message goes to a subscriber at the lower of its own QoS and the grant. When several entries of the subscriber match, the
//     grant used is the highest of them, and the subscriber gets one copy, as MQTT-3.3.5-1 asks for the maximum QoS of all the matching
//     subscriptions (section 3.3.5 allows more copies, and the broker sends one). A QoS 0 message is sent at QoS 0 whatever the grant.
//   The identifiers. A PUBLISH at QoS 1 or QoS 2 takes the next Packet Identifier of its subscriber. The identifiers are per slot, start at 1, go up
//     to 65535 and wrap to 1, never use 0, and skip the identifiers still in flight (MQTT-2.3.1-2, MQTT-2.3.1-4). The identifier of a QoS 2
//     message is free again only after its PUBCOMP (MQTT-2.3.1-3).
//   The window. Each slot has a table of inFlightPerClient entries for the messages at QoS 1 and QoS 2 that are in flight. Each entry keeps its
//     identifier and its state, which is the only thing a QoS 2 entry needs (see Outbound QoS 2 below). An entry is freed by its PUBACK (QoS 1) or
//     its PUBCOMP (QoS 2). When the table is full, the message is not sent to that subscriber, and messagesWindowFull counts it. The other
//     subscribers still get it. The broker does not downgrade it to QoS 0, since that would break the rule of the delivery. Section 3.1.1 has no
//     flow control, so the window is the broker's own limit, and it is the one place where a subscriber can miss a message at its granted QoS.
//     A Clean Session 0 subscriber with a stored session is the exception: its message waits in the store as queued, and it is sent when the window
//     has room (Sessions). Nothing is dropped for the window there.
//   The acknowledgements. A PUBACK whose identifier is in flight at QoS 1 frees it (MQTT-2.3.1-3), and is counted in acknowledgementsReceived. A PUBACK
//     whose identifier is not in flight closes the connection as a protocol error (MQTT-4.8.0-1). The spec does not name this case, but a
//     PUBACK that matches no PUBLISH is a packet a client must not send, and the broker closes the connection in the same way for the other
//     packets that it must not receive (section 4.8). A PUBACK for a QoS 2 entry closes the connection too, since that entry waits for a PUBREC.
//     With the module off, every PUBACK closes the connection, as before.
//   The payload. The payload is not copied for a connection without a stored session. It is written from the publisher's receive buffer, as at QoS 0,
//     and a PUBLISH is not resent within a connection (MQTT-4.4.0-1 asks for a resend only after a reconnect). So a message in flight of such a
//     connection is forgotten when its slot closes, and the in-flight table is cleared then. A Clean Session 0 connection with a stored session
//     keeps a copy of each QoS 1 and QoS 2 message in the store, and that copy is resent after the reconnect (Sessions).
//   The retained messages and the will. A retained message sent after SUBACK, and a will, are routed by the same rule: the lower of the message's
//     stored QoS and the grant (MQTT-3.3.1-6 and MQTT-3.3.1-8). A stored QoS 1 message is sent at QoS 1 to a subscriber granted 1, and a stored
//     QoS 2 message at QoS 2 to a subscriber granted 2.
//   The application's Publish takes a PublishOptions quality. A quality above the built one returns notSupported, and the message is not sent.
//
// Outbound QoS 2 (section 4.3.3, MQTT-4.3.3-1), with the QoS 2 module. A message at QoS 2 is written with a Packet Identifier of its slot, and its
// entry is in the state awaitingReceived. A PUBREC with that identifier moves it to awaitingComplete, and the broker sends a PUBREL with the same
// identifier (MQTT-2.3.1-6, section 3.6.4). A PUBCOMP with that identifier frees the entry (section 3.7.4). Nothing is sent again within a
// connection (MQTT-4.3.3-1), so a PUBLISH is not repeated after its PUBREL. The state is one byte per entry. The following close the connection as a
// protocol error (MQTT-4.8.0-1), each counted in closedByProtocolError:
//   a PUBREC for an identifier that is not in flight, or for a QoS 0 or QoS 1 entry (the entry must be awaitingReceived);
//   a PUBREC for an entry that already has its PUBREL (awaitingComplete), which is a second PUBREC;
//   a PUBCOMP for an identifier that is not in flight, or for an entry still awaiting its PUBREC (awaitingReceived), or for a QoS 1 entry;
//   a PUBACK for a QoS 2 entry.
// A full table skips the subscriber of the message, as at QoS 1, and messagesWindowFull counts it.
//
// Inbound QoS 2 (section 4.3.3, the receiver's steps of MQTT-4.3.3-2), with the QoS 2 module. The inbound table of a slot holds the identifiers of
// the client's QoS 2 PUBLISH messages that were answered with PUBREC and whose PUBREL has not come. It has inFlightPerClient entries, which is the
// bound of this part: section 3.1.1 has no receive maximum, so a client that has more QoS 2 messages waiting for their PUBREL than that is refused.
//   A PUBLISH with an identifier that is not in the table is a new message. The identifier is stored in a free entry, and the message is routed with
//     the rules of the rest of this comment (authorization, retained, handler, delivery at the lower QoS), and then PUBREC is sent with the same
//     identifier. If the table has no free entry, the connection is closed and counted in closedByInboundFull, before anything is routed, so the
//     message is not routed and no PUBREC is sent.
//   A PUBLISH with an identifier that the table holds is a resend. The message is not routed again, and PUBREC is sent with the identifier. The
//     identifier decides this, not the DUP flag (MQTT-4.3.3-2: the receiver MUST NOT cause duplicate messages to be delivered).
//   A PUBREL frees its identifier if the table holds it, and it is always answered with PUBCOMP with the same identifier, even when the identifier
//     is not held (MQTT-4.3.3-2). After the PUBCOMP, the same identifier is a new message if it comes again.
//   A PUBLISH that the authorizer refuses still gets its PUBREC and PUBCOMP (MQTT-3.3.5-2), and it is not routed. Its identifier is stored all the
//     same, so a resend of it is not routed either.
//   Without the QoS 2 module, a QoS 2 PUBLISH closes the connection and is counted in closedByQualityOfServiceTwo, as with AtLeastOnce.
//
// Sessions (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.1 and 4.3.3), when the builder has SessionStore<Store>() with a store that keeps sessions
// (BrokerSessionStore.h). Without one, a Clean Session 0 connection lives only while it is connected, and Session Present is 0. The store holds the
// state of the Clean Session 0 clients between their connections: their subscriptions with the QoS granted, and the QoS 2 identifiers they hold. It
// is keyed by Client Identifier. While a client is connected, the pool is still the routing source, and the store mirrors it.
//   The CONNECT. The checks of section 3.1.4 come first, as above, and the takeover follows (MQTT-3.1.4-2). Then the session is attached:
//     Clean Session 1: a stored session of the identifier is discarded (MQTT-3.1.2-6), and Session Present is 0 (MQTT-3.2.2-1).
//     Clean Session 0 with a stored session: its subscriptions go to the pool with their grants, and its held QoS 2 identifiers to the slot's
//       inbound table (with the QoS 2 module). Session Present is 1 (MQTT-3.2.2-2).
//     Clean Session 0 without one: an empty session is created, and Session Present is 0 (MQTT-3.2.2-3).
//     The identifier of an assigned one has no stored session, since the store never holds one.
//   The refusal. When the pool or the inbound table cannot hold the stored session, or the store cannot create one, CONNACK 0x03 is sent and the
//     connection is closed. The pool cannot hold a stored session whose filters of one client are more than the per-client cap, which a build with a
//     smaller cap than the one that stored it can meet. Such a session is refused whole and not cut short, so no filter is lost without a sign. The pool
//     entries that the restore made are freed, the stored session is kept as it was (the store is only read), and the
//     refusal is counted in sessionsRefused and in refused. The takeover came first, so an older connection of the identifier is already closed.
//   While connected. A SUBSCRIBE grant of a Clean Session 0 connection is also added to its stored session, and an UNSUBSCRIBE removes it there. A store
//     that refuses a grant makes that filter 0x80, removes it from the pool and from the store, and counts it in subscribeRefusals. A QoS 2 identifier
//     is held in the store when the slot takes it, and released there at its PUBREL. A store that is full for a held identifier closes the connection,
//     counted in closedByInboundFull, before the message is routed.
//   The close. A Clean Session 0 connection frees its pool entries, as at any close, and its stored session stays (MQTT-3.1.2-4). A Clean Session 1
//     connection stores nothing, since its state lives only while it is connected.
//   The CONNECT matrix, with a store that keeps sessions:
//     Clean Session   stored session     result                                     Session Present
//     1               none               accepted                                   0
//     1               yes                accepted, the stored session discarded     0
//     0               yes                accepted, the session resumed              1
//     0               none               accepted, an empty session created         0
//     0               yes, no room       refused with 0x03, the session kept        (no CONNACK 0x00)
//     0               none, no room      refused with 0x03, nothing created         (no CONNACK 0x00)
//   An empty Client Identifier with Clean Session 0 is still refused with 0x02 before any of this (MQTT-3.1.3-8).
//   The application reaches the store with GetSessionStore, for example to persist it. It changes the store only while no Clean Session 0 connection
//   is up, since the broker's mirror of a connected client is not updated by such a change.
//   The messages (BrokerSessionStore.h, rules 10 to 17), with the QoS 1 module and a store that keeps sessions. A message at QoS 1 or QoS 2 that is sent
//   to an attached Clean Session 0 connection is first stored as queued, and then sent if the window has room, and it is marked sent with its identifier.
//   A message that does not fit the window stays queued, and it is not dropped (this replaces messagesWindowFull for these sessions only). A PUBACK or a
//   PUBCOMP removes the stored message and sends the next queued one, in order. A PUBREC sets the state awaitingComplete. A QoS 0 message is never stored.
//   A message to a session with no connected client holding its identifier is routed to it as well: the highest grant of its matching subscriptions
//   decides the QoS, a QoS 0 result is not stored, and a message at QoS 1 or QoS 2 is queued (messagesQueuedOffline). A full store drops the message for
//   that session (messagesDroppedStoreFull), and for an online session the message is not sent to it, and it is counted the same way. The routing of an
//   offline session checks each stored session with its subscriptions, so it costs one walk of the subscriptions of each stored session per message.
//   The resume (MQTT-4.4.0-1, MQTT-3.3.1-1): after the CONNACK with Session Present 1 the stored messages that are not queued are the window of the
//   connection, with their identifiers. Then, in their order, a message in flight is resent as a PUBLISH with DUP 1, the same identifier and the same QoS
//   (messagesResent), and a message that waits for its PUBCOMP is resent as a PUBREL. Then the queued messages are sent as new PUBLISH packets with
//   fresh identifiers as far as the window has room. A write that fails closes the connection, and the store keeps every message.
//   A store that holds more messages in flight than the window has room for is refused with CONNACK 0x03, and the session is kept as it was. The
//   build changed between boots for that to happen: a store written with a larger window is read by a smaller one.
//   A Clean Session 1 CONNECT discards the stored messages with the session. A close keeps the messages, as it keeps the session.
//   The authorizer on the resume (MQTT 3.9.3). With an authorizer built, each stored filter of a Clean Session 0 resume is checked with MaySubscribe of
//     the Client Identifier and the filter, the call that a SUBSCRIBE makes. A refused filter gets no pool entry, so it does not get messages. Once the
//     restore has succeeded, the refused filter is removed from the store, and counted in subscribePolicyRefusals. The store is not changed during a walk
//     of it, so each refused filter is removed after a walk, and the walk runs again for the next one (RemoveRefusedSubscriptions). A restore that fails
//     removes nothing. A refused filter does not refuse the CONNECT: Session Present is still 1, and the other filters work. A queued message that a
//     refused filter matched is still delivered. The broker does not know which filter matched it, and the message was authorized when it was queued.
//   The session expiry (MQTT 3.1.2.4, which allows a server to discard session state by an automated response to defined conditions). SessionExpiry(ms)
//     in the builder, with a store that keeps the last-seen times (BrokerSessionStore.h, rule 18). A session is expired when it is offline, that is, no
//     connected client holds its identifier, and its last-seen time is ms or more in the past, by the wrap-safe difference of Ticks.h. The last-seen time
//     is set at Create, at each resume and at each close of a Clean Session 0 connection. The expired sessions are discarded when Create finds the store
//     full, and then Create is tried once more, and in Poll at most once per sessionScanIntervalMs, which is a quarter of ms and at least one second.
//     A resume of a session that has expired, but has not been discarded yet, discards it, so the CONNECT is a new session with Session Present 0. A
//     session that is not expired is never evicted: with no room and no expired session, the CONNACK is 0x03 as before. Without SessionExpiry() nothing
//     expires, and the store is never given a time. The discards are counted in sessionsExpired, which is in Statistics only with SessionExpiry().
//     With an authenticator, the number of sessions is bounded by the credentials, since StaticCredentials binds each one to a Client Identifier
//     (BrokerAuthentication.h). Without one, any client can fill the store with identifiers, and the store stays full until sessions expire.
//     A store that survives a reboot keeps the times as well. The broker's clock starts again at a reboot, so the application calls SetLastSeen for
//     each session after boot, through GetSessionStore(), with the time it chooses.
//
// The routing and the receive buffer. ReceiveFromSlot reads the publisher's PUBLISH from its PacketReceiver. The head (fixed header
// and topic) is encoded once into the shared send buffer, and each subscriber gets the head from there and then the payload written
// straight from the publisher's receive buffer. The buffer is held until HandleReceivedPacket returns, and ReceiveFromSlot releases the
// packet after it. A write that fails or times out closes that subscriber only (counted as a transport error), and routing goes on.
// If the publisher is itself closed while its message is routed, its receiver is not reset until the message is done (packetSlot): the
// payload it was given stays valid for the rest of the routing and for the handler.
//
// The size of a message: the whole packet, with the fixed header, is at most MaxPacketSize, so a subscriber can take it as the broker
// took it (a payload over that is refused by the receiver).
//
// Reentrancy (the handler of SetMessageHandler). The handler runs after the PUBLISH is accepted and its PUBACK is written, and before the
// message is routed, so it sees every accepted message, and a Publish from it is routed first. While the handler runs, Publish is allowed
// (it reuses the send buffer, which is free at that point, and it writes but does not read). Poll and Close return busy: a Poll would read
// the publisher's held packet, and a Close would free the slot whose buffer the message is in. Both are allowed again after the handler.
#include <Protocols/Network/Mqtt/BrokerAuthentication.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>
#include <Protocols/Network/Mqtt/BrokerSubscriptions.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Listener.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PacketReceiver.h>
#include <Protocols/Network/Mqtt/PublishPacket.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
#include <Protocols/Network/Mqtt/SubscribePacket.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>


namespace Mqtt {


// The counts of the retained messages (MQTT 3.1.1 section 3.3.1.3). They are in Statistics only when the broker has a store, so a broker without
// one has the same size as before the module. BrokerRetainedStatistics picks the struct, and the empty one has no members.
struct RetainedStatistics {
	uint32 retainedStored = 0U;
	uint32 retainedDeleted = 0U;
	uint32 retainedStoreMisses = 0U;
	uint32 retainedSent = 0U;
	uint32 retainedSkipped = 0U;
};


struct NoRetainedStatistics {
};


template <bool Enabled>
using BrokerRetainedStatistics = std::conditional_t<Enabled, RetainedStatistics, NoRetainedStatistics>;


// True when the builder of a broker has a retained store, that is, when Retained<Store>() was called.
template <typename BuilderType>
inline constexpr bool BrokerHasRetainedStore = !std::is_same_v<typename BuilderType::RetainedStoreType, NoRetainedStore>;


// The count of the refusals of the authenticator (MQTT 3.1.1 section 3.1.4, step 3). It is in Statistics only when the builder has Authenticator().
struct AuthenticationStatistics {
	uint32 authenticationRefusals = 0U;
};


struct NoAuthenticationStatistics {
};


template <bool Enabled>
using BrokerAuthenticationStatistics = std::conditional_t<Enabled, AuthenticationStatistics, NoAuthenticationStatistics>;


// The counts of the authorizer (MQTT 3.1.1 sections 3.3.5 and 3.9.3). They are in Statistics only when the builder has Authorizer().
struct AuthorizationStatistics {
	uint32 subscribePolicyRefusals = 0U;
	uint32 publishPolicyDrops = 0U;
	uint32 willPolicyRefusals = 0U;
};


struct NoAuthorizationStatistics {
};


template <bool Enabled>
using BrokerAuthorizationStatistics = std::conditional_t<Enabled, AuthorizationStatistics, NoAuthorizationStatistics>;


// True when the builder of a broker has an authenticator, that is, when Authenticator<T>() was called.
template <typename BuilderType>
inline constexpr bool BrokerHasAuthenticator = !std::is_same_v<typename BuilderType::AuthenticatorType, NoAuthenticator>;


// True when the builder of a broker has an authorizer, that is, when Authorizer<T>() was called.
template <typename BuilderType>
inline constexpr bool BrokerHasAuthorizer = !std::is_same_v<typename BuilderType::AuthorizerType, NoAuthorizer>;


// The counts of the will messages (MQTT 3.1.1 section 3.1.2.5). As with the retained counts, they are in Statistics only when the builder has
// Will(), so a broker without the module is the same size as before it.
struct WillStatistics {
	uint32 willsPublished = 0U;
	uint32 willsDiscarded = 0U;
	uint32 willsRefused = 0U;
};


struct NoWillStatistics {
};


template <bool Enabled>
using BrokerWillStatistics = std::conditional_t<Enabled, WillStatistics, NoWillStatistics>;


// True when the builder's settings turn the will module on, that is, when Will() was called.
template <auto build>
inline constexpr bool BrokerHasWill = build().GetSettings().willEnabled;


// The counts of the QoS 1 module (MQTT 3.1.1 sections 2.3.1 and 4.3.2). They are in Statistics only when QualityOfService() chose AtLeastOnce,
// so a broker without the module is the same size as before it.
struct QualityOfServiceStatistics {
	uint32 messagesSentAtQualityOne = 0U;
	uint32 acknowledgementsReceived = 0U;
	uint32 messagesWindowFull = 0U;
};


struct NoQualityOfServiceStatistics {
};


template <bool Enabled>
using BrokerQualityOfServiceStatistics = std::conditional_t<Enabled, QualityOfServiceStatistics, NoQualityOfServiceStatistics>;


// True when the builder's settings turn the QoS 1 module on, that is, when QualityOfService() was called with a QoS above 0.
template <auto build>
inline constexpr bool BrokerHasQualityOfService = build().GetSettings().highestQualityOfService != QualityOfService::AtMostOnce;


// The counts of the QoS 2 module (MQTT 3.1.1 section 4.3.3). They are in Statistics only when QualityOfService() chose ExactlyOnce, so a broker
// with AtLeastOnce or AtMostOnce is the same size as before the module.
struct QualityOfServiceTwoStatistics {
	uint32 messagesSentAtQualityTwo = 0U;
	uint32 pubcompsReceived = 0U;
	uint32 messagesAcceptedAtQualityTwo = 0U;
	uint32 duplicatesNotRouted = 0U;
	uint32 closedByInboundFull = 0U;
};


struct NoQualityOfServiceTwoStatistics {
};


template <bool Enabled>
using BrokerQualityOfServiceTwoStatistics = std::conditional_t<Enabled, QualityOfServiceTwoStatistics, NoQualityOfServiceTwoStatistics>;


// True when the builder's settings turn the QoS 2 module on, that is, when QualityOfService() was called with ExactlyOnce.
template <auto build>
inline constexpr bool BrokerHasQualityOfServiceTwo = build().GetSettings().highestQualityOfService == QualityOfService::ExactlyOnce;


// The counts of the sessions (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2 and 4.1). They are in Statistics only when the builder's store keeps sessions, so a
// broker without one is the same size as before the module.
struct SessionStatistics {
	uint32 sessionsResumed = 0U;
	uint32 sessionsCreated = 0U;
	uint32 sessionsDiscarded = 0U;
	uint32 sessionsRefused = 0U;
	uint32 messagesQueuedOffline = 0U;
	uint32 messagesResent = 0U;
	uint32 messagesDroppedStoreFull = 0U;
};


struct NoSessionStatistics {
};


template <bool Enabled>
using BrokerSessionStatistics = std::conditional_t<Enabled, SessionStatistics, NoSessionStatistics>;


// True when the session store of a builder keeps sessions (BrokerSessionStore.h, rule 1). A store that does not keep them is never called.
template <typename BuilderType>
inline constexpr bool BrokerKeepsSessions = BuilderType::SessionStoreType::keepsSession;


// True when the builder has SessionExpiry(), which is set in its settings (BrokerBuilder.h).
template <auto build>
inline constexpr bool BrokerHasSessionExpiry = build().GetSettings().sessionExpiryEnabled;


// The count of the sessions that the expiry discarded (Sessions). It is in Statistics only when the builder has SessionExpiry(), so a broker without it
// has the same size as before the module.
struct SessionExpiryStatistics {
	uint32 sessionsExpired = 0U;
};


struct NoSessionExpiryStatistics {
};


template <bool Enabled>
using BrokerSessionExpiryStatistics = std::conditional_t<Enabled, SessionExpiryStatistics, NoSessionExpiryStatistics>;


// The count of the Topic Filters that the per-client cap refused (MQTT 3.1.1 sections 3.8.4 and 3.9.3, MQTT-3.8.4-5). It is in Statistics only when
// Subscriptions() has a perClient above 0, so a broker without the cap has the same size as before it. A refusal by the cap is not in subscribeRefusals.
struct SubscriptionCapStatistics {
	uint32 subscribeCapRefusals = 0U;
};


struct NoSubscriptionCapStatistics {
};


template <bool Enabled>
using BrokerSubscriptionCapStatistics = std::conditional_t<Enabled, SubscriptionCapStatistics, NoSubscriptionCapStatistics>;


// True when the builder's settings set a per-client cap on the pool, that is, when Subscriptions() was called with a perClient above 0.
template <auto build>
inline constexpr bool BrokerHasSubscriptionCap = build().GetSettings().subscriptionPerClient > 0U;


// The clock time of the last scan for expired sessions (Poll). It is a field only with SessionExpiry(), and it takes no space without it.
template <bool Enabled>
struct BrokerSessionExpiryState {
};


template <>
struct BrokerSessionExpiryState<true> {
	uint32 lastScanMs = 0U;
};


// The stored session of a connection: the handle that the store gave, and whether the connection is attached to it. It is attached while a Clean
// Session 0 connection is up, and the store keeps the session after the close. Without a store that keeps sessions it is an empty class.
template <bool Enabled>
struct BrokerSessionAttachment {
};


template <>
struct BrokerSessionAttachment<true> {
	std::size_t handle = 0U;
	bool attached = false;
};


// The will of a slot (MQTT 3.1.2.5 to 3.1.2.7): the topic, the payload, the QoS and the retain flag, copied out of the CONNECT, since the CONNECT's
// fields are views into the receive buffer. present is true from the CONNECT that set the will until the will is published or discarded. Without
// Will() the storage is the empty class below, which takes no space in a slot.
template <bool Enabled, std::size_t MaxTopicLength, std::size_t MaxPayloadBytes>
struct BrokerWillStorage {
};


template <std::size_t MaxTopicLength, std::size_t MaxPayloadBytes>
struct BrokerWillStorage<true, MaxTopicLength, MaxPayloadBytes> {
	bool present = false;
	bool retain = false;
	QualityOfService quality = QualityOfService::AtMostOnce;
	std::array<char, MaxTopicLength> topic{};
	std::size_t topicLength = 0U;
	std::array<uint8, MaxPayloadBytes> payload{};
	std::size_t payloadLength = 0U;
};


// The text that begins every Client Identifier the broker assigns (AssignIdentifier). A client may not choose an identifier that begins with it
// (CONNACK 0x02, see the comment of the file), so an assigned identifier is never the one of a client that chose its own.
inline constexpr std::string_view assignedIdentifierPrefix = "auto-";


// The state of an entry of the outbound window (MQTT 3.1.1 sections 4.3.2 and 4.3.3). A QoS 1 entry is awaitingAcknowledge until its PUBACK. A QoS 2
// entry is awaitingReceived until its PUBREC, and then awaitingComplete until its PUBCOMP. The enum is one byte, as the state array needs.
enum class BrokerOutboundState : uint8 {
	awaitingAcknowledge,
	awaitingReceived,
	awaitingComplete
};


// The states of the entries of the outbound window, one per entry. They are built only with the QoS 2 module (StatesBuilt). Without it every entry
// is a QoS 1 entry, which is awaitingAcknowledge, so the state takes no RAM.
template <bool StatesBuilt, std::size_t InFlightCapacity>
struct BrokerOutboundStates {
};


template <std::size_t InFlightCapacity>
struct BrokerOutboundStates<true, InFlightCapacity> {
	std::array<BrokerOutboundState, InFlightCapacity> states{};
};


// The window of the messages in flight to one client (MQTT 3.1.1 section 2.3.1): the identifiers of the messages not yet acknowledged, the next
// identifier to try, and with the QoS 2 module the state of each entry. Without the QoS 1 module it is an empty class, and the slot takes no space.
template <bool Enabled, bool StatesBuilt, std::size_t InFlightCapacity>
struct BrokerInFlightStorage {
};


template <bool StatesBuilt, std::size_t InFlightCapacity>
struct BrokerInFlightStorage<true, StatesBuilt, InFlightCapacity> : BrokerOutboundStates<StatesBuilt, InFlightCapacity> {
	std::array<uint16, InFlightCapacity> identifiers{};
	std::size_t count = 0U;
	uint16 nextIdentifier = 1U;
};


// The inbound identifiers of QoS 2 (MQTT 3.1.1 section 4.3.3): the Packet Identifiers of a client's PUBLISH messages that were answered with PUBREC,
// and whose PUBREL has not come. A free entry is 0. It has as many entries as the outbound window, and without the QoS 2 module it is an empty class.
template <bool Enabled, std::size_t InboundCapacity>
struct BrokerInboundStorage {
};


template <std::size_t InboundCapacity>
struct BrokerInboundStorage<true, InboundCapacity> {
	std::array<uint16, InboundCapacity> identifiers{};
};


// The options of Publish (MQTT 3.1.1 sections 3.3.1.2 and 3.3.1.3): the QoS of the message, which the builder's QualityOfService caps, and the
// RETAIN flag. The defaults are QoS 0 without RETAIN, which is what the Publish without options sends.
struct PublishOptions {
	QualityOfService quality = QualityOfService::AtMostOnce;
	bool retain = false;
};


template <auto build>
class Broker {
public:
	// The counts of the outcomes of the connections, the messages and the subscriptions. Each close is counted once, as the comment of the
	// file gives. With a retained store, the counts of the retained messages are added to these (RetainedStatistics).
	struct Statistics : BrokerRetainedStatistics<BrokerHasRetainedStore<decltype(build())>>, BrokerWillStatistics<BrokerHasWill<build>>,
		BrokerAuthenticationStatistics<BrokerHasAuthenticator<decltype(build())>>, BrokerAuthorizationStatistics<BrokerHasAuthorizer<decltype(build())>>,
		BrokerQualityOfServiceStatistics<BrokerHasQualityOfService<build>>, BrokerQualityOfServiceTwoStatistics<BrokerHasQualityOfServiceTwo<build>>, BrokerSessionStatistics<BrokerKeepsSessions<decltype(build())>>,
		BrokerSessionExpiryStatistics<BrokerHasSessionExpiry<build>>, BrokerSubscriptionCapStatistics<BrokerHasSubscriptionCap<build>> {
		uint32 accepted = 0U;
		uint32 refused = 0U;
		uint32 closedByProtocolError = 0U;
		uint32 closedByTimeout = 0U;
		uint32 closedByPeer = 0U;
		uint32 closedByTransportError = 0U;
		uint32 closedByQualityOfServiceTwo = 0U;
		uint32 messagesReceived = 0U;
		uint32 messagesDelivered = 0U;
		uint32 subscribeRefusals = 0U;
	};


	// A PUBLISH that a client sent and the broker accepted, as the handler of SetMessageHandler sees it. The topic, the payload and the
	// client identifier are views into the broker: they are valid only during the call of the handler, and a handler that keeps them copies
	// them first.
	struct Message {
		std::string_view topic;
		std::span<const uint8> payload;
		QualityOfService quality = QualityOfService::AtMostOnce;
		bool retain = false;
		std::string_view clientIdentifier;
	};


private:
	using BuilderType = decltype(build());
	using ListenerType = typename BuilderType::ListenerType;
	using ConnectionType = typename ListenerType::ConnectionType;
	using RetainedStoreType = typename BuilderType::RetainedStoreType;
	static constexpr bool retainedEnabled = BrokerHasRetainedStore<BuilderType>;
	using AuthenticatorType = typename BuilderType::AuthenticatorType;
	using AuthorizerType = typename BuilderType::AuthorizerType;
	static constexpr bool authenticationEnabled = BrokerHasAuthenticator<BuilderType>;
	static constexpr bool authorizationEnabled = BrokerHasAuthorizer<BuilderType>;
	using SessionStoreType = typename BuilderType::SessionStoreType;
	static constexpr bool sessionEnabled = BrokerKeepsSessions<BuilderType>;

	// The session expiry (Sessions). It needs a store that keeps sessions, which the builder checks, and it is off without SessionExpiry().
	static constexpr bool sessionExpiryEnabled = sessionEnabled && BrokerHasSessionExpiry<build>;

	static constexpr BuilderType builder = build();
	static constexpr bool checked = BuilderType::Check() && builder.CheckSubscriptionGuarantee();
	static_assert(checked, "MQTT: the broker builder was not checked");

	static constexpr BrokerSettings settings = builder.GetSettings();
	static constexpr std::size_t maxClients = settings.maxClients;
	static constexpr std::size_t maxPacketSize = settings.maxPacketSize;
	static constexpr std::size_t maxClientIdentifierLength = settings.maxClientIdentifierLength;
	static constexpr uint32 writeTimeoutMs = settings.writeTimeoutMs;
	static constexpr uint32 connectTimeoutMs = settings.connectTimeoutMs;
	static constexpr uint32 idleWaitMs = settings.idleWaitMs;
	static constexpr std::size_t subscriptionCount = settings.subscriptionCount;
	static constexpr std::size_t subscriptionMaxFilterLength = settings.subscriptionMaxFilterLength;
	static constexpr std::size_t subscriptionPerClient = settings.subscriptionPerClient;

	// The per-client cap (Subscriptions). Without it no slot is counted and no statistic is kept, and the broker is the same as before the cap.
	static constexpr bool subscriptionCapEnabled = subscriptionPerClient > 0U;
	static constexpr bool willEnabled = settings.willEnabled;
	static constexpr std::size_t maxWillTopicLength = settings.maxWillTopicLength;
	static constexpr std::size_t maxWillPayloadBytes = settings.maxWillPayloadBytes;
	static constexpr uint32 sessionExpiryMs = settings.sessionExpiryMs;

	// The interval of the scan for expired sessions in Poll: a quarter of the expiry time, and not below one second, so the scan costs little (Sessions).
	static constexpr uint32 sessionScanIntervalMs = std::max<uint32>(sessionExpiryMs / 4U, 1000U);
	using WillStorageType = BrokerWillStorage<willEnabled, maxWillTopicLength, maxWillPayloadBytes>;
	static constexpr bool qualityOfServiceEnabled = BrokerHasQualityOfService<build>;
	static constexpr bool qualityOfServiceTwoEnabled = BrokerHasQualityOfServiceTwo<build>;

	// The messages of the sessions (BrokerSessionStore.h, rules 10 to 16). They are kept only for a store that keeps sessions, and only with the QoS 1 module,
	// since a message has a QoS above 0. Without both, the broker never calls the message members of the store.
	static constexpr bool messagesEnabled = sessionEnabled && qualityOfServiceEnabled;
	static constexpr QualityOfService highestQualityOfService = settings.highestQualityOfService;
	static constexpr std::size_t inFlightPerClient = settings.inFlightPerClient;
	using InFlightStorageType = BrokerInFlightStorage<qualityOfServiceEnabled, qualityOfServiceTwoEnabled, inFlightPerClient>;
	using InboundStorageType = BrokerInboundStorage<qualityOfServiceTwoEnabled, inFlightPerClient>;
	using SubscriptionPoolType = BrokerSubscriptionPool<subscriptionCount, subscriptionMaxFilterLength, qualityOfServiceEnabled>;
	static constexpr uint32 (*clockFunction)() = BuilderType::clockFunction;
	static constexpr ProtocolVersion version = ProtocolVersion::Version311;

	// Where a slot is in its life. A free slot holds nothing. A willPending slot holds no connection, but its client identifier and its will
	// wait for the publication (PublishPendingWills), and it is not free until then.
	enum class SlotState : uint8 {
		free,
		waitingForConnect,
		connected,
		willPending
	};


	// Why a connection is closed. Each cause is counted in Statistics, except disconnect, takeover and quiet. A disconnect discards the will,
	// a takeover and a peer close publish it, and quiet (Close) drops it.
	enum class CloseCause : uint8 {
		refused,
		protocolError,
		timeout,
		peer,
		transportError,
		qualityOfServiceTwo,
		inboundFull,
		disconnect,
		takeover,
		quiet
	};


	struct Slot {
		std::optional<ConnectionType> connection;
		PacketReceiver<maxPacketSize> receiver;
		SlotState state = SlotState::free;
		std::array<char, maxClientIdentifierLength> identifier{};
		std::size_t identifierLength = 0U;
		uint16 keepAliveSeconds = 0U;

		// The clock time when the connection was accepted, and when its last complete packet arrived. Both are checked with wrap-safe
		// differences (Ticks.h).
		uint32 acceptedMs = 0U;
		uint32 lastReceiveMs = 0U;

		// The will of the connection (section 3.1.2.5). It takes no space without Will(), since the empty storage is a [[no_unique_address]] member.
		[[no_unique_address]] WillStorageType will{};

		// The messages in flight to the client at QoS 1 and QoS 2 (section 2.3.1). It takes no space without the QoS 1 module.
		[[no_unique_address]] InFlightStorageType inFlight{};

		// The QoS 2 identifiers that the client's PUBLISH messages hold until their PUBREL (section 4.3.3). It takes no space without the QoS 2 module.
		[[no_unique_address]] InboundStorageType inbound{};

		// The stored session of the connection, when the broker keeps sessions (see Sessions). It takes no space without such a store.
		[[no_unique_address]] BrokerSessionAttachment<sessionEnabled> attachment{};
	};


	ListenerType& listener;
	std::array<Slot, maxClients> slots{};
	std::array<uint8, maxPacketSize> sendBuffer{};
	Statistics statistics{};

	// The counter of the assigned identifiers (AssignIdentifier). It starts at 1.
	uint32 nextAssignedNumber = 1U;

	// True when the last pass handled nothing, so the next pass waits (see the comment of Poll).
	bool idle = false;

	// The subscriptions of all the clients (BrokerSubscriptions.h). Without Subscriptions() it is an empty class, and it takes no space.
	[[no_unique_address]] SubscriptionPoolType subscriptions{};

	// The retained messages (RetainedStore.h). Without Retained<Store>() it is the empty NoRetainedStore, and the broker never calls it.
	[[no_unique_address]] RetainedStoreType retained{};

	// The policies of the connections and the messages (BrokerAuthentication.h). Without Authenticator() and Authorizer() they are the empty classes
	// NoAuthenticator and NoAuthorizer, which the broker never calls.
	[[no_unique_address]] AuthenticatorType authenticator{};
	[[no_unique_address]] AuthorizerType authorizer{};

	// The sessions of the Clean Session 0 clients (BrokerSessionStore.h). Without SessionStore<Store>() it is the empty NoBrokerSessionStore.
	[[no_unique_address]] SessionStoreType sessionStore{};

	// The clock time of the last scan for expired sessions. It takes no space without SessionExpiry().
	[[no_unique_address]] BrokerSessionExpiryState<sessionExpiryEnabled> expiry{};

	// The handler of SetMessageHandler, and whether it is running. Poll and Close return busy while it runs (see the comment of the file).
	Callback::Function<void(const Message&)> messageHandler{};
	bool dispatching = false;

	// The slot whose packet is being handled, or maxClients when none. Its receiver is not reset by a close until the packet is released,
	// so the payload of a message stays valid while the message is routed and handled.
	std::size_t packetSlot = maxClients;


public:
	explicit Broker(ListenerType& listenerRef) requires (std::is_default_constructible_v<RetainedStoreType> && std::is_default_constructible_v<SessionStoreType>) :
		listener(listenerRef) {
		if constexpr (sessionExpiryEnabled) {
			expiry.lastScanMs = Now();
		}
	}


	// The constructors below take a store by value, for a store that cannot be default-constructed, such as an EBDB store, which needs its
	// database (EbdbRetainedStore.h, EbdbBrokerSessionStore.h). The application builds the store, calls its Load(), and passes std::move(store)
	// here, as Client takes its session store. The broker keeps the moved store for its life. A store that is not given is default-constructed.
	explicit Broker(ListenerType& listenerRef, RetainedStoreType&& retainedStore) requires std::is_default_constructible_v<SessionStoreType> :
		listener(listenerRef), retained(std::move(retainedStore)) {
		if constexpr (sessionExpiryEnabled) {
			expiry.lastScanMs = Now();
		}
	}


	explicit Broker(ListenerType& listenerRef, SessionStoreType&& store) requires std::is_default_constructible_v<RetainedStoreType> :
		listener(listenerRef), sessionStore(std::move(store)) {
		if constexpr (sessionExpiryEnabled) {
			expiry.lastScanMs = Now();
		}
	}


	explicit Broker(ListenerType& listenerRef, RetainedStoreType&& retainedStore, SessionStoreType&& store) :
		listener(listenerRef), retained(std::move(retainedStore)), sessionStore(std::move(store)) {
		if constexpr (sessionExpiryEnabled) {
			expiry.lastScanMs = Now();
		}
	}


	// Sets the handler that sees every PUBLISH a client sends, after it is accepted and before it is routed. An empty handler sees nothing.
	void SetMessageHandler(Callback::Function<void(const Message&)> handler) {
		messageHandler = handler;
	}


	// Sends a message from the application at QoS 0 with RETAIN 0, or with RETAIN set as given, which is Publish with the PublishOptions below.
	ResultStatus Publish(std::string_view topic, std::span<const uint8> payload, bool retain = false) {
		PublishOptions options;
		options.retain = retain;
		return Publish(topic, payload, options);
	}


	// Sends a message from the application to every client with a matching subscription, at the QoS and RETAIN of options. The topic must be a
	// Topic Name (MQTT 3.3.2, MQTT-3.3.2-2), and the whole packet must fit in MaxPacketSize, as a message from a client does. Returns invalidData for
	// a topic that is not a Topic Name, notSupported for a QoS above the one the builder has (QualityOfService), and outOfRange for a packet that is
	// too large. A subscriber whose write fails is closed, and the others still get the message, so the result is ok then. The handler may call it,
	// since the send buffer is free while a handler runs. Each subscriber gets the message at the lower of its QoS and its grant (see the comment of
	// the file). With retain set and a retained store built in, the message is kept as the retained message of its topic, as a PUBLISH from a
	// client with RETAIN 1 is (MQTT-3.3.1-5). An empty payload removes the topic's message (MQTT-3.3.1-10). The message is stored only when it fits,
	// so a refused packet leaves the store as it was. A store that refuses the message counts a store miss, and the message is still routed.
	ResultStatus Publish(std::string_view topic, std::span<const uint8> payload, PublishOptions options) {
		if (!Topic::IsValidName(topic)) {
			return ResultStatus::invalidData;
		}

		if (options.quality > highestQualityOfService) {
			return ResultStatus::notSupported;
		}

		ResultStatus fits = CheckMessageSize(topic, payload, options.quality);
		if (fits != ResultStatus::ok) {
			return fits;
		}

		if constexpr (retainedEnabled) {
			if (options.retain) {
				StoreRetained(topic, payload, options.quality);
			}
		}

		ResultStatus routed = RouteMessage(topic, payload, options.quality);
		if (!dispatching) {
			// Outside a handler, no packet is held, so the wills that this routing closed are published here (see the comment of the file).
			PublishPendingWills();
		}

		return routed;
	}


	// Serves the clients for timeoutMs of the clock. See the comment of the file for the passes and the idle wait. It returns ok when
	// timeoutMs has passed, or the listener's error (other than timeout and busy) when the listener fails. It returns busy when called from
	// the message handler, which runs inside a pass that holds a packet.
	ResultStatus Poll(uint32 timeoutMs) {
		if (dispatching) {
			return ResultStatus::busy;
		}

		uint32 since = Now();
		while (true) {
			uint32 now = Now();
			uint32 leftMs = Ticks::Elapsed(now, since, timeoutMs) ? 0U : timeoutMs - (now - since);
			uint32 waitMs = idle ? std::min(leftMs, idleWaitMs) : 0U;
			ResultStatus status = RunPass(waitMs);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (Ticks::Elapsed(Now(), since, timeoutMs)) {
				return ResultStatus::ok;
			}
		}
	}


	// The number of clients that are connected: a slot that waits for its CONNECT is not a client yet.
	std::size_t GetClientCount() const {
		std::size_t count = 0U;
		for (const Slot& slot : slots) {
			if (slot.state == SlotState::connected) {
				count++;
			}
		}

		return count;
	}


	// The number of wills that wait for publication, that is, the slots in SlotState::willPending. It is zero when Poll and Publish return, since
	// the wills are published before. Inside the handler of a will, it counts the wills that have not been published yet, the one that is being
	// published included. Without Will() it is zero.
	std::size_t GetPendingWillCount() const {
		std::size_t count = 0U;
		for (const Slot& slot : slots) {
			if (slot.state == SlotState::willPending) {
				count++;
			}
		}

		return count;
	}


	Statistics GetStatistics() const {
		return statistics;
	}


	// The session store of the broker, for the application: for example, to persist it (BrokerSessionStore.h). See Sessions for when it is changed.
	SessionStoreType& GetSessionStore() {
		return sessionStore;
	}


	const SessionStoreType& GetSessionStore() const {
		return sessionStore;
	}


	// The retained store of the broker, for the application: for example, to call Load() on an EBDB store before Poll, or to read its persistence
	// status (EbdbRetainedStore.h). The broker stores each retained PUBLISH through it (RetainedStore.h).
	RetainedStoreType& GetRetainedStore() {
		return retained;
	}


	const RetainedStoreType& GetRetainedStore() const {
		return retained;
	}


	// Closes every connection and the listener. The connections are closed without a packet, as a DISCONNECT would close them. No will is
	// published, since this is the application's shutdown (a choice, see the comment of the file). It returns busy when called from the message
	// handler, since the handler's message is held in a slot that this would free. The listener's status is returned otherwise.
	ResultStatus Close() {
		if (dispatching) {
			return ResultStatus::busy;
		}

		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state != SlotState::free) {
				CloseSlot(index, CloseCause::quiet);
			}
		}

		return listener.Close();
	}


private:
	// The clock. Every time check takes the wrap-safe difference of two of its values (Ticks.h).
	static uint32 Now() {
		return clockFunction();
	}


	// One pass of Poll: accept, receive from each slot, then the timers. It returns the listener's error, if it has one.
	ResultStatus RunPass(uint32 waitMs) {
		bool handled = false;
		uint32 receiveWaitMs = 0U;
		ResultStatus listenerStatus = ResultStatus::ok;

		std::size_t freeIndex = FindFreeSlot();
		if (freeIndex < maxClients) {
			Result<ConnectionType> accepted = listener.Accept(waitMs);
			if (accepted.IsOk()) {
				StartSlot(freeIndex, std::move(accepted.Value()));
				handled = true;
			} else if (accepted.Error() == ResultStatus::busy) {
				// Busy returns at once, so the idle wait is not used yet: the first Receive takes it.
				receiveWaitMs = waitMs;
			} else if (accepted.Error() != ResultStatus::timeout) {
				listenerStatus = accepted.Error();
			}
		} else {
			receiveWaitMs = waitMs;
		}

		for (std::size_t index = 0U; index < maxClients; index++) {
			if (!IsOccupied(index)) {
				continue;
			}

			uint32 slotWaitMs = receiveWaitMs;
			receiveWaitMs = 0U;
			if (ReceiveFromSlot(index, slotWaitMs)) {
				handled = true;
			}

			// The packet of the slot is released now, so the wills that its work closed are published (safe point 1 of PublishPendingWills).
			PublishPendingWills();
		}

		uint32 now = Now();
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (IsOccupied(index) && IsTimedOut(index, now)) {
				CloseSlot(index, CloseCause::timeout);
				handled = true;
			}
		}

		// The expired sessions are discarded at most once per sessionScanIntervalMs (Sessions). It runs at a safe point, with no packet held.
		if constexpr (sessionExpiryEnabled) {
			ExpireIdleSessions();
		}

		// Safe point 2: the timers have run, and no packet is held.
		PublishPendingWills();
		idle = !handled;
		return listenerStatus;
	}


	// The first free slot, or maxClients when every slot is taken.
	std::size_t FindFreeSlot() const {
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state == SlotState::free) {
				return index;
			}
		}

		return maxClients;
	}


	// Puts an accepted connection in a free slot. The receiver starts empty, and the times are the time of the accept.
	void StartSlot(std::size_t index, ConnectionType&& connection) {
		Slot& slot = slots[index];
		slot.connection.emplace(std::move(connection));
		slot.receiver.Reset();
		slot.state = SlotState::waitingForConnect;
		slot.identifierLength = 0U;
		slot.keepAliveSeconds = 0U;
		slot.acceptedMs = Now();
		slot.lastReceiveMs = slot.acceptedMs;
	}


	// Reads at most once from a slot and handles the packet that comes. It returns true when the slot did something (a packet, or an error
	// that closed it). The packet is released after it is handled, so the next packet can follow it in the buffer.
	bool ReceiveFromSlot(std::size_t index, uint32 waitMs) {
		Slot& slot = slots[index];
		Result<bool> received = slot.receiver.Receive(*slot.connection, version, waitMs);
		if (received.IsErr()) {
			CloseSlot(index, MapReceiveError(received.Error()));
			return true;
		}

		if (!received.Value()) {
			return false;
		}

		packetSlot = index;
		HandleReceivedPacket(index);
		packetSlot = maxClients;
		slots[index].receiver.Release();
		return true;
	}


	// Maps the error of a receive to the cause of the close. The receiver's refusals are protocol errors, and a peer close is noConnection.
	static CloseCause MapReceiveError(ResultStatus status) {
		if (status == ResultStatus::noConnection) {
			return CloseCause::peer;
		}

		if (status == ResultStatus::timeout) {
			return CloseCause::timeout;
		}

		if (status == ResultStatus::protocolError || status == ResultStatus::invalidData || status == ResultStatus::outOfRange) {
			return CloseCause::protocolError;
		}

		return CloseCause::transportError;
	}


	// True when the slot's timer has run out: the connect timeout for a slot that waits for CONNECT, and 1.5 times the Keep Alive after the
	// last packet for a connected slot (MQTT 3.1.2.10, MQTT-3.1.2-24). The keep-alive is at its exact time: Elapsed holds at that instant.
	bool IsTimedOut(std::size_t index, uint32 now) const {
		const Slot& slot = slots[index];
		if (slot.state == SlotState::waitingForConnect) {
			return Ticks::Elapsed(now, slot.acceptedMs, connectTimeoutMs);
		}

		if (slot.keepAliveSeconds == 0U) {
			return false;
		}

		uint32 keepAliveMs = static_cast<uint32>(slot.keepAliveSeconds) * 1500U;
		return Ticks::Elapsed(now, slot.lastReceiveMs, keepAliveMs);
	}


	// Handles one complete packet of a slot. The packet is held by the receiver until the caller releases it. The time of the last packet is
	// set first, so a PINGREQ and every other packet count for the keep-alive.
	void HandleReceivedPacket(std::size_t index) {
		slots[index].lastReceiveMs = Now();
		if (slots[index].state == SlotState::waitingForConnect) {
			HandleConnectPacket(index);
		} else {
			HandleConnectedPacket(index);
		}
	}


	// The first packet of a connection, which must be CONNECT (MQTT-3.1.0-1). The checks run in the order of section 3.1.4. A refused
	// CONNECT is answered with its CONNACK and closed, and no later packet is processed (MQTT-3.1.4-5).
	void HandleConnectPacket(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		if (packet.header.type != PacketType::Connect) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		Result<ConnectPacket> decoded = ConnectPacket::Decode(packet.header.flags, packet.body);
		if (decoded.IsErr()) {
			// The decoder returns notSupported only for a protocol level other than 4, and the server answers that one with 0x01 (MQTT-3.1.2-2).
			// Any other error is a malformed CONNECT, which the server closes without a CONNACK (MQTT-3.1.4-1).
			if (decoded.Error() == ResultStatus::notSupported) {
				RefuseConnection(index, ConnectReturnCode::UnacceptableProtocolVersion);
				return;
			}

			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		// The fields of the CONNECT are views into the receive buffer. They are copied, or used, before the packet is released.
		ConnectPacket connect = decoded.Value();
		if (connect.clientIdentifier.empty()) {
			if (!connect.cleanSession) {
				RefuseConnection(index, ConnectReturnCode::IdentifierRejected);
				return;
			}

			AssignIdentifier(index);
		} else if (connect.clientIdentifier.size() > maxClientIdentifierLength) {
			RefuseConnection(index, ConnectReturnCode::IdentifierRejected);
			return;
		} else if (connect.clientIdentifier.starts_with(assignedIdentifierPrefix)) {
			// The namespace of the assigned identifiers is the broker's. A client that chooses one of them could take over the client that holds
			// it, or get its namespace under TopicPrefixAuthorizer, so the server rejects the identifier (MQTT-3.1.3-9). The hyphen puts it outside
			// the letters and digits that a server MUST allow (MQTT-3.1.3-5).
			RefuseConnection(index, ConnectReturnCode::IdentifierRejected);
			return;
		} else {
			CopyIdentifier(index, connect.clientIdentifier);
		}

		// The authenticator (section 3.1.4, step 3). It gets the identifier the connection uses, an assigned one included. A refusal is 0x04 for a bad
		// user name or password, and 0x05 for any other result, since the spec's codes for the rest are the broker's own (see BrokerAuthentication.h).
		// It comes before the takeover, so the refused client does not close the connection of the client that holds the identifier.
		if constexpr (authenticationEnabled) {
			ConnectReturnCode verdict = authenticator.Authenticate(IdentifierOf(index), connect.userName, connect.password);
			if (verdict != ConnectReturnCode::Accepted) {
				statistics.authenticationRefusals++;
				ConnectReturnCode refusal = ConnectReturnCode::NotAuthorized;
				if (verdict == ConnectReturnCode::BadUserNameOrPassword) {
					refusal = ConnectReturnCode::BadUserNameOrPassword;
				}

				RefuseConnection(index, refusal);
				return;
			}
		}

		// A will that does not fit the slot is refused before the takeover, so a CONNECT that fails does not close the older connection. Section
		// 3.2.2.3 has no code for a will that is too large, so Server unavailable (0x03) is the closest one. The refusal is counted in willsRefused.
		if constexpr (willEnabled) {
			if (connect.will.has_value() && !WillFitsStorage(*connect.will)) {
				statistics.willsRefused++;
				RefuseConnection(index, ConnectReturnCode::ServerUnavailable);
				return;
			}
		}

		// A will whose topic the authorizer refuses for this client is refused at once, with Not authorized (0x05), since section 3.1.4, step 3
		// allows the authorization checks at CONNECT. The will is not checked again when it is published (see BrokerAuthentication.h).
		if constexpr (authorizationEnabled && willEnabled) {
			if (connect.will.has_value() && !authorizer.MayPublish(IdentifierOf(index), connect.will->topic)) {
				statistics.willPolicyRefusals++;
				RefuseConnection(index, ConnectReturnCode::NotAuthorized);
				return;
			}
		}

		// The client that holds the identifier is closed before the CONNACK (MQTT-3.1.4-2). The takeover is not an error, so it is not counted,
		// and the old connection's will is kept for its publication.
		CloseOlderConnection(index);

		// The session of the identifier (sections 3.1.2.4 and 3.2.2.2, see Sessions). It comes after the takeover, so the older connection's pool entries
		// are freed before the restore. Without a store that keeps sessions, Session Present is 0, as before.
		bool sessionPresent = false;
		if constexpr (sessionEnabled) {
			ConnectReturnCode sessionVerdict = AttachSession(index, connect.cleanSession, sessionPresent);
			if (sessionVerdict != ConnectReturnCode::Accepted) {
				RefuseConnection(index, sessionVerdict);
				return;
			}
		}

		ResultStatus status = SendConnectAcknowledge(index, sessionPresent, ConnectReturnCode::Accepted);
		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
			return;
		}

		Slot& slot = slots[index];
		slot.state = SlotState::connected;
		slot.keepAliveSeconds = connect.keepAliveSeconds;
		statistics.accepted++;

		// The will is kept once the connection is accepted, so a CONNECT whose CONNACK failed leaves no will behind.
		if constexpr (willEnabled) {
			if (connect.will.has_value()) {
				CopyWill(index, *connect.will);
			}
		}

		// The resume (Sessions, and section 4.4): the messages of the stored session are resent after the CONNACK. It runs after the will is copied, since a
		// write that fails here closes the connection, and the will of a closed connection is published.
		if constexpr (messagesEnabled) {
			if (IsAttached(index)) {
				ResendStoredMessages(index);
			}
		}
	}


	// Sends a CONNACK that refuses the connection, then closes it. The status of the write does not change the close: the connection is closed
	// either way, and it is counted as refused.
	void RefuseConnection(std::size_t index, ConnectReturnCode code) {
		SendConnectAcknowledge(index, false, code);
		CloseSlot(index, CloseCause::refused);
	}


	// Writes a CONNACK with the Session Present flag and the return code given. The packet is encoded in the shared send buffer.
	ResultStatus SendConnectAcknowledge(std::size_t index, bool sessionPresent, ConnectReturnCode code) {
		ConnectAcknowledgePacket packet;
		packet.sessionPresent = sessionPresent;
		packet.code = static_cast<uint8>(code);
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		return Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
	}


	// Writes bytes to a slot's connection within writeTimeoutMs. The caller closes the slot on a failure.
	ResultStatus Send(std::size_t index, std::span<const uint8> bytes) {
		return slots[index].connection->Write(bytes, writeTimeoutMs);
	}


	// Handles a packet of a connected slot.
	void HandleConnectedPacket(std::size_t index) {
		PacketType type = slots[index].receiver.GetPacket().header.type;
		if (type == PacketType::PingRequest) {
			HandlePingRequest(index);
		} else if (type == PacketType::Disconnect) {
			HandleDisconnect(index);
		} else if (IsNeverReceivedByServer(type)) {
			CloseSlot(index, CloseCause::protocolError);
		} else if (type == PacketType::Publish) {
			HandlePublish(index);
		} else if (type == PacketType::Subscribe) {
			HandleSubscribe(index);
		} else if (type == PacketType::Unsubscribe) {
			HandleUnsubscribe(index);
		} else if (type == PacketType::PublishAcknowledge) {
			HandlePublishAcknowledgement(index);
		} else if (type == PacketType::PublishReceived) {
			HandlePublishReceived(index);
		} else if (type == PacketType::PublishRelease) {
			HandlePublishRelease(index);
		} else if (type == PacketType::PublishComplete) {
			HandlePublishComplete(index);
		} else {
			CloseSlot(index, CloseCause::protocolError);
		}
	}


	// The packets that a server must never receive: a second CONNECT (MQTT-3.1.0-2), and the packets that only a server sends (CONNACK,
	// PINGRESP, SUBACK and UNSUBACK; section 2.2.1, Table 2.1). A packet of this kind is a protocol violation (section 4.8, MQTT-4.8.0-1).
	static bool IsNeverReceivedByServer(PacketType type) {
		return type == PacketType::Connect || type == PacketType::ConnectAcknowledge || type == PacketType::PingResponse ||
			type == PacketType::SubscribeAcknowledge || type == PacketType::UnsubscribeAcknowledge;
	}


	// A PINGREQ is answered with a PINGRESP (section 3.12.4). A malformed PINGREQ is a protocol error.
	void HandlePingRequest(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		Result<PingRequestPacket> request = PingRequestPacket::Decode(version, packet.header.flags, packet.body);
		if (request.IsErr()) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		PingResponsePacket response;
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = response.Encode(version, writer);
		if (status == ResultStatus::ok) {
			status = Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		}

		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
		}
	}


	// A DISCONNECT closes the connection, and nothing is sent (section 3.14.4). The will of the connection is discarded, not published
	// (MQTT-3.1.2-10, MQTT-3.14.4-3). A malformed DISCONNECT is a protocol error, and its will is published as for any other protocol error.
	void HandleDisconnect(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		Result<DisconnectPacket> disconnect = DisconnectPacket::Decode(version, packet.header.flags, packet.body);
		if (disconnect.IsErr()) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		CloseSlot(index, CloseCause::disconnect);
	}


	// PUBACK answers a PUBLISH that the server sent at QoS 1 (section 3.4). Its Packet Identifier must be one that is in flight to this client
	// (MQTT-2.3.1-6), and the entry must be a QoS 1 entry, which is awaitingAcknowledge. A PUBACK for an identifier that is not in flight, or for a
	// QoS 2 entry, closes the connection as a protocol error (MQTT-4.8.0-1, section 4.8): a client must not send a packet that answers nothing, and the
	// broker has no other way to tell it. A matching PUBACK frees the identifier, and it is counted. Without the QoS 1 module the broker sends no
	// PUBLISH at QoS 1, so every PUBACK closes the connection, as before.
	void HandlePublishAcknowledgement(std::size_t index) {
		if constexpr (qualityOfServiceEnabled) {
			const Packet& packet = slots[index].receiver.GetPacket();
			Result<PublishResponsePacket> acknowledge = PublishResponsePacket::Decode(version, PacketType::PublishAcknowledge, packet.header.flags, packet.body);
			if (acknowledge.IsErr()) {
				CloseSlot(index, CloseCause::protocolError);
				return;
			}

			uint16 identifier = acknowledge.Value().packetIdentifier;
			InFlightStorageType& table = slots[index].inFlight;
			std::size_t position = FindInFlight(table, identifier);
			if (position == table.count || StateOf(table, position) != BrokerOutboundState::awaitingAcknowledge) {
				CloseSlot(index, CloseCause::protocolError);
				return;
			}

			RemoveInFlightAt(table, position);
			statistics.acknowledgementsReceived++;
			if constexpr (messagesEnabled) {
				ForgetStoredMessage(index, identifier);
				static_cast<void>(DrainQueued(index));
			}
		} else {
			CloseSlot(index, CloseCause::protocolError);
		}
	}


	// PUBREC answers a QoS 2 PUBLISH that the server sent (section 3.5, and section 4.3.3, MQTT-4.3.3-1). Its identifier must be an entry in flight,
	// and the entry must be awaitingReceived: a PUBREC for an identifier that is not in flight, for a QoS 1 entry, or for an entry that already had its
	// PUBREC (a second one) closes the connection as a protocol error (MQTT-4.8.0-1). The entry then waits for its PUBCOMP, and the broker sends PUBREL
	// with the same identifier (MQTT-2.3.1-6, section 3.6). Without the QoS 2 module the broker sends no QoS 2 PUBLISH, so the connection is closed.
	void HandlePublishReceived(std::size_t index) {
		if constexpr (qualityOfServiceTwoEnabled) {
			const Packet& packet = slots[index].receiver.GetPacket();
			Result<PublishResponsePacket> received = PublishResponsePacket::Decode(version, PacketType::PublishReceived, packet.header.flags, packet.body);
			if (received.IsErr()) {
				CloseSlot(index, CloseCause::protocolError);
				return;
			}

			uint16 identifier = received.Value().packetIdentifier;
			InFlightStorageType& table = slots[index].inFlight;
			std::size_t position = FindInFlight(table, identifier);
			if (position == table.count || StateOf(table, position) != BrokerOutboundState::awaitingReceived) {
				CloseSlot(index, CloseCause::protocolError);
				return;
			}

			SetStateOf(table, position, BrokerOutboundState::awaitingComplete);
			if constexpr (messagesEnabled) {
				SetStoredMessageState(index, identifier, BrokerMessageState::awaitingComplete);
			}

			ResultStatus status = SendPublishResponse(index, PacketType::PublishRelease, identifier);
			if (status != ResultStatus::ok) {
				CloseSlot(index, CloseCause::transportError);
			}
		} else {
			CloseSlot(index, CloseCause::protocolError);
		}
	}


	// PUBCOMP ends a QoS 2 message that the server sent (section 3.7, and section 4.3.3, MQTT-4.3.3-1). Its identifier must be an entry in the state
	// awaitingComplete, which is after its PUBREC and PUBREL. A PUBCOMP for an identifier that is not in flight, for an entry that still awaits its
	// PUBREC (awaitingReceived), or for a QoS 1 entry closes the connection as a protocol error (MQTT-4.8.0-1). A matching PUBCOMP frees the entry,
	// and the identifier is then free for reuse (MQTT-2.3.1-3). It is counted in pubcompsReceived.
	void HandlePublishComplete(std::size_t index) {
		if constexpr (qualityOfServiceTwoEnabled) {
			const Packet& packet = slots[index].receiver.GetPacket();
			Result<PublishResponsePacket> complete = PublishResponsePacket::Decode(version, PacketType::PublishComplete, packet.header.flags, packet.body);
			if (complete.IsErr()) {
				CloseSlot(index, CloseCause::protocolError);
				return;
			}

			InFlightStorageType& table = slots[index].inFlight;
			std::size_t position = FindInFlight(table, complete.Value().packetIdentifier);
			if (position == table.count || StateOf(table, position) != BrokerOutboundState::awaitingComplete) {
				CloseSlot(index, CloseCause::protocolError);
				return;
			}

			RemoveInFlightAt(table, position);
			statistics.pubcompsReceived++;
			if constexpr (messagesEnabled) {
				ForgetStoredMessage(index, complete.Value().packetIdentifier);
				static_cast<void>(DrainQueued(index));
			}
		} else {
			CloseSlot(index, CloseCause::protocolError);
		}
	}


	// The index of an identifier in the slot's in-flight table, or the count of the table when it is not there.
	static std::size_t FindInFlight(const InFlightStorageType& table, uint16 identifier) requires qualityOfServiceEnabled {
		for (std::size_t position = 0U; position < table.count; position++) {
			if (table.identifiers[position] == identifier) {
				return position;
			}
		}

		return table.count;
	}


	// The state of the entry at position. Without the QoS 2 module every entry is a QoS 1 entry, so the state is awaitingAcknowledge.
	static BrokerOutboundState StateOf(const InFlightStorageType& table, std::size_t position) {
		if constexpr (qualityOfServiceTwoEnabled) {
			return table.states[position];
		} else {
			static_cast<void>(table);
			static_cast<void>(position);
			return BrokerOutboundState::awaitingAcknowledge;
		}
	}


	// Sets the state of the entry at position. Without the QoS 2 module there is no state to keep, so nothing is stored.
	static void SetStateOf(InFlightStorageType& table, std::size_t position, BrokerOutboundState state) {
		if constexpr (qualityOfServiceTwoEnabled) {
			table.states[position] = state;
		} else {
			static_cast<void>(table);
			static_cast<void>(position);
			static_cast<void>(state);
		}
	}


	// Frees the entry at position of the in-flight table. The last entry takes its place, so the order of the table is not kept, and nothing else
	// depends on it. Its state moves with it.
	static void RemoveInFlightAt(InFlightStorageType& table, std::size_t position) requires qualityOfServiceEnabled {
		table.count--;
		table.identifiers[position] = table.identifiers[table.count];
		SetStateOf(table, position, StateOf(table, table.count));
	}


	// Takes the next Packet Identifier of a slot for a PUBLISH at QoS 1 or QoS 2 (section 2.3.1, MQTT-2.3.1-2). It starts at 1, skips 0, goes from 65535
	// back to 1, and skips the identifiers still in flight. The caller has checked that the window has room, so a free identifier exists, and
	// the identifier is put in the table, where it stays until its PUBACK or PUBCOMP, or the close of the slot. A QoS 1 entry starts as
	// awaitingAcknowledge, and a QoS 2 entry as awaitingReceived (section 4.3.3).
	uint16 TakePacketIdentifier(std::size_t index, QualityOfService quality) requires qualityOfServiceEnabled {
		InFlightStorageType& table = slots[index].inFlight;
		uint16 candidate = table.nextIdentifier;
		while (FindInFlight(table, candidate) != table.count) {
			candidate = NextPacketIdentifier(candidate);
		}

		table.nextIdentifier = NextPacketIdentifier(candidate);
		table.identifiers[table.count] = candidate;
		if (quality == QualityOfService::ExactlyOnce) {
			SetStateOf(table, table.count, BrokerOutboundState::awaitingReceived);
		} else {
			SetStateOf(table, table.count, BrokerOutboundState::awaitingAcknowledge);
		}

		table.count++;
		return candidate;
	}


	// The identifier after one of the range 1 to 65535: the next one, and 1 after 65535, since 0 is never used.
	static uint16 NextPacketIdentifier(uint16 identifier) {
		if (identifier == BrokerMaximumPacketIdentifier) {
			return 1U;
		}

		return static_cast<uint16>(identifier + 1U);
	}


	// Empties the in-flight table of a slot, and restarts its identifiers at 1. It runs at every close of the slot: nothing is resent within a
	// connection (section 4.4), so the messages in flight are not kept for the next one.
	void ClearInFlight(std::size_t index) {
		if constexpr (qualityOfServiceEnabled) {
			InFlightStorageType& table = slots[index].inFlight;
			table.count = 0U;
			table.nextIdentifier = 1U;
		}
	}


	// Empties the inbound table of a slot. It runs at every close. Without a session store the QoS 2 identifiers of a closed connection are not kept, so a
	// PUBLISH that comes with one of them after a reconnect is a new message (MQTT-4.3.3-2). With a store that keeps the session, the identifiers are kept
	// there, and AttachSession restores them into the table of the next Clean Session 0 connection (see Sessions).
	void ClearInbound(std::size_t index) {
		if constexpr (qualityOfServiceTwoEnabled) {
			slots[index].inbound.identifiers.fill(0U);
		}
	}


	// Attaches the connection of a slot to the session of its identifier (sections 3.1.2.4, 3.2.2.2 and 4.1, MQTT-3.1.2-6, MQTT-3.2.2-1, MQTT-3.2.2-2 and
	// MQTT-3.2.2-3). A CONNECT with Clean Session 1 discards the stored session. With Clean Session 0 it resumes the stored session, with its
	// subscriptions and its held QoS 2 identifiers restored, and Session Present is 1; without one it creates an empty session, and Session Present is
	// 0. An identifier that is assigned has no stored session. A restore or a creation that fails returns Server unavailable (0x03), and the stored
	// session is left as it was (see Sessions). It is counted in sessionsRefused, and the caller refuses the connection.
	ConnectReturnCode AttachSession(std::size_t index, bool cleanSession, bool& sessionPresent) requires sessionEnabled {
		BrokerSessionAttachment<sessionEnabled>& attachment = slots[index].attachment;
		std::string_view identifier = IdentifierOf(index);
		std::optional<std::size_t> stored = sessionStore.Find(identifier);
		sessionPresent = false;
		if (cleanSession) {
			if (stored.has_value()) {
				sessionStore.Discard(*stored);
				statistics.sessionsDiscarded++;
			}

			attachment.attached = false;
			return ConnectReturnCode::Accepted;
		}

		// A stored session that has expired is discarded here, before the resume, since the expiry is what the stored session is kept for (Sessions).
		if constexpr (sessionExpiryEnabled) {
			if (stored.has_value() && IsSessionExpired(*stored, identifier, Now())) {
				sessionStore.Discard(*stored);
				statistics.sessionsExpired++;
				stored.reset();
			}
		}

		if (stored.has_value()) {
			if (!RestoreSession(index, *stored)) {
				statistics.sessionsRefused++;
				return ConnectReturnCode::ServerUnavailable;
			}

			attachment.handle = *stored;
			attachment.attached = true;
			sessionPresent = true;
			statistics.sessionsResumed++;
			if constexpr (sessionExpiryEnabled) {
				sessionStore.SetLastSeen(*stored, Now());
			}

			return ConnectReturnCode::Accepted;
		}

		Result<std::size_t> created = CreateStoredSession(identifier);
		if (created.IsErr()) {
			statistics.sessionsRefused++;
			return ConnectReturnCode::ServerUnavailable;
		}

		attachment.handle = created.Value();
		attachment.attached = true;
		statistics.sessionsCreated++;
		if constexpr (sessionExpiryEnabled) {
			sessionStore.SetLastSeen(created.Value(), Now());
		}

		return ConnectReturnCode::Accepted;
	}


	// Creates the stored session of an identifier. When the store is full, and the expiry is on, the expired sessions are discarded first and Create
	// is tried once more (Sessions). Without the expiry the store's answer is the answer.
	Result<std::size_t> CreateStoredSession(std::string_view identifier) requires sessionEnabled {
		Result<std::size_t> created = sessionStore.Create(identifier);
		if constexpr (sessionExpiryEnabled) {
			if (created.IsErr() && created.Error() == ResultStatus::filled) {
				DiscardExpiredSessions(Now());
				return sessionStore.Create(identifier);
			}
		}

		return created;
	}


	// Restores a stored session into a slot: its subscriptions go to the pool with their grants, and its held QoS 2 identifiers to the inbound table. When
	// either cannot hold it, the restore is rolled back, and the stored session is left as it was, since the store is only read.
	bool RestoreSession(std::size_t index, std::size_t handle) requires sessionEnabled {
		bool restored = RestoreSubscriptions(index, handle) && RestoreInbound(index, handle);
		if constexpr (messagesEnabled) {
			restored = restored && RestoreWindow(index, handle);
		}

		if (!restored) {
			RollbackSession(index);
			return false;
		}

		// The refused filters leave the store only now, after the restore has succeeded, so a restore that fails keeps the store as it was.
		if constexpr (authorizationEnabled) {
			RemoveRefusedSubscriptions(index, handle);
		}

		return true;
	}


	// Puts each stored message that is not queued into the window of the slot, with its identifier and its state, so that a new identifier skips it
	// (section 2.3.1, and BrokerSessionStore.h, rule 16). A store that holds more of them than the window has room for fails the restore, and the caller
	// refuses the connection with 0x03: the build changed between boots, and the window is the broker's own bound (see Sessions).
	bool RestoreWindow(std::size_t index, std::size_t handle) requires messagesEnabled {
		if (sessionStore.GetInFlightMessageCount(handle) > inFlightPerClient) {
			return false;
		}

		InFlightStorageType& table = slots[index].inFlight;
		table.count = 0U;
		std::size_t messageCount = sessionStore.GetMessageCount(handle);
		for (std::size_t position = 0U; position < messageCount; position++) {
			BrokerMessage message = sessionStore.GetMessage(handle, position);
			if (message.state == BrokerMessageState::queued) {
				continue;
			}

			table.identifiers[table.count] = message.packetIdentifier;
			SetStateOf(table, table.count, ToOutboundState(message.state));
			table.count++;
		}

		return true;
	}


	// True when the slot may take one more entry under the per-client cap (MQTT-3.8.4-5). It counts the entries of the slot in the pool, so a slot with
	// perClient entries has no room, and the caller refuses the filter with 0x80 or the restore with 0x03.
	bool WithinSubscriptionCap(std::size_t index) const requires subscriptionCapEnabled {
		return subscriptions.CountEntries(index) < subscriptionPerClient;
	}


	// Puts each stored subscription that the authorizer allows now in a free entry of the pool for the slot (section 3.9.3, the same check as SUBSCRIBE).
	// A filter longer than the pool's filter, a slot at the per-client cap, or no free entry for an allowed one, fails the restore, so a stored session with
	// more filters than the cap is refused with 0x03 (Sessions). A filter the authorizer refuses gets no entry, and it is left for
	// RemoveRefusedSubscriptions, which removes it from the store once the restore has succeeded (Sessions).
	bool RestoreSubscriptions(std::size_t index, std::size_t handle) requires sessionEnabled {
		bool restored = true;
		sessionStore.ForEachSubscription(handle, [this, index, &restored](std::string_view filter, QualityOfService granted) {
			if (!restored) {
				return;
			}

			if (filter.size() > subscriptionMaxFilterLength) {
				restored = false;
				return;
			}

			if constexpr (authorizationEnabled) {
				if (!authorizer.MaySubscribe(IdentifierOf(index), filter)) {
					return;
				}
			}

			if constexpr (subscriptionCapEnabled) {
				if (!WithinSubscriptionCap(index)) {
					restored = false;
					return;
				}
			}

			typename SubscriptionPoolType::Entry* entry = subscriptions.FindFreeEntry();
			if (entry == nullptr) {
				restored = false;
				return;
			}

			subscriptions.Store(*entry, index, filter, granted);
		});
		return restored;
	}


	// Removes from the store each filter that the authorizer refused at the restore, and counts it in subscribePolicyRefusals (MQTT 3.9.3). After
	// RestoreSubscriptions, the pool holds the allowed filters of the slot, so a stored filter without an entry is a refused one. The store is not
	// changed during a walk: the walk finds the first refused filter and copies it out, the store removes it after the walk, and the walk runs again
	// until none is left. So a store with k refused filters is walked k + 1 times. Each filter fits the pool, since the restore checked the length first.
	// A refused filter does not refuse the CONNECT, and its queued messages are still delivered (Sessions).
	void RemoveRefusedSubscriptions(std::size_t index, std::size_t handle) requires (sessionEnabled && authorizationEnabled) {
		std::array<char, subscriptionMaxFilterLength> refused{};
		while (true) {
			bool found = false;
			std::size_t refusedLength = 0U;
			sessionStore.ForEachSubscription(handle, [this, index, &found, &refused, &refusedLength](std::string_view filter, QualityOfService granted) {
				static_cast<void>(granted);
				if (found || subscriptions.FindEntry(index, filter) != nullptr) {
					return;
				}

				found = true;
				refusedLength = filter.size();
				std::copy(filter.begin(), filter.end(), refused.begin());
			});
			if (!found) {
				break;
			}

			sessionStore.RemoveSubscription(handle, std::string_view(refused.data(), refusedLength));
			statistics.subscribePolicyRefusals++;
		}
	}


	// Puts each held QoS 2 identifier of the stored session in a free entry of the slot's inbound table. A full table fails the restore. Without the QoS 2
	// module there are no such identifiers, so nothing is restored.
	bool RestoreInbound(std::size_t index, std::size_t handle) requires sessionEnabled {
		bool restored = true;
		if constexpr (qualityOfServiceTwoEnabled) {
			sessionStore.ForEachInbound(handle, [this, index, &restored](uint16 packetIdentifier) {
				if (!restored) {
					return;
				}

				std::size_t position = FindFreeInbound(index);
				if (position == inFlightPerClient) {
					restored = false;
					return;
				}

				slots[index].inbound.identifiers[position] = packetIdentifier;
			});
		}

		return restored;
	}


	// Frees what a restore put in a slot: its pool entries, its inbound identifiers and its window. The slot's own tables are the ones of the connection.
	void RollbackSession(std::size_t index) requires sessionEnabled {
		subscriptions.RemoveSlot(index);
		ClearInbound(index);
		ClearInFlight(index);
	}


	// True when the stored session of the identifier is offline and idle for the expiry time (Sessions). It is offline when no connected client holds
	// its identifier, and it is idle when now is sessionExpiryMs or more after its last-seen time. The difference is the wrap-safe check of Ticks.h.
	bool IsSessionExpired(std::size_t session, std::string_view identifier, uint32 now) const requires sessionExpiryEnabled {
		return !IsOnline(identifier) && Ticks::Elapsed(now, sessionStore.GetLastSeen(session), sessionExpiryMs);
	}


	// True when a connected client holds the identifier. A slot that waits for its CONNECT, or whose will waits for its publication, is not connected.
	bool IsOnline(std::string_view identifier) const requires sessionExpiryEnabled {
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state == SlotState::connected && IdentifierOf(index) == identifier) {
				return true;
			}
		}

		return false;
	}


	// Runs the scan for expired sessions when its interval has passed (Sessions). It is called from Poll, at the safe point of each pass.
	void ExpireIdleSessions() requires sessionExpiryEnabled {
		uint32 now = Now();
		if (!Ticks::Elapsed(now, expiry.lastScanMs, sessionScanIntervalMs)) {
			return;
		}

		expiry.lastScanMs = now;
		DiscardExpiredSessions(now);
	}


	// Discards every expired session. It discards one session per walk of the store, since a walk may not change the store, so the cost is a walk for
	// each session that it discards.
	void DiscardExpiredSessions(uint32 now) requires sessionExpiryEnabled {
		while (DiscardOneExpiredSession(now)) {
		}
	}


	// Discards the first expired session that the walk finds, and counts it in sessionsExpired. It returns false when no session is expired.
	bool DiscardOneExpiredSession(uint32 now) requires sessionExpiryEnabled {
		bool found = false;
		std::size_t expired = 0U;
		sessionStore.ForEachSession([this, now, &found, &expired](std::size_t session, std::string_view identifier) {
			if (found || !IsSessionExpired(session, identifier, now)) {
				return;
			}

			found = true;
			expired = session;
		});
		if (!found) {
			return false;
		}

		sessionStore.Discard(expired);
		statistics.sessionsExpired++;
		return true;
	}


	// Stores a subscription of a connection that is attached to a session, or replaces its grant (MQTT-3.8.4-3). A connection with no stored session
	// has nothing to store, so it returns true. It returns false when the store refuses, and the caller then gives the filter 0x80.
	bool StoreSubscription(std::size_t index, std::string_view filter, QualityOfService granted) requires sessionEnabled {
		const BrokerSessionAttachment<sessionEnabled>& attachment = slots[index].attachment;
		if (!attachment.attached) {
			return true;
		}

		return sessionStore.AddSubscription(attachment.handle, filter, granted) == ResultStatus::ok;
	}


	// A filter that the store refused gets 0x80 (section 3.8.4). It is removed from the pool and from the store, so the two agree, and it is counted in
	// subscribeRefusals. The filter may have an entry from an earlier grant, which the store may still hold, so both are removed.
	uint8 RefuseStoredSubscription(std::size_t index, std::string_view filter) requires sessionEnabled {
		statistics.subscribeRefusals++;
		subscriptions.RemoveFilter(index, filter);
		RemoveStoredSubscription(index, filter);
		return static_cast<uint8>(SubscribeReturnCode::Failure);
	}


	// Removes a subscription from the stored session of an attached connection.
	void RemoveStoredSubscription(std::size_t index, std::string_view filter) requires sessionEnabled {
		const BrokerSessionAttachment<sessionEnabled>& attachment = slots[index].attachment;
		if (attachment.attached) {
			sessionStore.RemoveSubscription(attachment.handle, filter);
		}
	}


	// Holds a new QoS 2 identifier of an attached connection in the store (BrokerSessionStore.h, rule 8). It returns false when the store is full, and the
	// caller closes the connection as a full inbound table is closed, before anything is routed.
	bool HoldStoredInbound(std::size_t index, uint16 packetIdentifier) requires sessionEnabled {
		const BrokerSessionAttachment<sessionEnabled>& attachment = slots[index].attachment;
		if (!attachment.attached) {
			return true;
		}

		return sessionStore.HoldInbound(attachment.handle, packetIdentifier) == ResultStatus::ok;
	}


	// Releases a QoS 2 identifier of an attached connection, when its PUBREL frees it.
	void ReleaseStoredInbound(std::size_t index, uint16 packetIdentifier) requires sessionEnabled {
		const BrokerSessionAttachment<sessionEnabled>& attachment = slots[index].attachment;
		if (attachment.attached) {
			sessionStore.ReleaseInbound(attachment.handle, packetIdentifier);
		}
	}


	// True when the slot's connection is attached to its stored session, so that the messages it sends are kept in the store (Sessions). A connection
	// without a stored session, a Clean Session 1 one included, keeps none, and its messages follow the window rule of HasWindowRoom.
	bool IsAttached(std::size_t index) const requires messagesEnabled {
		return slots[index].attachment.attached;
	}


	// The state a message is in once it is sent at the QoS given (BrokerSessionStore.h, rule 14): a QoS 2 message waits for its PUBREC, and a QoS 1 message
	// for its PUBACK.
	static BrokerMessageState SentStateOf(QualityOfService quality) requires messagesEnabled {
		if (quality == QualityOfService::ExactlyOnce) {
			return BrokerMessageState::awaitingReceived;
		}

		return BrokerMessageState::awaitingAcknowledge;
	}


	// The state of a window entry for a stored message that is sent (the states of Broker.h, Outbound QoS 2). A queued message is never in a window.
	static BrokerOutboundState ToOutboundState(BrokerMessageState state) requires messagesEnabled {
		if (state == BrokerMessageState::awaitingReceived) {
			return BrokerOutboundState::awaitingReceived;
		}

		if (state == BrokerMessageState::awaitingComplete) {
			return BrokerOutboundState::awaitingComplete;
		}

		return BrokerOutboundState::awaitingAcknowledge;
	}


	// Stores a queued copy of a message for the attached session of the slot. The result is the store's, and the broker counts a refusal (see QueueOnlineMessage).
	ResultStatus AddStoredMessage(std::size_t index, std::string_view topic, std::span<const uint8> payload, QualityOfService quality, bool retain) requires messagesEnabled {
		BrokerMessage message;
		message.quality = quality;
		message.retain = retain;
		message.topic = topic;
		message.payload = payload;
		return sessionStore.AddMessage(slots[index].attachment.handle, message);
	}


	// Frees the stored message with the identifier of the attached session, when it is attached. It runs when the client acknowledges the message.
	void ForgetStoredMessage(std::size_t index, uint16 packetIdentifier) requires messagesEnabled {
		if (IsAttached(index)) {
			sessionStore.RemoveMessage(slots[index].attachment.handle, packetIdentifier);
		}
	}


	// Sets the state of the stored message with the identifier, when the slot is attached to a session.
	void SetStoredMessageState(std::size_t index, uint16 packetIdentifier, BrokerMessageState state) requires messagesEnabled {
		if (IsAttached(index)) {
			sessionStore.SetMessageState(slots[index].attachment.handle, packetIdentifier, state);
		}
	}


	// True when the window of the slot has room for one more message. Unlike HasWindowRoom it counts nothing: a stored message that waits for the window is
	// queued in the store, and it is not dropped (Sessions).
	bool HasStoredWindowRoom(std::size_t index) const requires messagesEnabled {
		return slots[index].inFlight.count < inFlightPerClient;
	}


	// Queues a message for an attached session that is connected: it is stored as queued, and then the queue is sent as far as the window has room (the
	// order of the queue is the order of the store, MQTT 4.6). A store that is full refuses the message, and the message is not sent to the session either:
	// a sent message that the store does not hold could not be resent after a reconnect (MQTT-4.4.0-1). It is counted in messagesDroppedStoreFull. It
	// returns false when a write closed the slot.
	bool QueueOnlineMessage(std::size_t index, std::string_view topic, std::span<const uint8> payload, QualityOfService quality, bool retain) requires messagesEnabled {
		if (AddStoredMessage(index, topic, payload, quality, retain) != ResultStatus::ok) {
			statistics.messagesDroppedStoreFull++;
			return true;
		}

		return DrainQueued(index);
	}


	// Routes a message to the sessions that are offline: a stored session with no connected client that holds its identifier (BrokerSessionStore.h, rule
	// 17). Each one gets the highest grant of its matching subscriptions, the message goes at the lower of its QoS and that grant (MQTT-3.3.5-1), and a
	// message at QoS 0 is not stored (the optional rule of MQTT 3.1.2.4 is not used). A message at QoS 1 or QoS 2 is added as queued. A full store drops it
	// and counts it. The cost is one check of the connected slots and one walk of the subscriptions per stored session, for each message routed.
	void RouteToOfflineSessions(std::string_view topic, std::span<const uint8> payload, QualityOfService quality) requires messagesEnabled {
		sessionStore.ForEachSession([this, topic, payload, quality](std::size_t session, std::string_view identifier) {
			if (IsConnectedIdentifier(identifier)) {
				return;
			}

			QualityOfService highest = QualityOfService::AtMostOnce;
			sessionStore.ForEachSubscription(session, [topic, &highest](std::string_view filter, QualityOfService granted) {
				if (Topic::Matches(filter, topic) && granted > highest) {
					highest = granted;
				}
			});

			QualityOfService sentQuality = LowerQuality(quality, highest);
			if (sentQuality == QualityOfService::AtMostOnce) {
				return;
			}

			BrokerMessage message;
			message.quality = sentQuality;
			message.topic = topic;
			message.payload = payload;
			if (sessionStore.AddMessage(session, message) == ResultStatus::ok) {
				statistics.messagesQueuedOffline++;
			} else {
				statistics.messagesDroppedStoreFull++;
			}
		});
	}


	// Sends the queued messages of an attached slot in their order, for as long as its window has room. Each one takes a fresh identifier, and it is marked
	// sent in the store once the write is done, so a write that fails leaves it queued. It returns false when a write closed the slot.
	bool DrainQueued(std::size_t index) requires messagesEnabled {
		if (!IsAttached(index)) {
			return true;
		}

		std::size_t handle = slots[index].attachment.handle;
		std::size_t position = 0U;
		while (position < sessionStore.GetMessageCount(handle)) {
			BrokerMessage message = sessionStore.GetMessage(handle, position);
			if (message.state == BrokerMessageState::queued) {
				if (!HasStoredWindowRoom(index)) {
					return true;
				}

				uint16 identifier = TakePacketIdentifier(index, message.quality);
				if (!WriteStoredMessage(index, message, identifier, false)) {
					return false;
				}

				sessionStore.MarkMessageSent(handle, position, identifier, SentStateOf(message.quality));
				statistics.messagesDelivered++;
				CountSentAtQuality(message.quality);
				if constexpr (retainedEnabled) {
					if (message.retain) {
						statistics.retainedSent++;
					}
				}
			}

			position++;
		}

		return true;
	}


	// Writes one stored message to a slot with the identifier and the DUP flag given. A write that fails closes the slot, and returns false. The views of the
	// message are the store's, so the caller writes before it changes the store.
	bool WriteStoredMessage(std::size_t index, const BrokerMessage& message, uint16 identifier, bool duplicate) requires messagesEnabled {
		PublishPacket outgoing;
		outgoing.topic = message.topic;
		outgoing.payload = message.payload;
		outgoing.quality = message.quality;
		outgoing.retain = message.retain;
		outgoing.duplicate = duplicate;
		outgoing.packetIdentifier = identifier;
		if (WritePublish(index, outgoing) != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
			return false;
		}

		return true;
	}


	// The resend of a resumed session (section 4.4, MQTT-4.4.0-1). The messages that are in flight are resent in their order with DUP 1 and their own identifiers
	// (MQTT-3.3.1-1), and a PUBREL for each one that waits for its PUBCOMP. Then the queued messages are sent as new PUBLISH packets as far as the window has
	// room. A write that fails closes the connection, and the store keeps every message, since nothing is changed in it on a failure.
	void ResendStoredMessages(std::size_t index) requires messagesEnabled {
		std::size_t handle = slots[index].attachment.handle;
		std::size_t messageCount = sessionStore.GetMessageCount(handle);
		for (std::size_t position = 0U; position < messageCount; position++) {
			BrokerMessage message = sessionStore.GetMessage(handle, position);
			if (message.state == BrokerMessageState::awaitingAcknowledge || message.state == BrokerMessageState::awaitingReceived) {
				if (!WriteStoredMessage(index, message, message.packetIdentifier, true)) {
					return;
				}

				statistics.messagesResent++;
			} else if (message.state == BrokerMessageState::awaitingComplete) {
				if (SendPublishResponse(index, PacketType::PublishRelease, message.packetIdentifier) != ResultStatus::ok) {
					CloseSlot(index, CloseCause::transportError);
					return;
				}
			}
		}

		static_cast<void>(DrainQueued(index));
	}


	// True when a message at the given QoS may be sent to the slot now. At QoS 1 or QoS 2 the window must have room, which is a free identifier. A
	// message that does not fit the window is not sent to the slot, and it is counted in messagesWindowFull (section 2.3.1: the identifiers in
	// flight are the window). A QoS 0 message always may be sent. The broker does not downgrade it, since that breaks the rule of the delivery.
	bool HasWindowRoom(std::size_t index, QualityOfService quality) {
		if constexpr (qualityOfServiceEnabled) {
			if (quality != QualityOfService::AtMostOnce && slots[index].inFlight.count >= inFlightPerClient) {
				statistics.messagesWindowFull++;
				return false;
			}
		}

		return true;
	}


	// A PUBLISH from a client (sections 3.3 and 4.3). Decode checks the flags, the Topic Name (MQTT-3.3.2-2: no wildcard, and MQTT-4.7.3-1: at
	// least one character) and the Packet Identifier, and a failure closes the connection as a protocol error. The message is then handled by
	// its QoS:
	//   0: it is routed.
	//   1: PUBACK with its packet identifier is written, which is the server taking ownership of the message (section 4.3.2), and then it is
	//      routed. A PUBACK that cannot be written closes the publisher, and the message is not routed.
	//   2: with the QoS 2 module, it is taken by HandleExactlyOncePublish, which answers with PUBREC. Without the module the connection is closed and
	//      counted (closedByQualityOfServiceTwo).
	// The message is accepted once its acknowledgement is written (AcceptPublish), and it is counted. A retained message is stored at that point, before
	// the handler, so the store holds the messages in the order they were accepted. The handler sees the message before it is routed, so a Publish from
	// the handler is routed first. The publisher's receive buffer holds the topic and the payload until this returns.
	void HandlePublish(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		Result<PublishPacket> decoded = PublishPacket::Decode(version, packet.header.flags, packet.body);
		if (decoded.IsErr()) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		PublishPacket publish = decoded.Value();
		if (publish.quality == QualityOfService::ExactlyOnce) {
			if constexpr (qualityOfServiceTwoEnabled) {
				HandleExactlyOncePublish(index, publish);
			} else {
				CloseSlot(index, CloseCause::qualityOfServiceTwo);
			}

			return;
		}

		if (publish.quality == QualityOfService::AtLeastOnce) {
			ResultStatus status = SendPublishResponse(index, PacketType::PublishAcknowledge, publish.packetIdentifier);
			if (status != ResultStatus::ok) {
				CloseSlot(index, CloseCause::transportError);
				return;
			}
		}

		AcceptPublish(index, publish);
	}


	// The steps of a QoS 2 PUBLISH from a client (MQTT 3.1.1 section 4.3.3, the receiver's rules of MQTT-4.3.3-2). An identifier that the inbound table
	// does not hold is a new message: it is stored, the message is accepted and routed (AcceptPublish), and then PUBREC is sent with the identifier
	// (MQTT-4.3.3-2: PUBREC, having accepted ownership). An identifier that the table holds is a resend: the message is not routed again, and PUBREC
	// is sent again, since the identifier decides this and not the DUP flag. A full table closes the connection before anything is routed, and no
	// PUBREC is sent (the table bounds the messages that wait for their PUBREL, since section 3.1.1 has no receive maximum). A refused message is still
	// stored and answered, so its resend is not routed either (MQTT-3.3.5-2). A close during routing (the publisher's own subscription failing) leaves
	// no PUBREC, since the connection is no longer connected.
	void HandleExactlyOncePublish(std::size_t index, const PublishPacket& publish) requires qualityOfServiceTwoEnabled {
		uint16 identifier = publish.packetIdentifier;
		if (FindInbound(index, identifier) == inFlightPerClient) {
			std::size_t freePosition = FindFreeInbound(index);
			if (freePosition == inFlightPerClient) {
				CloseSlot(index, CloseCause::inboundFull);
				return;
			}

			if constexpr (sessionEnabled) {
				if (!HoldStoredInbound(index, identifier)) {
					CloseSlot(index, CloseCause::inboundFull);
					return;
				}
			}

			slots[index].inbound.identifiers[freePosition] = identifier;
			if (AcceptPublish(index, publish)) {
				statistics.messagesAcceptedAtQualityTwo++;
			}
		} else {
			statistics.duplicatesNotRouted++;
		}

		if (slots[index].state != SlotState::connected) {
			return;
		}

		ResultStatus status = SendPublishResponse(index, PacketType::PublishReceived, identifier);
		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
		}
	}


	// The PUBREL of a client (MQTT 3.1.1 section 3.6 and section 4.3.3, MQTT-4.3.3-2). Its identifier leaves the inbound table when the table holds it.
	// The PUBCOMP with the same identifier is sent in either case, so a PUBREL for an identifier that is not held still gets its answer. After the
	// PUBCOMP the identifier is a new message if the client sends it again. Without the QoS 2 module the connection is closed, as before.
	void HandlePublishRelease(std::size_t index) {
		if constexpr (qualityOfServiceTwoEnabled) {
			const Packet& packet = slots[index].receiver.GetPacket();
			Result<PublishResponsePacket> release = PublishResponsePacket::Decode(version, PacketType::PublishRelease, packet.header.flags, packet.body);
			if (release.IsErr()) {
				CloseSlot(index, CloseCause::protocolError);
				return;
			}

			uint16 identifier = release.Value().packetIdentifier;
			std::size_t position = FindInbound(index, identifier);
			if (position != inFlightPerClient) {
				slots[index].inbound.identifiers[position] = 0U;
				if constexpr (sessionEnabled) {
					ReleaseStoredInbound(index, identifier);
				}
			}

			ResultStatus status = SendPublishResponse(index, PacketType::PublishComplete, identifier);
			if (status != ResultStatus::ok) {
				CloseSlot(index, CloseCause::transportError);
			}
		} else {
			CloseSlot(index, CloseCause::protocolError);
		}
	}


	// The position of an identifier in the slot's inbound table, or inFlightPerClient when it is not there. Only the QoS 2 module calls it.
	std::size_t FindInbound(std::size_t index, uint16 identifier) const requires qualityOfServiceTwoEnabled {
		const std::array<uint16, inFlightPerClient>& identifiers = slots[index].inbound.identifiers;
		for (std::size_t position = 0U; position < inFlightPerClient; position++) {
			if (identifiers[position] == identifier) {
				return position;
			}
		}

		return inFlightPerClient;
	}


	// The position of a free entry of the slot's inbound table, or inFlightPerClient when every entry is in use. A free entry is 0.
	std::size_t FindFreeInbound(std::size_t index) const requires qualityOfServiceTwoEnabled {
		const std::array<uint16, inFlightPerClient>& identifiers = slots[index].inbound.identifiers;
		for (std::size_t position = 0U; position < inFlightPerClient; position++) {
			if (identifiers[position] == 0U) {
				return position;
			}
		}

		return inFlightPerClient;
	}


	// Writes one of the four acknowledgements of a PUBLISH to a slot, with its identifier: PUBACK, PUBREC, PUBREL or PUBCOMP (sections 3.4 to 3.7).
	// It returns the first error of the encode or the write.
	ResultStatus SendPublishResponse(std::size_t index, PacketType type, uint16 identifier) {
		PublishResponsePacket packet{ type, identifier };
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status == ResultStatus::ok) {
			status = Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		}

		return status;
	}


	// Accepts a PUBLISH from a client once its acknowledgement is due (MQTT 3.1.1 sections 3.3.5, 4.3.2 and 4.3.3). The authorizer checks it first: a
	// refused message is dropped here, not counted as received, not stored, not given to the handler and not routed (MQTT-3.3.5-2 allows the
	// acknowledgement that was sent). An accepted one is counted, stored when retained, given to the handler and routed. It returns false when the
	// authorizer refused the message.
	bool AcceptPublish(std::size_t index, const PublishPacket& publish) {
		if constexpr (authorizationEnabled) {
			if (!authorizer.MayPublish(IdentifierOf(index), publish.topic)) {
				statistics.publishPolicyDrops++;
				return false;
			}
		}

		statistics.messagesReceived++;
		if constexpr (retainedEnabled) {
			if (publish.retain) {
				StoreRetained(publish.topic, publish.payload, publish.quality);
			}
		}

		Message message;
		message.topic = publish.topic;
		message.payload = publish.payload;
		message.quality = publish.quality;
		message.retain = publish.retain;
		message.clientIdentifier = IdentifierOf(index);
		CallMessageHandler(message);

		// The head of a message that was received fits the send buffer, which is as large as the receive buffer, so RouteMessage cannot fail here.
		static_cast<void>(RouteMessage(publish.topic, publish.payload, publish.quality));
		return true;
	}


	// Calls the handler of SetMessageHandler, if there is one. While it runs, Poll and Close return busy.
	void CallMessageHandler(const Message& message) {
		if (!messageHandler) {
			return;
		}

		dispatching = true;
		messageHandler(message);
		dispatching = false;
	}


	// Routes a message of the given QoS to the clients whose subscriptions match its topic (sections 3.3.5 and 4.7). Each matching client gets the
	// head, encoded in the send buffer with RETAIN 0 (MQTT-3.3.1-9) and the QoS it is due (see the comment of the file), and then the payload. A client that matches is
	// sent the message once, even when several of its filters match. A payload of a client's message is a view into the publisher's receive
	// buffer, so it is written straight from there, and that buffer is held until the caller returns. A write that fails or times out closes
	// that client only, and the routing goes on. The publisher is a client like the others. It returns outOfRange, and writes nothing, when the
	// whole packet would be larger than MaxPacketSize.
	ResultStatus RouteMessage(std::string_view topic, std::span<const uint8> payload, QualityOfService quality) {
		ResultStatus fits = CheckMessageSize(topic, payload, quality);
		if (fits != ResultStatus::ok) {
			return fits;
		}

		for (std::size_t index = 0U; index < maxClients; index++) {
			QualityOfService granted = QualityOfService::AtMostOnce;
			if (slots[index].state != SlotState::connected || !subscriptions.Matches(index, topic, granted)) {
				continue;
			}

			// The message goes at the lower of its QoS and the grant of the subscriber (MQTT-3.8.4-6). The head is encoded for each subscriber,
			// since a QoS 1 head carries the subscriber's own Packet Identifier.
			QualityOfService sentQuality = LowerQuality(quality, granted);
			if constexpr (messagesEnabled) {
				// A kept session queues the message in its store, and it is not dropped when the window is full (Sessions).
				if (IsAttached(index) && sentQuality != QualityOfService::AtMostOnce) {
					static_cast<void>(QueueOnlineMessage(index, topic, payload, sentQuality, false));
					continue;
				}
			}

			if (!HasWindowRoom(index, sentQuality)) {
				continue;
			}

			ResultStatus written = WriteMessage(index, topic, payload, sentQuality, false);
			if (written != ResultStatus::ok) {
				CloseSlot(index, CloseCause::transportError);
				continue;
			}

			statistics.messagesDelivered++;
			CountSentAtQuality(sentQuality);
		}

		if constexpr (messagesEnabled) {
			RouteToOfflineSessions(topic, payload, quality);
		}

		return ResultStatus::ok;
	}


	// The lower of two QoS values (MQTT-3.8.4-6): the QoS of a message to a subscriber is at most the QoS of the message and at most the grant.
	static QualityOfService LowerQuality(QualityOfService first, QualityOfService second) {
		return first < second ? first : second;
	}


	// Writes one PUBLISH of a message to a slot: the head, then the payload, which is sent from the caller's buffer. At QoS 1 the slot's next
	// Packet Identifier is taken first, and the caller has checked the window (HasWindowRoom). The RETAIN flag is the one the PUBLISH carries: 0
	// for a forwarded message (MQTT-3.3.1-9), and 1 for a retained one sent after SUBACK (MQTT-3.3.1-8). It returns the first write error, or ok.
	ResultStatus WriteMessage(std::size_t index, std::string_view topic, std::span<const uint8> payload, QualityOfService quality, bool retain) {
		PublishPacket outgoing;
		outgoing.topic = topic;
		outgoing.payload = payload;
		outgoing.quality = quality;
		outgoing.retain = retain;
		if constexpr (qualityOfServiceEnabled) {
			if (quality != QualityOfService::AtMostOnce) {
				outgoing.packetIdentifier = TakePacketIdentifier(index, quality);
			}
		}

		return WritePublish(index, outgoing);
	}


	// Writes a PUBLISH that is built: the head into the send buffer, and then the payload from the caller's buffer. It returns the first write error, or ok.
	ResultStatus WritePublish(std::size_t index, PublishPacket outgoing) {
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = outgoing.EncodeHead(version, writer);
		if (status == ResultStatus::ok) {
			status = Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		}

		if (status == ResultStatus::ok && !outgoing.payload.empty()) {
			status = Send(index, outgoing.payload);
		}

		return status;
	}


	// Counts a PUBLISH written at QoS 1 or QoS 2, forwarded or retained. Without the module for that QoS nothing is sent at it, so nothing is counted.
	void CountSentAtQuality(QualityOfService quality) {
		if constexpr (qualityOfServiceEnabled) {
			if (quality == QualityOfService::AtLeastOnce) {
				statistics.messagesSentAtQualityOne++;
			}
		}

		if constexpr (qualityOfServiceTwoEnabled) {
			if (quality == QualityOfService::ExactlyOnce) {
				statistics.messagesSentAtQualityTwo++;
			}
		}
	}


	// The whole packet of a message is at most MaxPacketSize bytes, with its fixed header, at the QoS given, so a subscriber takes it as the broker
	// took it. A QoS above 0 carries a Packet Identifier, which is two bytes, so the check uses a value that is not 0 (MQTT-2.3.1-1) for it. It
	// returns outOfRange for a larger message, and the error of GetRemainingLength for one that a packet cannot carry.
	ResultStatus CheckMessageSize(std::string_view topic, std::span<const uint8> payload, QualityOfService quality) const {
		PublishPacket outgoing;
		outgoing.topic = topic;
		outgoing.payload = payload;
		outgoing.quality = quality;
		if (quality != QualityOfService::AtMostOnce) {
			outgoing.packetIdentifier = 1U;
		}

		Result<uint32> remainingLength = outgoing.GetRemainingLength(version);
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		if (FixedHeader::GetEncodedSize(remainingLength.Value()) + static_cast<std::size_t>(remainingLength.Value()) > maxPacketSize) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}


	// Keeps the retained message of a PUBLISH, or removes the topic's message when the payload is empty (MQTT-3.3.1-5, MQTT-3.3.1-10, and
	// MQTT-3.3.1-11). A store that refuses the message counts a miss. The spec lets a server drop a QoS 0 message that it cannot keep, and the
	// older message of the topic goes with it (MQTT-3.3.1-7). It does not let a server drop a QoS 1 message (MQTT-3.3.1-5), so a store must be
	// sized for the QoS 1 messages that it gets (RetainedStore.h, rule 5). The message is routed in either case.
	void StoreRetained(std::string_view topic, std::span<const uint8> payload, QualityOfService quality) requires retainedEnabled {
		std::size_t countBefore = retained.GetCount();
		ResultStatus status = retained.Store(topic, payload, quality);
		if (status != ResultStatus::ok) {
			statistics.retainedStoreMisses++;
		} else if (payload.empty()) {
			if (retained.GetCount() < countBefore) {
				statistics.retainedDeleted++;
			}
		} else {
			statistics.retainedStored++;
		}
	}


	// Sends the retained messages that match a filter the slot was granted, in the order that the store holds them (MQTT-3.3.1-6 and
	// MQTT-3.8.4-3). Each goes at the lower of its stored QoS and the grant of the filter. It returns false when a write failed, and the slot is
	// then closed.
	bool SendRetainedMatching(std::size_t index, std::string_view filter, QualityOfService granted) requires retainedEnabled {
		std::size_t count = retained.GetCount();
		for (std::size_t position = 0U; position < count; position++) {
			RetainedMessage message = retained.Get(position);
			if (Topic::Matches(filter, message.topic) && !SendRetainedMessage(index, message, LowerQuality(message.quality, granted))) {
				return false;
			}
		}

		return true;
	}


	// Sends one retained message to a slot at the QoS it is due, with RETAIN 1, since it is sent because of a new subscription (MQTT-3.3.1-8). A
	// message whose whole packet does not fit MaxPacketSize at that QoS is skipped and counted. A message that the window of the slot has no room
	// for is not sent, and it is counted in messagesWindowFull. A write that fails closes the slot, and the return value is false then.
	bool SendRetainedMessage(std::size_t index, const RetainedMessage& message, QualityOfService quality) requires retainedEnabled {
		if (CheckMessageSize(message.topic, message.payload, quality) != ResultStatus::ok) {
			statistics.retainedSkipped++;
			return true;
		}

		if constexpr (messagesEnabled) {
			if (IsAttached(index) && quality != QualityOfService::AtMostOnce) {
				return QueueOnlineMessage(index, message.topic, message.payload, quality, true);
			}
		}

		if (!HasWindowRoom(index, quality)) {
			return true;
		}

		ResultStatus status = WriteMessage(index, message.topic, message.payload, quality, true);
		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
			return false;
		}

		CountSentAtQuality(quality);
		statistics.retainedSent++;
		return true;
	}


	// SUBSCRIBE and its SUBACK (sections 3.8 and 3.9). The filters are handled in order, each as one subscription, and the SUBACK answers all of
	// them at once with the packet identifier of the SUBSCRIBE (MQTT-3.8.4-1, MQTT-3.8.4-2, MQTT-3.8.4-4). The SUBACK is written straight into the
	// send buffer as each filter is decided, one return code for each filter in the same order (MQTT-3.9.3-1). Decode checks the layout and
	// the Requested QoS, and a body with no filter closes the connection. The filter rules are checked here, so an invalid filter gets 0x80.
	void HandleSubscribe(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		Result<SubscribePacket> decoded = SubscribePacket::DecodeFiltersUnchecked(version, packet.header.flags, packet.body);
		if (decoded.IsErr()) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		SubscribePacket subscribe = decoded.Value();
		uint32 remainingLength = static_cast<uint32>(PacketIdentifierLength + subscribe.subscriptions.GetCount());
		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength) + static_cast<std::size_t>(remainingLength);
		Writer writer{ std::span<uint8>(sendBuffer) };
		if (writer.GetFreeSize() < packetSize) {
			// Cannot happen: a SUBACK is shorter than the SUBSCRIBE it answers, which was received into a buffer of the same size.
			CloseSlot(index, CloseCause::transportError);
			return;
		}

		ResultStatus status = FixedHeader{ PacketType::SubscribeAcknowledge, 0U, remainingLength }.Encode(writer);
		if (status == ResultStatus::ok) {
			status = writer.WriteTwoByteInteger(subscribe.packetIdentifier);
		}

		for (Subscription subscription : subscribe.subscriptions) {
			if (status != ResultStatus::ok) {
				break;
			}

			status = writer.WriteByte(GrantSubscription(index, subscription));
		}

		if (status == ResultStatus::ok) {
			status = Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		}

		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
			return;
		}

		// The retained messages follow the SUBACK (MQTT-3.8.4-3). A filter that was granted has an entry, and a refused one has none, so only the
		// granted filters get their messages. The subscribe view is still valid: the packet is held until this handler returns.
		if constexpr (retainedEnabled) {
			for (Subscription subscription : subscribe.subscriptions) {
				typename SubscriptionPoolType::Entry* entry = subscriptions.FindEntry(index, subscription.filter);
				if (entry != nullptr && !SendRetainedMatching(index, subscription.filter, subscriptions.GrantedQuality(*entry))) {
					return;
				}
			}
		}
	}


	// The return code of one filter of a SUBSCRIBE (section 3.8.4): 0x00 when the subscription is granted at QoS 0, and 0x80 when it fails. A
	// filter fails when it is not a valid Topic Filter (MQTT 4.7.1 and 4.7.3), when it is longer than MaxFilterLength, when the slot is at the per-client
	// cap (MQTT-3.8.4-5, counted in subscribeCapRefusals), or when no entry is free.
	// A filter that is identical to one of the slot's entries replaces it, with the QoS granted now (MQTT-3.8.4-3). The grant is the lower of the
	// Requested QoS and the built QoS (MQTT 3.8.4, MQTT-3.8.4-5 and 3.9.3): the server might grant a lower maximum QoS than the subscriber asked
	// for, and the return code is that QoS (MQTT-3.9.3-2 allows only 0x00, 0x01, 0x02 and 0x80). Without the QoS 1 module the grant is QoS 0.
	uint8 GrantSubscription(std::size_t index, const Subscription& subscription) {
		std::string_view filter = subscription.filter;
		QualityOfService granted = LowerQuality(subscription.quality, highestQualityOfService);
		if (!Topic::IsValidFilter(filter) || filter.size() > subscriptionMaxFilterLength) {
			statistics.subscribeRefusals++;
			return static_cast<uint8>(SubscribeReturnCode::Failure);
		}

		// The authorizer (section 3.9.3, 0x80). A filter it refuses gets no entry, and an entry that the same client holds from an earlier grant is
		// left as it is (see BrokerAuthentication.h).
		if constexpr (authorizationEnabled) {
			if (!authorizer.MaySubscribe(IdentifierOf(index), filter)) {
				statistics.subscribePolicyRefusals++;
				return static_cast<uint8>(SubscribeReturnCode::Failure);
			}
		}

		typename SubscriptionPoolType::Entry* existing = subscriptions.FindEntry(index, filter);
		if (existing != nullptr) {
			if constexpr (sessionEnabled) {
				if (!StoreSubscription(index, filter, granted)) {
					return RefuseStoredSubscription(index, filter);
				}
			}

			subscriptions.SetGranted(*existing, granted);
			return static_cast<uint8>(granted);
		}

		// A new filter that would take the slot over the per-client cap gets 0x80 (MQTT-3.8.4-5). It is counted in subscribeCapRefusals, not in
		// subscribeRefusals, since the pool may still have a free entry. A filter that replaced an entry above did not get here, so it never counts.
		if constexpr (subscriptionCapEnabled) {
			if (!WithinSubscriptionCap(index)) {
				statistics.subscribeCapRefusals++;
				return static_cast<uint8>(SubscribeReturnCode::Failure);
			}
		}

		typename SubscriptionPoolType::Entry* entry = subscriptions.FindFreeEntry();
		if (entry == nullptr) {
			statistics.subscribeRefusals++;
			return static_cast<uint8>(SubscribeReturnCode::Failure);
		}

		if constexpr (sessionEnabled) {
			if (!StoreSubscription(index, filter, granted)) {
				statistics.subscribeRefusals++;
				return static_cast<uint8>(SubscribeReturnCode::Failure);
			}
		}

		subscriptions.Store(*entry, index, filter, granted);
		return static_cast<uint8>(granted);
	}


	// UNSUBSCRIBE and its UNSUBACK (sections 3.10 and 3.11). Each Topic Filter removes the entry of this client that is equal to it, character
	// by character (MQTT-3.10.4-1). The entries go before the UNSUBACK, so no message is routed to a removed filter after it (MQTT-3.10.4-2).
	// The UNSUBACK carries the packet identifier of the UNSUBSCRIBE, and is sent even when no entry matched (MQTT-3.10.4-4, MQTT-3.10.4-5).
	// Decode is strict here: a Topic Filter that is not valid is a malformed packet, and it closes the connection.
	void HandleUnsubscribe(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		Result<UnsubscribePacket> decoded = UnsubscribePacket::Decode(version, packet.header.flags, packet.body);
		if (decoded.IsErr()) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		UnsubscribePacket unsubscribe = decoded.Value();
		for (std::string_view filter : unsubscribe.filters) {
			subscriptions.RemoveFilter(index, filter);
			if constexpr (sessionEnabled) {
				RemoveStoredSubscription(index, filter);
			}
		}

		UnsubscribeAcknowledgePacket acknowledge{ unsubscribe.packetIdentifier };
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = acknowledge.Encode(version, writer);
		if (status == ResultStatus::ok) {
			status = Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		}

		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
		}
	}


	// Assigns a Client Identifier to a slot with an empty one (MQTT-3.1.3-6). The text is "auto-" and the decimal counter, which starts at 1.
	// A number whose text a connected client already holds is skipped. The counter is deterministic, so the same sequence of connections gives
	// the same identifiers.
	void AssignIdentifier(std::size_t index) {
		Slot& slot = slots[index];
		while (true) {
			slot.identifierLength = WriteAssignedIdentifier(slot.identifier, nextAssignedNumber);
			nextAssignedNumber++;
			if (!IsConnectedIdentifier(IdentifierOf(index))) {
				return;
			}
		}
	}


	// Writes "auto-" and the decimal digits of number into target, and returns the length. The longest text is "auto-" and ten digits,
	// 15 bytes, which fits in the 23 bytes that the builder requires.
	static std::size_t WriteAssignedIdentifier(std::array<char, maxClientIdentifierLength>& target, uint32 number) {
		constexpr std::string_view prefix = assignedIdentifierPrefix;
		std::array<char, 10U> digits{};
		std::size_t digitCount = 0U;
		uint32 rest = number;
		do {
			digits[digitCount] = static_cast<char>(static_cast<uint32>('0') + (rest % 10U));
			rest /= 10U;
			digitCount++;
		} while (rest != 0U);

		std::copy(prefix.begin(), prefix.end(), target.begin());
		std::size_t length = prefix.size();
		for (std::size_t position = digitCount; position > 0U; position--) {
			target[length] = digits[position - 1U];
			length++;
		}

		return length;
	}


	// Copies a Client Identifier into a slot's fixed storage. The length is checked by the caller against MaxClientIdentifierLength.
	void CopyIdentifier(std::size_t index, std::string_view identifier) {
		Slot& slot = slots[index];
		std::copy(identifier.begin(), identifier.end(), slot.identifier.begin());
		slot.identifierLength = identifier.size();
	}


	// The Client Identifier of a slot, as a view into its storage.
	std::string_view IdentifierOf(std::size_t index) const {
		return std::string_view(slots[index].identifier.data(), slots[index].identifierLength);
	}


	// True when a connected client holds the identifier.
	bool IsConnectedIdentifier(std::string_view identifier) const {
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state == SlotState::connected && IdentifierOf(index) == identifier) {
				return true;
			}
		}

		return false;
	}


	// Closes the connected client, other than the slot at index, that holds the same identifier as the slot at index (MQTT-3.1.4-2).
	void CloseOlderConnection(std::size_t index) {
		for (std::size_t other = 0U; other < maxClients; other++) {
			if (other != index && slots[other].state == SlotState::connected && IdentifierOf(other) == IdentifierOf(index)) {
				CloseSlot(other, CloseCause::takeover);
			}
		}
	}


	// Closes a slot's connection. The cause is counted, as Statistics gives it. The slot is then free, unless its will has to be published: such a
	// slot is willPending, and it keeps its client identifier and its will until PublishPendingWills has published them.
	void CloseSlot(std::size_t index, CloseCause cause) {
		Slot& slot = slots[index];
		if (slot.connection.has_value()) {
			slot.connection->Close();
			slot.connection.reset();
		}

		// The receiver of the slot whose packet is being handled keeps the packet until the packet is released (see packetSlot).
		if (index != packetSlot) {
			slot.receiver.Reset();
		}

		subscriptions.RemoveSlot(index);
		if constexpr (sessionEnabled) {
			// The store keeps the session of a Clean Session 0 connection after the close (MQTT-3.1.2-4). Only the attachment is dropped here, and
			// the close is the time the session starts to be idle, for the expiry (Sessions).
			if constexpr (sessionExpiryEnabled) {
				if (slot.attachment.attached) {
					sessionStore.SetLastSeen(slot.attachment.handle, Now());
				}
			}

			slot.attachment.attached = false;
		}

		ClearInFlight(index);
		ClearInbound(index);
		slot.keepAliveSeconds = 0U;
		CountClose(cause);
		if constexpr (willEnabled) {
			if (SettleWill(index, cause)) {
				slot.state = SlotState::willPending;
				return;
			}
		}

		slot.state = SlotState::free;
		slot.identifierLength = 0U;
	}


	// Decides what a closing slot does with its will (MQTT-3.1.2-8, MQTT-3.1.2-10, MQTT-3.14.4-3). A DISCONNECT discards the will, and it is
	// counted. Close() drops it without a count, since the application's shutdown publishes nothing. Any other close keeps the will for its
	// publication, and it returns true then. A slot without a will has nothing to settle.
	bool SettleWill(std::size_t index, CloseCause cause) requires willEnabled {
		WillStorageType& storage = slots[index].will;
		if (!storage.present) {
			return false;
		}

		if (cause == CloseCause::disconnect) {
			storage.present = false;
			statistics.willsDiscarded++;
			return false;
		}

		if (cause == CloseCause::quiet) {
			storage.present = false;
			return false;
		}

		return true;
	}


	// True when the slot holds a connection, that is, it waits for its CONNECT or it is connected. A willPending slot holds none.
	bool IsOccupied(std::size_t index) const {
		return slots[index].state == SlotState::waitingForConnect || slots[index].state == SlotState::connected;
	}


	// The first slot whose will waits for its publication, or maxClients when none does.
	std::size_t FindPendingWill() const {
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state == SlotState::willPending) {
				return index;
			}
		}

		return maxClients;
	}


	// Publishes the waiting wills, one after another, until none waits. A will published here may close other slots, and their wills then wait,
	// so the loop goes on until the last one is out. It is called at the safe points of the pass (see the comment of the file), where no packet is
	// held and no routing or handler is running, so the send buffer and the publisher's buffer are free. The loop terminates: PublishWill frees
	// one pending slot, a slot becomes pending only from connected, and no connection is made in the loop.
	void PublishPendingWills() {
		if constexpr (willEnabled) {
			std::size_t index = FindPendingWill();
			while (index != maxClients) {
				PublishWill(index);
				index = FindPendingWill();
			}
		}
	}


	// Publishes the will of a willPending slot, as a PUBLISH from its client identifier (MQTT-3.1.2-8, MQTT-3.1.2-16 and MQTT-3.1.2-17). It is
	// stored when its RETAIN flag is set and the retained module is on, the handler sees it, and it is routed with RETAIN 0 (MQTT-3.3.1-9), each
	// subscriber at the lower of the will's QoS and its grant.
	// The slot is freed last, so the will's bytes stay valid during the handler and the routing. The routing cannot refuse the size: the will came
	// in a CONNECT that fit MaxPacketSize, and a PUBLISH with the same topic and payload is shorter than that CONNECT.
	void PublishWill(std::size_t index) requires willEnabled {
		WillStorageType& storage = slots[index].will;
		std::string_view topic(storage.topic.data(), storage.topicLength);
		std::span<const uint8> payload(storage.payload.data(), storage.payloadLength);
		if constexpr (retainedEnabled) {
			if (storage.retain) {
				StoreRetained(topic, payload, storage.quality);
			}
		}

		Message message;
		message.topic = topic;
		message.payload = payload;
		message.quality = storage.quality;
		message.retain = storage.retain;
		message.clientIdentifier = IdentifierOf(index);
		CallMessageHandler(message);
		static_cast<void>(RouteMessage(topic, payload, storage.quality));

		statistics.willsPublished++;
		storage.present = false;
		slots[index].state = SlotState::free;
		slots[index].identifierLength = 0U;
	}


	// True when the will of a CONNECT fits the slot's storage: the topic in maxWillTopicLength bytes and the payload in maxWillPayloadBytes bytes.
	static bool WillFitsStorage(const Will& will) {
		return will.topic.size() <= maxWillTopicLength && will.message.size() <= maxWillPayloadBytes;
	}


	// Copies the will of an accepted CONNECT into the slot. The CONNECT's fields are views into the receive buffer, which is released after the
	// packet, so they are copied here. The caller has checked that the will fits (WillFitsStorage).
	void CopyWill(std::size_t index, const Will& will) requires willEnabled {
		WillStorageType& storage = slots[index].will;
		std::copy(will.topic.begin(), will.topic.end(), storage.topic.begin());
		storage.topicLength = will.topic.size();
		std::copy(will.message.begin(), will.message.end(), storage.payload.begin());
		storage.payloadLength = will.message.size();
		storage.quality = will.quality;
		storage.retain = will.retain;
		storage.present = true;
	}


	void CountClose(CloseCause cause) {
		if (cause == CloseCause::refused) {
			statistics.refused++;
		} else if (cause == CloseCause::protocolError) {
			statistics.closedByProtocolError++;
		} else if (cause == CloseCause::timeout) {
			statistics.closedByTimeout++;
		} else if (cause == CloseCause::peer) {
			statistics.closedByPeer++;
		} else if (cause == CloseCause::transportError) {
			statistics.closedByTransportError++;
		} else if (cause == CloseCause::qualityOfServiceTwo) {
			statistics.closedByQualityOfServiceTwo++;
		}

		if constexpr (qualityOfServiceTwoEnabled) {
			if (cause == CloseCause::inboundFull) {
				statistics.closedByInboundFull++;
			}
		}
	}
};


}
