#pragma once
// The MQTT broker and clients run over two of our stacks on one wire: the broker runs on the server stack's SocketListenerPort through the
// Mqtt::SocketListener adapter, and two clients run on the client stack, each on a SocketPort through Mqtt::SocketTransport. Each side's blocking
// call polls the other side (PairRunner.h), and the broker takes one pass in each step. The exchanges are a publish both ways at QoS 0, 1 and 2,
// a keep-alive window, and a disconnect. The clean run and the run with 1 % loss (OverStackWire.h) use this suite. Each exchange prints the
// simulated time it took.
#include "InterfaceTestSupport.h"
#include "OverStackWire.h"
#include "PairRunner.h"
#include "TcpInterfaceTestSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>


using namespace InterfaceTest;


namespace {


inline constexpr uint16 brokerPort = 1883U;
inline constexpr uint32 maximumRounds = 500U;


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U).ArpPending(2U);
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U, 2048U, 8192U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerRunner = PairRunner<ServerStack>;
using ClientRunner = PairRunner<ClientStack>;
using Listener = SocketListenerPort<ServerRunner, 2>;
using BrokerConnection = SocketPort<ServerRunner>;
using ClientPort = SocketPort<ClientRunner>;
using MqttListener = Mqtt::SocketListener<Listener, BrokerConnection>;


using Broker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<MqttListener>()
		.Clock<&SimulatedNowMs>()
		.MaxClients(2U)
		.Subscriptions(4U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U);
}>;


using MqttClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<Mqtt::SocketTransport<ClientPort>>()
		.MaxPacketSize(256U)
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Clock<&SimulatedNowMs>();
}>;


// One message as a client received it, with its quality on delivery.
struct Received {
	std::string topic;
	std::string payload;
	Mqtt::QualityOfService quality = Mqtt::QualityOfService::AtMostOnce;
};


std::vector<Received> receivedByFirst;
std::vector<Received> receivedBySecond;
std::vector<ResultStatus> deliveriesOfFirst;


void Record(std::vector<Received>& into, const MqttClient::Message& message) {
	Received received;
	received.topic.assign(message.topic.data(), message.topic.size());
	received.payload.assign(reinterpret_cast<const char *>(message.payload.data()), message.payload.size());
	received.quality = message.quality;
	into.push_back(received);
}


void OnFirstMessage(const MqttClient::Message& message) {
	Record(receivedByFirst, message);
}


void OnSecondMessage(const MqttClient::Message& message) {
	Record(receivedBySecond, message);
}


void OnFirstDelivery(uint16 packetIdentifier, ResultStatus status) {
	static_cast<void>(packetIdentifier);
	deliveriesOfFirst.push_back(status);
}


// The step of the server side: the clock moves, the stack polls, and the broker takes one pass.
struct ServerSideStep {
	ServerStack& stack;
	Broker& broker;
	OverStackWire& wire;


	void operator()() const {
		simulatedNowMs = simulatedNowMs + 1U;
		wire.PollLinks();
		stack.Poll();
		static_cast<void>(broker.Poll(0U));
	}
};


// The step of the client side: the clock moves, the links release what they hold, and the client stack polls.
struct ClientSideStep {
	ClientStack& stack;
	OverStackWire& wire;


	void operator()() const {
		simulatedNowMs = simulatedNowMs + 1U;
		wire.PollLinks();
		stack.Poll();
	}
};


// The stacks, their runners, the listener, the broker over it, and the clock.
class MqttPair {
public:
	OverStackWire wire;
	ServerStack server;
	ClientStack client;
	ClientSideStep clientStep;
	ServerRunner serverRunner;
	Listener listener;
	MqttListener mqttListener;
	Broker broker;
	ServerSideStep serverStep;
	ClientRunner clientRunner;


