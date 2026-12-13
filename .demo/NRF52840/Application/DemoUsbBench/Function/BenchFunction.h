#pragma once
#include <BenchProtocol.h>
#include <DemoUsbBench/Flash/BenchFlash.h>
#include <Protocols/USB/Class/Vendor/VendorBulkStreamFunction.h>
#include <Protocols/USB/Device/UsbFunction.h>
#include <Protocols/USB/UsbProtocol.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <System/System.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


namespace DemoUsbBench {
	// Packets per IN transfer buffer: 32 packets of 64 bytes, a 2048-byte transfer. Longer transfers spend less time between one
	// transfer's last packet and the next transfer's first, when the endpoints are idle. OUT is one packet per transfer, so this
	// does not apply to it.
	constexpr uint8 benchPacketsPerTransfer = 32;


	// The benchmark function: the vendor bulk streaming function with the modes and vendor requests of BenchProtocol.h. Its IN
	// stages are filled by the vendor base in Process(), called from the main loop, and by the interrupt only when no stage is
	// ready; OUT data is taken in the interrupt. StoreOut() takes every OUT packet, as a stream's consumer must (see
	// VendorBulkStreamFunction), because the function has no backpressure. The bench sends no zero-length packet after a whole
	// number of packets: its host reads the length it asked for. The main loop reads the counters only through
	// TakeCountersSnapshot(), which copies them under a critical section.
	//
	// The flash source (SelectSource Flash) takes its IN bytes from two RAM stages of flashStageBytes that the main loop reads from
	// the flash (ReadFlashStage()). The IN producer copies a stage's next packet into the vendor base's stage. The base holds its stage
	// until the transfer completes, so a stage the main loop is reading is never the one on the wire.
	class BenchFunction : public VendorBulkStreamFunction<benchPacketsPerTransfer> {
	private:
		// Loopback ring: four IN transfers of 2048 bytes. The OUT side arms only when the ring has room for one packet
		// (CanAcceptOut), so the ring holds several transfers' worth to keep both directions busy at the same time.
		static constexpr uint16 loopbackSize = 8192;
		static constexpr uint32 noErrorOffset = 0xFFFFFFFFU;
		// The flash source's RAM stage: 8 KB. Two of them: one is sent while the other is read from the flash.
		static constexpr uint32 flashStageBytes = 8192U;
		static constexpr uint8 flashStageCount = 2;

		// What one IN stage needs to be committed or rolled back. Source stages record the generator state they started from; a
		// loopback stage records only its size, its bytes stay marked in the loopback ring; a flash stage records the flash address
		// its bytes start at, so a rollback reads them again from there.
		struct StagedIn {
			BenchProtocol::PatternGenerator sourceStart;
			uint32 bytes = 0;
			bool fromLoopback = false;
			bool fromFlash = false;
			uint32 flashStart = 0;
		};


		// Ram: free to take, Loading: the main loop is reading it from the flash, Ready: its bytes are waiting for the producer.
		enum class FlashStageState : uint8 {
			Free = 0,
			Loading = 1,
			Ready = 2
		};


		struct FlashStage {
			std::array<uint8, flashStageBytes> bytes{};
			// The producer's position in bytes: the next byte it copies out.
			uint32 readOffset = 0;
			FlashStageState state = FlashStageState::Free;
		};


