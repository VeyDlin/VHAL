#pragma once
// The peripheral role of the BLE loop check. It serves one service and advertises. It sends the numbers that the central asks for with a
// command, and it counts what the central did, so that it needs no reset between rounds: the central compares the counts it reads.
#include "BleLoopService.h"
#include <Adapter/BleAdapter.h>
#include <OS/Event.h>
#include <OS/Mutex.h>
#include <OS/Thread.h>
#include <Utilities/Console/Console.h>
#include <atomic>


namespace BleLoop {


class Peripheral {
private:
	// The bits of the wake-up event. The flags that the callbacks set are the facts; the bits only wake the thread.
	static constexpr OS::tEventBits wakeConnected = 0x1U;
	static constexpr OS::tEventBits wakeDisconnected = 0x2U;
	static constexpr OS::tEventBits wakeCommand = 0x4U;
	static constexpr OS::tEventBits wakeStop = 0x8U;

	// A send that the stack refuses with busy or outOfMemory is repeated after this sleep.
	static constexpr uint32 refusalSleepMs = 1U;

	// The number of refusals in a row after which a send is given up, so that a peer that never frees the stack cannot hold the thread.
	static constexpr uint32 refusalLimit = 10000U;

	BleAdapter& adapter;
	Console& console;
	BleAdapter::Service service { serviceUuid };
	BleAdapter::Characteristic constant;
	BleAdapter::CharacteristicStatic<numberSize> refreshed { refreshedUuid, { .read = true } };
	BleAdapter::CharacteristicStatic<longValueSize> longValue { longUuid, { .read = true } };
	BleAdapter::CharacteristicStatic<numberSize> value { valueUuid, { .read = true, .write = true } };
	BleAdapter::CharacteristicStatic<sizeof(Command)> command { commandUuid, { .write = true } };
	BleAdapter::CharacteristicStatic<fastWriteSize> fastWrite { fastWriteUuid, { .writeWithoutResponse = true } };
	BleAdapter::CharacteristicStatic<numberSize> notifyValue { notifyUuid, { .read = true, .notify = true } };
	BleAdapter::CharacteristicStatic<numberSize> indicateValue { indicateUuid, { .read = true, .indicate = true } };
	BleAdapter::CharacteristicStatic<sizeof(Status)> statusValue { statusUuid, { .read = true } };
	BleAdapter::Service protectedTable { protectedServiceUuid };
	BleAdapter::CharacteristicStatic<numberSize> protectedValue { protectedUuid, { .notify = true } };
	BleAdapter::Descriptor userDescription;
	OS::Event events { std::chrono::milliseconds(0), OS::Event::defaultMask };

	// The last command of the central. The host task writes it, and the thread copies it before it works on it.
	OS::Mutex pendingLock;
	Command pending;
	BleAdapter::ConnectionHandle pendingConnection = BleAdapter::invalidConnection;
	std::atomic<BleAdapter::ConnectionHandle> link { BleAdapter::invalidConnection };
	uint32 refreshedCount = 0U;
	std::atomic<uint16> commandsDone { 0U };
	std::atomic<uint16> disconnections { 0U };
	bool encryptable = false;
	std::atomic<bool> stopping { false };

	// The result of the last start of the advertising. The event sets it, and the thread reports a failure.
	std::atomic<ResultStatus> advertising { ResultStatus::ok };

	// Used by the host task only. commandsDone is counted by the thread, and disconnections is read by it: both are copied in when the
	// central reads the status.
	Status status;


public:
	// encryptable tells whether the port can encrypt a link. Only then the protected value is in the table.
	Peripheral(BleAdapter& adapter, Console& console, bool encryptable);
	Peripheral(const Peripheral&) = delete;
	Peripheral& operator=(const Peripheral&) = delete;


	// Builds the table, starts the radio, advertises, and serves the central until Stop(). The start waits for the host, so this runs in the
	// thread of the peripheral. Returns when Stop() has been called, or at once when the start failed.
	void Serve(const OS::IThread& self);


	// Ends Serve(). Any thread may call it.
	void Stop();


	// The counts since the start. The host task changes them while a link is up, so read them when no link is up.
	Status Counts() const;


private:
	bool Start();
	void Advertise();
	void OnEvent(BleAdapter::Event event, BleAdapter::ConnectionHandle connection);
	void OnCommand(BleAdapter::ConnectionHandle connection);
	void OnFastWrite();
	void OnStatusRead();
	void Execute(const Command& order, BleAdapter::ConnectionHandle connection);
	bool SendNumber(BleAdapter::Characteristic& target, uint32 number, BleAdapter::ConnectionHandle connection);
	bool Current(BleAdapter::ConnectionHandle connection) const;
};


}