	explicit MqttPair(bool lossy)
		: wire(lossy),
		  server(wire.ServerSide()),
		  client(wire.ClientSide()),
		  clientStep{ client, wire },
		  serverRunner(server, clientStep),
		  listener(serverRunner),
		  mqttListener(listener),
		  broker(mqttListener),
		  serverStep{ server, broker, wire },
		  clientRunner(client, serverStep) {
		simulatedNowMs = 1000U;
		receivedByFirst.clear();
		receivedBySecond.clear();
		deliveriesOfFirst.clear();
		VHAL_CHECK_EQ(server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		VHAL_CHECK_EQ(client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
		SocketListenerAdapter::Parameters parameters;
		parameters.port = brokerPort;
		parameters.backlog = 2U;
		VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	}


	MqttPair(const MqttPair&) = delete;
	MqttPair& operator=(const MqttPair&) = delete;
};


// Polls both clients and waits until the condition holds, at most maximumRounds times.
template <typename Condition>
bool PollBoth(MqttClient& first, MqttClient& second, Condition condition) {
	for (uint32 round = 0U; round < maximumRounds; round++) {
		static_cast<void>(first.Poll(10U));
		static_cast<void>(second.Poll(10U));
		if (condition()) {
			return true;
		}
	}

	return false;
}


void PrintExchange(const char *name, uint32 started) {
	std::printf("exchange %s: %u ms\n", name, static_cast<unsigned>(simulatedNowMs - started));
}


MqttClient::ConnectOptions ConnectOptionsFor(std::string_view identifier, uint16 keepAliveSeconds) {
	MqttClient::ConnectOptions options;
	options.clientIdentifier = identifier;
	options.keepAliveSeconds = keepAliveSeconds;
	options.timeoutMs = 5000U;
	return options;
}


std::span<const uint8> Bytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8 *>(text.data()), text.size());
}