		BenchProtocol::Mode mode = BenchProtocol::Mode::Idle;
		BenchProtocol::Source source = BenchProtocol::Source::Ram;
		// The flash job and the flash reads. The function reads the length and the state from it; the job is run by the main loop.
		BenchFlash& benchFlash;
		// Generates the bytes sent (Source, SourceAndSink).
		BenchProtocol::PatternGenerator sourceGenerator;
		// Generates the bytes expected from the host (Sink, SourceAndSink).
		BenchProtocol::PatternGenerator sinkGenerator;
		BenchProtocol::Counters counters{};
		// Bytes checked since the last SetMode. firstErrorOffset is counted in this stream, the one the generator checks, so it
		// still points into the pattern after a ResetCounters. 64 bits, so the count does not wrap in practice; firstErrorOffset
		// itself is 32 bits (see the comment in CheckPattern()).
		uint64 sinkOffset = 0;
		// The adapter error total the device reported last. The device counts from its own start, so this is the baseline for
		// the next report.
		uint32 usbErrorTotal = 0;
		// The IN stages the vendor base has taken from ProduceIn() and not yet committed or rolled back, oldest first. The base
		// keeps at most InStageCount of them, so the array is that long. Bytes are counted into bytesSent only when their stage
		// completes, so an abandoned stage does not count as sent.
		std::array<StagedIn, VendorBulkFunctionBase::InStageCount> staged{};
		uint8 stagedCount = 0;
		// Changes whenever the source generator is set from outside a fill (SetMode, rollback). A fill that started before a change
		// is discarded, so a stale fill never overwrites the generator.
		uint32 producerGeneration = 0;
		RingBuffer<uint8, loopbackSize, Memory::Inside, RingAccess::locked, RingMarks::transactional> loopback;
		// The GetCounters and GetFlashStatus answers, little-endian. They live in the object because the data stage reads them after the
		// call returns. The two answers are never in flight together, so one array holds the longer of them.
		std::array<uint8, BenchProtocol::CountersSize> answer{};
		bool reconnectRequested = false;
		uint16 reconnectDelayMs = 0;
		// The flash source's two stages, the flash address of the next byte the producer takes, and the address of the next byte the main
		// loop reads. Both wrap at the filled length.
		std::array<FlashStage, flashStageCount> flashStages{};
		uint32 consumeAddress = 0;
		uint32 readAddress = 0;
		// The stages form a ring: the main loop loads them in turn and the producer takes them in the same turn, so the stream stays in
		// flash order. Taking the first ready stage by index would send a newer stage before an older one.
		uint8 loadStage = 0;
		uint8 consumeStage = 0;
		// The last vendor request that changes the bench, for the main loop's log. Set in the request handler and taken by the main loop.
		bool requestPending = false;
		uint8 lastRequest = 0;
		uint16 lastRequestValue = 0;


	public:
		explicit BenchFunction(const UsbFunctionLayout& layout, BenchFlash& flashJob)
			: VendorBulkStreamFunction<benchPacketsPerTransfer>(layout), benchFlash(flashJob) {
			counters.firstErrorOffset = noErrorOffset;
		}


		// Reports the device's adapter error total. usbErrors counts the increase since the previous report, and counts from zero
		// after a ResetCounters. A total below the previous one means the device counted from zero again, so the whole total is new.
		void SetUsbErrorTotal(uint32 total) {
			System::CriticalSection(true);
			if (total >= usbErrorTotal) {
				counters.usbErrors += total - usbErrorTotal;
			} else {
				counters.usbErrors += total;
			}

			usbErrorTotal = total;
			System::CriticalSection(false);
		}


		// Called after the device restarts (Reconnect): the device counts its adapter errors from zero again, so the baseline is
		// zero too. Called from the main loop, which is the only caller of SetUsbErrorTotal().
		void ResetUsbErrorBaseline() {
			System::CriticalSection(true);
			usbErrorTotal = 0;
			System::CriticalSection(false);
		}


		void TakeCountersSnapshot(BenchProtocol::Counters& out) {
			System::CriticalSection(true);
			out = counters;
			System::CriticalSection(false);
		}


		BenchProtocol::Mode GetMode() const {
			return mode;
		}


		BenchProtocol::Source GetSource() const {
			return source;
		}


		// Returns true once for each Reconnect request, with the time the host asked the pull-up to stay off.
		bool TakeReconnectRequest(uint16& delayMs) {
			System::CriticalSection(true);
			bool pending = reconnectRequested;
			delayMs = reconnectDelayMs;
			reconnectRequested = false;
			System::CriticalSection(false);
			return pending;
		}


		// Returns true once for each bench request that changed the device since the last call (SetMode, ResetCounters, Reconnect,
		// FillFlash, SelectSource), with its request code and wValue. Only the last of several requests between two calls is kept.
		bool TakeRequestRecord(uint8& request, uint16& value) {
			System::CriticalSection(true);
			bool pending = requestPending;
			request = lastRequest;
			value = lastRequestValue;
			requestPending = false;
			System::CriticalSection(false);
			return pending;
		}


