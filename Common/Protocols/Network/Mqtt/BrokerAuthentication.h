#pragma once
// The authentication and the authorization of the MQTT broker (MQTT 3.1.1 sections 3.1.4 step 3, 3.2.2.3, 3.3.5, 3.9.3 and 5.4.1 and 5.4.2). An
// authenticator decides whether a CONNECT may open a connection. An authorizer decides whether a client may publish to a topic and whether it may
// subscribe to a Topic Filter. Both are policies that a user may replace, so each one is a concept, as RetainedStore.h is for the retained
// messages. The broker calls the members of the policy by name, with no virtual call, and holds the policy by value.
//
// Both modules are off by default. Without Authenticator() and Authorizer() in the builder, the broker holds NoAuthenticator and NoAuthorizer,
// which are empty classes that the broker never calls, so every CONNECT is accepted, every PUBLISH is routed, and every SUBSCRIBE is granted, as
// before the modules existed.
//
// Mqtt::Authenticator<A> has this member:
//   Authenticate(clientIdentifier, userName, password)  returns ConnectReturnCode. The Client Identifier is the one the broker uses for the
//                                                       connection: the assigned one when the CONNECT sent an empty identifier (MQTT-3.1.3-6).
//                                                       The user name and the password are the ones of the CONNECT, and each is absent when
//                                                       the CONNECT does not have it. The views are valid during the call only.
// The result of Authenticate is read as follows, by section 3.2.2.3 and Table 3.1:
//   1. Accepted (0x00): the connection goes on, to the takeover and the CONNACK 0x00.
//   2. BadUserNameOrPassword (0x04): the CONNACK 0x04 is sent and the connection is closed. The step 3 of section 3.1.4 says the server SHOULD
//      send a non-zero CONNACK when a check fails, and MUST close the connection.
//   3. NotAuthorized (0x05): the CONNACK 0x05 is sent and the connection is closed, as in case 2.
//   Any other result is treated as NotAuthorized (0x05). The codes 0x01 to 0x03 are answers of the broker's own checks (the protocol level, the
//   identifier, and the size of a will), so an authenticator that returns one of them gets 0x05 instead, and the broker never sends it on the
//   policy's behalf.
//   A refused client does not take over an existing client with the same identifier, since the takeover follows the checks of section 3.1.4.
//
// Mqtt::Authorizer<A> has these members:
//   MayPublish(clientIdentifier, topic)     returns bool. The topic is a Topic Name, which has no wildcard.
//   MaySubscribe(clientIdentifier, filter)  returns bool. The filter is a Topic Filter that the broker has already checked, so it may hold wildcards.
// A PUBLISH from a client that MayPublish refuses is acknowledged as usual, and then it is dropped. Section 3.3.5 says that a server that does not
// authorize a PUBLISH MUST either make a positive acknowledgement, according to the normal QoS rules, or close the connection (MQTT-3.3.5-2).
// This broker acknowledges it and drops it: the message is not routed, not stored as a retained message, and not given to the handler. A filter
// that MaySubscribe refuses gets the 0x80 failure code of its SUBACK (section 3.9.3). The other filters of the same SUBSCRIBE are handled as usual.
// The application's own Publish is not checked, since the application is trusted.
//
// A will is checked once, at CONNECT: when its topic is refused for the client, the CONNECT gets CONNACK 0x05 and the connection is closed. Section
// 3.1.4 step 3 allows the server to make authorization checks at CONNECT and to refuse with a non-zero CONNACK, so the client learns of the refusal
// at once, and no will is lost silently at its publication. The will is not checked again when it is published.
//
// Each shipped wrapper is a class with the members above. A user's own policy is written the same way, and it is checked with the concept:
//
//   class AllowAllAuthenticator {
//   public:
//       Mqtt::ConnectReturnCode Authenticate(std::string_view clientIdentifier, std::optional<std::string_view> userName,
//           std::optional<std::span<const uint8>> password) { ... }
//   };
//
//   static_assert(Mqtt::Authenticator<AllowAllAuthenticator>);
//
// The header ships StaticCredentials, the authenticator over a table of user names and passwords, and TopicPrefixAuthorizer, the authorizer that
// keeps each client to its own topics. The broker takes them as the builder's Authenticator<T>() and Authorizer<T>() arguments.
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <concepts>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt {


template <typename A>
concept Authenticator = requires(A& authenticator, std::string_view clientIdentifier, std::optional<std::string_view> userName,
	std::optional<std::span<const uint8>> password) {
	{ authenticator.Authenticate(clientIdentifier, userName, password) } -> std::same_as<ConnectReturnCode>;
};


template <typename A>
concept Authorizer = requires(A& authorizer, std::string_view clientIdentifier, std::string_view topicOrFilter) {
	{ authorizer.MayPublish(clientIdentifier, topicOrFilter) } -> std::same_as<bool>;
	{ authorizer.MaySubscribe(clientIdentifier, topicOrFilter) } -> std::same_as<bool>;
};


// The authenticator of a broker with no authentication, which is the default. It has no members, so the broker holds it at no cost, and the broker
// never calls it.
class NoAuthenticator {
};


// The authorizer of a broker with no authorization, which is the default. It has no members, so the broker holds it at no cost, and the broker
// never calls it.
class NoAuthorizer {
};


// One user name, its password and the Client Identifier that it is bound to, as StaticCredentials reads them. The views refer to text that the table
// keeps, which in a constant table is read-only data. An empty clientIdentifier binds the entry to its user name, so the CONNECT must give the user
// name as its Client Identifier. A non-empty clientIdentifier is the only Client Identifier that the entry allows.
struct Credential {
	std::string_view userName;
	std::string_view password;
	std::string_view clientIdentifier;
};


// An authenticator over a constant table of Count credentials. The table is passed as a reference to an object with static storage, as the second
// template argument, and the broker holds no copy of it. A string_view member makes Credential, and so the table, a type that a template argument
// cannot take by value, so the reference is the form that the language allows. An inline constexpr table is read-only data, which is flash on a
// microcontroller. Any table with the same element type can be used, for example a static constexpr member of a user's own type:
//
//   inline constexpr std::array<Mqtt::Credential, 2U> users{ { { "alice", "secret" }, { "bob", "hunter2" } } };
//   using Users = Mqtt::StaticCredentials<2U, users>;
//
// The result of Authenticate is Accepted when one entry has the user name and the password of the CONNECT, and the entry allows the Client
// Identifier of the CONNECT. Any other case gives BadUserNameOrPassword (0x04): a missing user name, a missing password, a wrong password, a
// password that is a prefix of the stored one, a password longer than the stored one, and a Client Identifier that the entry does not allow.
// Every entry is compared, and the password is compared with ConstantTimeSame, which reads the stored length of the password and never stops at
// the first byte that differs. The password is compared before the identifier, and no comparison is skipped, so the answer of a right password
// with a wrong identifier takes the same steps as a wrong password. The user name is compared with the ordinary comparison of string_view: a
// user name is not a secret, and the rule protects the password, not the list of names.
//
// The Client Identifier is bound to the entry. With an empty clientIdentifier in the entry, the CONNECT must give the entry's user name as its
// Client Identifier, so alice logs in as "alice" and not as "bob". With a non-empty clientIdentifier, the CONNECT must give that identifier. The
// binding matters because TopicPrefixAuthorizer grants the topics under the Client Identifier: without it, a client that holds the password of
// alice could choose "bob" and publish under "bob/". The refusal for a wrong identifier is 0x04, and not 0x05 (NotAuthorized): the password was
// right in that case, so 0x05 would tell a client that holds a guess that the guess is correct. Every refusal of this wrapper is 0x04 for that reason.
template <std::size_t Count, const std::array<Credential, Count>& Table>
class StaticCredentials {
public:
	ConnectReturnCode Authenticate(std::string_view clientIdentifier, std::optional<std::string_view> userName,
		std::optional<std::span<const uint8>> password) {
		bool found = false;
		for (const Credential& credential : Table) {
			bool userNameMatches = userName.has_value() && *userName == credential.userName;
			bool passwordMatches = password.has_value() && ConstantTimeSame(credential.password, *password);
			bool identifierMatches = IdentifierMatches(credential, clientIdentifier);
			if (userNameMatches && passwordMatches && identifierMatches) {
				found = true;
			}
		}

		if (found) {
			return ConnectReturnCode::Accepted;
		}

		return ConnectReturnCode::BadUserNameOrPassword;
	}


private:
	// True when the Client Identifier of the CONNECT is the one that the entry allows: its user name when the entry has no identifier, and its
	// identifier otherwise.
	static bool IdentifierMatches(const Credential& credential, std::string_view clientIdentifier) {
		if (credential.clientIdentifier.empty()) {
			return clientIdentifier == credential.userName;
		}

		return clientIdentifier == credential.clientIdentifier;
	}



	// Compares the stored password with the given bytes, the same way for every byte of the stored password. A given password of another length
	// is a difference too, and the loop still runs over the stored length, so the time does not depend on where the first difference is. The given
	// bytes past their end are read as zero, and the length check decides the result for them.
	static bool ConstantTimeSame(std::string_view stored, std::span<const uint8> given) {
		uint32 difference = 0U;
		if (given.size() != stored.size()) {
			difference = 1U;
		}

		for (std::size_t position = 0U; position < stored.size(); position++) {
			uint8 candidate = static_cast<uint8>(0U);
			if (position < given.size()) {
				candidate = given[position];
			}

			difference |= static_cast<uint32>(static_cast<uint8>(stored[position]) ^ candidate);
		}

		return difference == 0U;
	}
};


// An authorizer that keeps each client to the topics under its own identifier: the Topic Names and the Topic Filters that begin with the Client
// Identifier and a slash, as "<clientIdentifier>/". A client may publish to such a topic and subscribe to such a filter, and a client may do neither
// for any other topic or filter.
//
// The rule for a wildcard filter follows from the prefix. A filter is granted when its first level is the Client Identifier, written out, and the
// first level of a filter is literal in that case, since the prefix has no wildcard. The levels after it may hold + and #, but every Topic Name
// that such a filter matches begins with "<clientIdentifier>/", or is the bare "<clientIdentifier>" (section 4.7.1.2: # matches the parent level).
// So a filter of "+/x" and a filter of "#" are refused, since neither begins with the prefix, and a client cannot read another client's topics
// through a wildcard. The bare "<clientIdentifier>" is not a topic of the client, since it lacks the slash, so the client may not publish to it.
//
// A Client Identifier that is empty, or that holds "/", "+" or "#", has no namespace of its own: "a/b" would share the namespace "a/" of the
// client "a", and "+" would make the prefix "+/" a wildcard. Such a client is refused every topic and every filter. Section 5.4.2 lets the server
// restrict access by the Client Identifier, and refusing is safer than a rule that the wildcards could bend.
//
// This authorizer is safe only together with an authenticator that binds the Client Identifier to the authenticated principal, such as
// StaticCredentials. The prefix is the Client Identifier, which the client chooses. With no such binding, a client that has the password of
// "alice" can send "bob" as its Client Identifier and be granted "bob/". The broker refuses this authorizer with NoAuthenticator when it is built
// (BrokerBuilder::Check). It cannot tell that another authenticator leaves the identifier unbound, so that remains the policy's job.
class TopicPrefixAuthorizer {
public:
	bool MayPublish(std::string_view clientIdentifier, std::string_view topic) {
		return IsOwnNamespace(clientIdentifier, topic);
	}


	bool MaySubscribe(std::string_view clientIdentifier, std::string_view filter) {
		return IsOwnNamespace(clientIdentifier, filter);
	}


private:
	// True when the topic or the filter begins with "<clientIdentifier>/", and the identifier can own a namespace (see the comment of the class).
	static bool IsOwnNamespace(std::string_view clientIdentifier, std::string_view topicOrFilter) {
		if (clientIdentifier.empty() || clientIdentifier.find_first_of("/+#") != std::string_view::npos) {
			return false;
		}

		std::size_t prefixLength = clientIdentifier.size();
		if (topicOrFilter.size() <= prefixLength || topicOrFilter[prefixLength] != '/') {
			return false;
		}

		return topicOrFilter.substr(0U, prefixLength) == clientIdentifier;
	}
};


static_assert(Authorizer<TopicPrefixAuthorizer>, "MQTT: TopicPrefixAuthorizer must satisfy Mqtt::Authorizer");


}