// The first client subscribes to "from/second/#" and publishes "from/first/..."; the second does the opposite. Each publishes once at each
// quality, and each receives the three messages of the other at the quality it published them with.
void PublishBothWaysAtEveryQuality(bool lossy) {
	MqttPair pair(lossy);
	ClientPort firstPort(pair.clientRunner);
	ClientPort secondPort(pair.clientRunner);
	Mqtt::SocketTransport<ClientPort> firstTransport(firstPort);
	Mqtt::SocketTransport<ClientPort> secondTransport(secondPort);
	MqttClient first(firstTransport);
	MqttClient second(secondTransport);
	first.SetDeliveryHandler(&OnFirstDelivery);

	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(first.Connect("192.168.1.10", brokerPort, ConnectOptionsFor("first", 60U)), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Connect("192.168.1.10", brokerPort, ConnectOptionsFor("second", 60U)), ResultStatus::ok);
	PrintExchange("MQTT connect of two clients", started);
	VHAL_CHECK_EQ(pair.broker.GetClientCount(), 2U);
	VHAL_CHECK_EQ(first.Subscribe("from/second/#", &OnFirstMessage, Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Subscribe("from/first/#", &OnSecondMessage, Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);

	const std::array<Mqtt::QualityOfService, 3> qualities = {
		Mqtt::QualityOfService::AtMostOnce,
		Mqtt::QualityOfService::AtLeastOnce,
		Mqtt::QualityOfService::ExactlyOnce
	};

	started = simulatedNowMs;
	for (Mqtt::QualityOfService quality : qualities) {
		MqttClient::PublishOptions options;
		options.quality = quality;
		VHAL_CHECK(first.Publish("from/first/q", Bytes("to second"), options).IsOk());
	}

	VHAL_CHECK(PollBoth(first, second, []() -> bool {
		return receivedBySecond.size() == 3U;
	}));
	PrintExchange("MQTT publish first to second at QoS 0, 1 and 2", started);
	for (std::size_t index = 0U; index < 3U; index++) {
		VHAL_CHECK(receivedBySecond[index].topic == "from/first/q");
		VHAL_CHECK(receivedBySecond[index].payload == "to second");
		VHAL_CHECK(receivedBySecond[index].quality == qualities[index]);
	}

	started = simulatedNowMs;
	for (Mqtt::QualityOfService quality : qualities) {
		MqttClient::PublishOptions options;
		options.quality = quality;
		VHAL_CHECK(second.Publish("from/second/q", Bytes("to first"), options).IsOk());
	}

	VHAL_CHECK(PollBoth(first, second, []() -> bool {
		return receivedByFirst.size() == 3U && deliveriesOfFirst.size() == 2U;
	}));
	PrintExchange("MQTT publish second to first at QoS 0, 1 and 2", started);
	for (std::size_t index = 0U; index < 3U; index++) {
		VHAL_CHECK(receivedByFirst[index].payload == "to first");
		VHAL_CHECK(receivedByFirst[index].quality == qualities[index]);
	}

	VHAL_CHECK_EQ(deliveriesOfFirst[0], ResultStatus::ok);
	VHAL_CHECK_EQ(deliveriesOfFirst[1], ResultStatus::ok);
	VHAL_CHECK_EQ(first.Disconnect(), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Disconnect(), ResultStatus::ok);
}


// The connection of a client with a keep-alive of one second stays open over several seconds, with both clients polling.
void KeepAliveKeepsTheConnection(bool lossy) {
	MqttPair pair(lossy);
	ClientPort firstPort(pair.clientRunner);
	ClientPort secondPort(pair.clientRunner);
	Mqtt::SocketTransport<ClientPort> firstTransport(firstPort);
	Mqtt::SocketTransport<ClientPort> secondTransport(secondPort);
	MqttClient first(firstTransport);
	MqttClient second(secondTransport);
	VHAL_CHECK_EQ(first.Connect("192.168.1.10", brokerPort, ConnectOptionsFor("first", 1U)), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Connect("192.168.1.10", brokerPort, ConnectOptionsFor("second", 60U)), ResultStatus::ok);

	uint32 started = simulatedNowMs;
	while (simulatedNowMs - started < 3000U) {
		static_cast<void>(first.Poll(10U));
		static_cast<void>(second.Poll(10U));
	}

	PrintExchange("MQTT keep-alive window of 3 s", started);
	VHAL_CHECK(first.IsConnected());
	VHAL_CHECK(second.IsConnected());
	VHAL_CHECK_EQ(pair.broker.GetClientCount(), 2U);
	VHAL_CHECK_EQ(first.Disconnect(), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Disconnect(), ResultStatus::ok);
}


// A client that disconnects leaves the broker, and the other client stays connected.
void DisconnectRemovesTheClient(bool lossy) {
	MqttPair pair(lossy);
	ClientPort firstPort(pair.clientRunner);
	ClientPort secondPort(pair.clientRunner);
	Mqtt::SocketTransport<ClientPort> firstTransport(firstPort);
	Mqtt::SocketTransport<ClientPort> secondTransport(secondPort);
	MqttClient first(firstTransport);
	MqttClient second(secondTransport);
	VHAL_CHECK_EQ(first.Connect("192.168.1.10", brokerPort, ConnectOptionsFor("first", 60U)), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Connect("192.168.1.10", brokerPort, ConnectOptionsFor("second", 60U)), ResultStatus::ok);

	uint32 started = simulatedNowMs;
	VHAL_CHECK_EQ(first.Disconnect(), ResultStatus::ok);
	VHAL_CHECK(!first.IsConnected());
	VHAL_CHECK(PollBoth(first, second, [&pair]() -> bool {
		return pair.broker.GetClientCount() == 1U;
	}));
	PrintExchange("MQTT disconnect of one client", started);
	VHAL_CHECK(second.IsConnected());
	VHAL_CHECK_EQ(second.Disconnect(), ResultStatus::ok);
}


inline int RunSuite(bool lossy) {
	PublishBothWaysAtEveryQuality(lossy);
	KeepAliveKeepsTheConnection(lossy);
	DisconnectRemovesTheClient(lossy);
	return VhalCheck::Finish(lossy ? "TestMqttOverStackLoss" : "TestMqttOverStack");
}


}