		// Reads one stage of the flash source into the free stage, when the source is Flash and a stage is free. Main loop only. Returns
		// true when a read ran; status is the result of that read.
		bool ReadFlashStage(ResultStatus& status) {
			status = ResultStatus::ok;
			System::CriticalSection(true);
			uint8 index = loadStage;
			if (source != BenchProtocol::Source::Flash || flashStages[index].state != FlashStageState::Free) {
				System::CriticalSection(false);
				return false;
			}

			flashStages[index].state = FlashStageState::Loading;
			uint32 generation = producerGeneration;
			uint32 address = readAddress;
			uint32 length = benchFlash.GetFilledBytes();
			System::CriticalSection(false);

			if (length == 0) {
				System::CriticalSection(true);
				flashStages[index].state = FlashStageState::Free;
				System::CriticalSection(false);
				status = ResultStatus::notReady;
				return true;
			}

			// A stage can cross the end of the filled length, or hold several passes of a short fill: the loop reads the pieces in order,
			// and each piece ends at the length or at the stage's end, whichever is first.
			uint32 filled = 0;
			while (filled < flashStageBytes && status == ResultStatus::ok) {
				uint32 piece = std::min(flashStageBytes - filled, length - address);
				status = benchFlash.ReadBytes(address, std::span<uint8>(flashStages[index].bytes.data() + filled, piece));
				filled += piece;
				address += piece;
				if (address >= length) {
					address = 0;
				}
			}

			System::CriticalSection(true);
			if (status == ResultStatus::ok && generation == producerGeneration) {
				flashStages[index].readOffset = 0;
				flashStages[index].state = FlashStageState::Ready;
				readAddress = address;
				loadStage = static_cast<uint8>((index + 1U) % flashStageCount);
			} else {
				flashStages[index].state = FlashStageState::Free;
			}

			System::CriticalSection(false);
			return true;
		}


		void OnBusReset() override {
			VendorBulkStreamFunction<benchPacketsPerTransfer>::OnBusReset();
			counters.busResets++;
		}


		ResultStatus OnControlRequest(const UsbSetupPacket& setup, UsbDeviceContext& context) override {
			if (setup.type != UsbRequestType::Vendor || setup.recipient != UsbRecipient::Interface) {
				return ResultStatus::notSupported;
			}

			if (setup.index != BenchProtocol::InterfaceNumber) {
				return ResultStatus::notSupported;
			}

			if (setup.request == static_cast<uint8>(BenchProtocol::Request::GetCounters)) {
				return SendCounters(setup, context);
			}

			if (setup.request == static_cast<uint8>(BenchProtocol::Request::GetFlashStatus)) {
				return SendFlashStatus(setup, context);
			}

			// The other requests carry no data stage. A request that sends data is refused, which stalls it.
			if (setup.direction != UsbDirection::Out || setup.length != 0) {
				return ResultStatus::invalidParameter;
			}

			if (setup.request == static_cast<uint8>(BenchProtocol::Request::SetMode)) {
				if (setup.value > static_cast<uint16>(BenchProtocol::Mode::Loopback)) {
					return ResultStatus::invalidParameter;
				}

				ApplyMode(static_cast<BenchProtocol::Mode>(setup.value));
				RecordRequest(setup.request, setup.value);
				return ResultStatus::ok;
			}

			if (setup.request == static_cast<uint8>(BenchProtocol::Request::ResetCounters)) {
				ClearCounters();
				RecordRequest(setup.request, setup.value);
				return ResultStatus::ok;
			}

			if (setup.request == static_cast<uint8>(BenchProtocol::Request::Reconnect)) {
				// Acknowledged here: the core sends the status stage when this returns ok. The main loop drops D+ afterwards, so
				// the disconnect never cuts the request short.
				reconnectDelayMs = setup.value;
				reconnectRequested = true;
				RecordRequest(setup.request, setup.value);
				return ResultStatus::ok;
			}

			if (setup.request == static_cast<uint8>(BenchProtocol::Request::FillFlash)) {
				// The flash source reads the flash that a fill erases, so a fill is refused while the source is Flash. Select Ram first.
				if (source == BenchProtocol::Source::Flash) {
					return ResultStatus::notReady;
				}

				ResultStatus status = benchFlash.StartFill(setup.value);
				RecordRequest(setup.request, setup.value);
				return status;
			}

			if (setup.request == static_cast<uint8>(BenchProtocol::Request::SelectSource)) {
				if (setup.value > static_cast<uint16>(BenchProtocol::Source::Flash)) {
					return ResultStatus::invalidParameter;
				}

				// The flash is read only after a fill has finished: a fill that is running or has failed refuses the source.
				if (setup.value == static_cast<uint16>(BenchProtocol::Source::Flash) && !benchFlash.IsDone()) {
					return ResultStatus::notReady;
				}

				SelectSourceNow(static_cast<BenchProtocol::Source>(setup.value));
				RecordRequest(setup.request, setup.value);
				return ResultStatus::ok;
			}

			return ResultStatus::notSupported;
		}


