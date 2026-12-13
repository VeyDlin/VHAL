#pragma once
#include <VHAL.h>
#include <Utilities/Buffer/RingBuffer.h>


template <uint16 BufferSize>
class SerialBuffer {
private:
	RingBuffer<uint8, BufferSize> buffer;
	AUart *serial;


public:
	SerialBuffer(AUart &uart): serial(&uart)  {
		serial->SetOnInterrupt([this](AUart::Irq type) {
			if(type == AUart::Irq::Rx) {
				buffer.Push(serial->GetLastRxData());
			}
		});
	}


	ResultStatus Clear() {
		buffer.Clear();
		return ResultStatus::ok;
	}


	inline bool IsReady() {
		return !buffer.IsEmpty();
	}


	inline uint16 Size() {
		return buffer.Size();
	}


	Result<uint8> Pop() {
		return buffer.Pop();
	}
};