	protected:
		size_t ProduceIn(std::span<uint8> packets) override {
			if (mode == BenchProtocol::Mode::Source || mode == BenchProtocol::Mode::SourceAndSink) {
				if (source == BenchProtocol::Source::Flash) {
					return TakeFlash(packets);
				}

				return FillPattern(packets);
			}

			if (mode == BenchProtocol::Mode::Loopback) {
				return TakeLoopback(packets);
			}

			return 0;
		}


		// The oldest stage completed. The stage behind it, if any, stays staged until its own transfer completes. The engine calls
		// this outside any section when a claimed Pump() commits, so a bus reset can land just before it. ResetData() does not give
		// the stages back, so the completed stage is still staged then, and the commit counts it: its bytes went out before the reset.
		// An empty list means nothing to commit, and the commit then does nothing.
		void CommitIn(size_t count) override {
			bool fromLoopback = false;
			System::CriticalSection(true);
			if (stagedCount > 0) {
				StagedIn completed = PopStaged();
				fromLoopback = completed.fromLoopback;
				counters.bytesSent += count;
			}

			System::CriticalSection(false);

			// The ring commits every marked read at once. Only one loopback stage is ever outstanding (TakeLoopback enforces it),
			// so this commits exactly the completed stage. After a reset the loopback ring is empty and the commit does nothing.
			if (fromLoopback) {
				loopback.CommitReads();
			}
		}


		// Every outstanding stage was abandoned, so the pattern bytes go back to the generator, the flash bytes are read again from the
		// flash, and the loopback bytes are unmarked, so the next start sends them again.
		void RollbackIn() override {
			RestoreStaged();
		}


		bool CanAcceptOut() const override {
			if (mode == BenchProtocol::Mode::Loopback) {
				return loopback.GetFreeSpace() >= outStage.size();
			}

			// Other modes accept and drop the host's data, so the OUT endpoint never NAKs.
			return true;
		}


		void StoreOut(std::span<const uint8> data) override {
			counters.bytesReceived += data.size();
			if (mode == BenchProtocol::Mode::Sink || mode == BenchProtocol::Mode::SourceAndSink) {
				CheckPattern(data);
			}

			// One ring call per packet, so the copy in each section stays a packet long. StoreOut() gets one packet per call, and
			// CanAcceptOut() made room for it, so the loop below takes one pass.
			if (mode == BenchProtocol::Mode::Loopback) {
				for (size_t position = 0; position < data.size(); position += BenchProtocol::BulkPacketSize) {
					size_t chunk = std::min(static_cast<size_t>(BenchProtocol::BulkPacketSize), data.size() - position);
					loopback.Push(data.subspan(position, chunk));
				}
			}
		}


		// Only the loopback ring is cleared here. The stages go back through RollbackIn(), which the engine calls once for each session
		// change: ResetIn() when no claim is held, and LeaveClaim() when one is. Restoring here as well would give a stage back twice when
		// a reset lands inside a claimed Pump(), and it would empty the staged list that the claim's commit still reads.
		void ResetData() override {
			loopback.Clear();
		}


	private:
		// SetMode: a new mode starts both generators from the seed, and the counters start from zero. The flash source starts again at
		// address 0, so a run after SetMode reads the flash from its first byte, as the pattern does.
		void ApplyMode(BenchProtocol::Mode value) {
			mode = value;
			sourceGenerator.Reset();
			sinkGenerator.Reset();
			// Stages already handed out still go out. If one is abandoned later, its bytes restart from the new seed, as the new mode does.
			for (uint8 index = 0; index < stagedCount; index++) {
				staged[index].sourceStart.Reset();
				staged[index].flashStart = 0;
			}

			producerGeneration++;
			ResetFlashStream();
			sinkOffset = 0;
			loopback.Clear();
			ClearCounters();
		}


		// SelectSource: the source changes at once. Both flash stages are given back, and the flash stream starts at address 0.
		void SelectSourceNow(BenchProtocol::Source value) {
			System::CriticalSection(true);
			source = value;
			for (uint8 index = 0; index < stagedCount; index++) {
				staged[index].flashStart = 0;
			}

			ResetFlashStream();
			System::CriticalSection(false);
		}


		// Starts the flash stream at address 0: both stages are free and no byte of the flash is held. The caller holds no section.
		void ResetFlashStream() {
			System::CriticalSection(true);
			consumeAddress = 0;
			readAddress = 0;
			for (uint8 index = 0; index < flashStageCount; index++) {
				flashStages[index].state = FlashStageState::Free;
				flashStages[index].readOffset = 0;
			}

			loadStage = 0;
			consumeStage = 0;
			producerGeneration++;
			System::CriticalSection(false);
		}


		// The flash address that count bytes after address reach, in a fill of benchFlash.GetFilledBytes() bytes.
		uint32 AdvanceFlashAddress(uint32 address, uint32 count) const {
			uint32 length = benchFlash.GetFilledBytes();
			if (length == 0) {
				return 0;
			}

			return static_cast<uint32>((static_cast<uint64>(address) + count) % length);
		}


		// The producer's IN bytes from the flash: the next packet of the ready stage, copied into the base's stage. The copy runs outside
		// the section, and the stage is committed only when no rollback ran during it.
		size_t TakeFlash(std::span<uint8> packets) {
			System::CriticalSection(true);
			uint8 index = consumeStage;
			if (flashStages[index].state != FlashStageState::Ready) {
				System::CriticalSection(false);
				return 0;
			}

			uint32 generation = producerGeneration;
			uint32 start = consumeAddress;
			uint32 offset = flashStages[index].readOffset;
			System::CriticalSection(false);

			uint32 count = static_cast<uint32>(std::min(packets.size(), static_cast<size_t>(flashStageBytes - offset)));
			for (uint32 position = 0; position < count; position++) {
				packets[position] = flashStages[index].bytes[offset + position];
			}

			System::CriticalSection(true);
			uint32 taken = 0;
			if (generation == producerGeneration && flashStages[index].state == FlashStageState::Ready && flashStages[index].readOffset == offset) {
				taken = count;
				PushStaged(MakeFlashStaged(start, count));
				flashStages[index].readOffset += count;
				if (flashStages[index].readOffset == flashStageBytes) {
					flashStages[index].state = FlashStageState::Free;
					consumeStage = static_cast<uint8>((index + 1U) % flashStageCount);
				}

				consumeAddress = AdvanceFlashAddress(start, count);
			}

			System::CriticalSection(false);
			return taken;
		}


		static StagedIn MakeFlashStaged(uint32 start, uint32 bytes) {
			StagedIn record;
			record.bytes = bytes;
			record.fromFlash = true;
			record.flashStart = start;
			return record;
		}


		// Gives every outstanding stage back. The source generator goes back to the start of the oldest source stage, the flash stream
		// goes back to the start of the oldest flash stage, and the loopback marks are released. producerGeneration changes, so a fill
		// or a read that began before this call is discarded.
		void RestoreStaged() {
			bool restoredSource = false;
			bool restoredFlash = false;
			bool releaseLoopback = false;
			System::CriticalSection(true);
			for (uint8 index = 0; index < stagedCount; index++) {
				if (staged[index].fromLoopback) {
					releaseLoopback = true;
				} else if (staged[index].fromFlash) {
					if (!restoredFlash) {
						consumeAddress = staged[index].flashStart;
						restoredFlash = true;
					}
				} else if (!restoredSource) {
					sourceGenerator = staged[index].sourceStart;
					restoredSource = true;
				}
			}

			stagedCount = 0;
			// The stages the main loop holds are read again from the consumer's position: both stages are given back.
			readAddress = consumeAddress;
			for (uint8 index = 0; index < flashStageCount; index++) {
				flashStages[index].state = FlashStageState::Free;
				flashStages[index].readOffset = 0;
			}

			loadStage = 0;
			consumeStage = 0;
			producerGeneration++;
			System::CriticalSection(false);

			// The ring takes its own critical section, so its marks are released outside this one.
			if (releaseLoopback) {
				loopback.RollbackReads();
			}
		}


		// Records a request for the main loop's log. The caller is the request handler.
		void RecordRequest(uint8 request, uint16 value) {
			System::CriticalSection(true);
			lastRequest = request;
			lastRequestValue = value;
			requestPending = true;
			System::CriticalSection(false);
		}


		ResultStatus SendCounters(const UsbSetupPacket& setup, UsbDeviceContext& context) {
			if (setup.direction != UsbDirection::In) {
				return ResultStatus::invalidParameter;
			}

			PutLittleEndian(0, counters.bytesSent, 8);
			PutLittleEndian(8, counters.bytesReceived, 8);
			PutLittleEndian(16, counters.receiveErrors, 4);
			PutLittleEndian(20, counters.firstErrorOffset, 4);
			PutLittleEndian(24, counters.busResets, 4);
			PutLittleEndian(28, counters.usbErrors, 4);
			return context.ControlSendData(answer);
		}


		// GetFlashStatus: the state, the filled length and the elapsed time of the fill, little-endian, FlashStatusSize bytes.
		ResultStatus SendFlashStatus(const UsbSetupPacket& setup, UsbDeviceContext& context) {
			if (setup.direction != UsbDirection::In) {
				return ResultStatus::invalidParameter;
			}

			BenchProtocol::FlashStatus status{};
			benchFlash.GetStatus(status);
			PutLittleEndian(0, status.state, 4);
			PutLittleEndian(4, status.filledBytes, 4);
			PutLittleEndian(8, status.elapsedMs, 4);
			return context.ControlSendData(std::span<const uint8>(answer.data(), BenchProtocol::FlashStatusSize));
		}


		// Its own loop, not ByteConverter's run-time width Put: the shared form makes OnControlRequest 24 B larger in this image
		// (Release, Cortex-M4).
		void PutLittleEndian(size_t offset, uint64 value, size_t size) {
			for (size_t index = 0; index < size; index++) {
				answer[offset + index] = static_cast<uint8>(value >> (8 * index));
			}
		}


		// The fill runs with interrupts enabled. It takes tens of microseconds, and a masked section that long would delay the
		// release of the next IN buffer. So it works on a copy, and the copy is committed only when no SetMode or rollback ran
		// during the fill; otherwise the fill is discarded and the base asks again.
		size_t FillPattern(std::span<uint8> packets) {
			System::CriticalSection(true);
			BenchProtocol::PatternGenerator start = sourceGenerator;
			uint32 generation = producerGeneration;
			System::CriticalSection(false);

			BenchProtocol::PatternGenerator next = start;
			next.Fill(packets);

			System::CriticalSection(true);
			bool committed = generation == producerGeneration;
			if (committed) {
				sourceGenerator = next;
				PushStaged(StagedIn{ start, static_cast<uint32>(packets.size()), false });
			}

			System::CriticalSection(false);
			return committed ? packets.size() : 0;
		}


		size_t TakeLoopback(std::span<uint8> packets) {
			// Only one loopback stage is outstanding at a time. A staged loopback record blocks the next take even when the ring has
			// no marks: ApplyMode() clears the marks while the stage is still in flight. PeekMultiple() reads from the ring's start,
			// which holds the marked bytes of the stage in flight, and the ring commits all marks at once, so a second stage could
			// not be committed alone.
			System::CriticalSection(true);
			bool stageOutstanding = HasStagedLoopback();
			System::CriticalSection(false);
			if (stageOutstanding || loopback.GetUncommittedCount() > 0) {
				return 0;
			}

			uint16 wanted = static_cast<uint16>(packets.size());
			if (wanted > loopback.Size()) {
				wanted = loopback.Size();
			}

			// One peek per packet keeps each critical section to a packet, as the vendor function does. The ring's calls each take
			// their own critical section, and sections do not nest, so the peeks and the mark below are separate steps. ApplyMode()
			// can run between them, during a SetMode request. The mark then either fails, because the ring was emptied, or marks
			// bytes that arrived after the clear. In the second case the loopback stream after that SetMode sends or skips up to one
			// stage of bytes. SetMode already restarts the host's stream, so this is accepted rather than locked out.
			uint16 count = 0;
			while (count < wanted) {
				uint16 chunk = static_cast<uint16>(wanted - count);
				if (chunk > BenchProtocol::BulkPacketSize) {
					chunk = BenchProtocol::BulkPacketSize;
				}

				uint16 peeked = loopback.PeekMultiple(packets.data() + count, chunk, count);
				count = static_cast<uint16>(count + peeked);
				if (peeked < chunk) {
					break;
				}
			}

			if (count == 0) {
				return 0;
			}

			// The bytes stay in the ring, marked as read, until CommitIn() or RollbackIn() settles the transfer.
			if (loopback.MarkRead(count) != ResultStatus::ok) {
				return 0;
			}

			System::CriticalSection(true);
			PushStaged(StagedIn{ sourceGenerator, static_cast<uint32>(count), true });
			System::CriticalSection(false);
			return count;
		}


		// The caller holds the critical section, because the section does not nest.
		void PushStaged(const StagedIn& record) {
			SystemAssert(stagedCount < VendorBulkFunctionBase::InStageCount);
			staged[stagedCount] = record;
			stagedCount++;
		}


		// The caller holds the critical section. Returns the oldest stage, which is the one the base commits.
		StagedIn PopStaged() {
			SystemAssert(stagedCount > 0);
			StagedIn oldest = staged[0];
			for (uint8 index = 1; index < stagedCount; index++) {
				staged[index - 1] = staged[index];
			}

			stagedCount--;
			return oldest;
		}


		// The caller holds the critical section.
		bool HasStagedLoopback() const {
			for (uint8 index = 0; index < stagedCount; index++) {
				if (staged[index].fromLoopback) {
					return true;
				}
			}

			return false;
		}


		// Checks the received bytes in chunks of one packet. The expected bytes of a chunk come from Fill(), so the compare is a tight
		// loop over a stack buffer. Only a chunk that differs takes the slow path, which counts each wrong byte.
		void CheckPattern(std::span<const uint8> data) {
			std::array<uint8, BenchProtocol::BulkPacketSize> expected{};
			size_t position = 0;
			while (position < data.size()) {
				size_t count = data.size() - position;
				if (count > expected.size()) {
					count = expected.size();
				}

				std::span<uint8> window(expected.data(), count);
				sinkGenerator.Fill(window);
				std::span<const uint8> received = data.subspan(position, count);
				if (!std::equal(received.begin(), received.end(), window.begin())) {
					CountMismatches(received, window, sinkOffset + position);
				}

				position += count;
			}

			sinkOffset += data.size();
		}


		// The slow path of CheckPattern(). firstOffset is the stream offset of received[0].
		void CountMismatches(std::span<const uint8> received, std::span<const uint8> expected, uint64 firstOffset) {
			for (size_t index = 0; index < received.size(); index++) {
				if (received[index] != expected[index]) {
					counters.receiveErrors++;

					// firstErrorOffset is 32 bits wide. Past 4 GiB of checked data per SetMode it is not recorded, so after that it
					// stays noErrorOffset even when errors occur.
					uint64 offset = firstOffset + index;
					if (counters.firstErrorOffset == noErrorOffset && offset < noErrorOffset) {
						counters.firstErrorOffset = static_cast<uint32>(offset);
					}
				}
			}
		}


		// ResetCounters: the counters go back to zero, the mode and the generators stay as they are. usbErrors starts again
		// from zero. Adapter errors counted between the last report and this call are counted into the new value as well, so
		// it can include up to one report interval of errors from before the reset.
		void ClearCounters() {
			counters = BenchProtocol::Counters{};
			counters.firstErrorOffset = noErrorOffset;
		}
	};
}
