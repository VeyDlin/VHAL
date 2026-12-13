#pragma once
#include <DemoProducts.h>
#include <DownloadProtocol.h>
#include <SensorRecord.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Protocols/Usb/Class/Vendor/VendorBulkStreamFunction.h>
#include <Protocols/Usb/Device/UsbFunction.h>
#include <Protocols/Usb/UsbProtocol.h>
#include <Utilities/Database/RingStore/Format.h>
#include <System/System.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


namespace DemoRingStoreDownload {
	// Packets per IN transfer buffer: 32 packets of 64 bytes, a 2048-byte transfer, as the bench uses.
	constexpr uint8 ringStoreDownloadPacketsPerTransfer = 32;


	// What GetInfo reports, read under a critical section by the main loop's store.
	struct RingStoreDownloadStatus {
		RingStoreDownloadProtocol::State state = RingStoreDownloadProtocol::State::Idle;
		uint32 errorStatus = 0;
		uint32 fillWritten = 0;
		uint32 fillRequested = 0;
		uint64 streamBytesSent = 0;
		uint32 eraseUnitsDone = 0;
		uint32 eraseUnitsTotal = 0;
		uint32 streamSectorCount = 0;
		uint64 oldestPosition = 0;
		uint64 endPosition = 0;
		uint32 slotsPerSector = 0;
		uint32 sectorCount = 0;
	};


	// The store's layout as the main loop last published it: the positions and the sector counts that GetInfo reports.
	struct RingStoreLayout {
		uint64 oldestPosition = 0;
		uint64 endPosition = 0;
		uint32 slotsPerSector = 0;
		uint32 sectorCount = 0;
	};


	// The vendor bulk function of the ring store download. The requests are those of DownloadProtocol.h. A fill is only recorded here: the
	// main loop runs it, and reports its progress with SetFillWritten() and FinishFill(). A StartSectors request is resolved by the main loop,
	// which asks the store for the sectors that hold the position, and then calls CompleteSectorStream(). A stream is read by the main loop
	// from the flash into a ring of two RAM stages (ReadStage()), and the IN producer copies the stage's next packet into the vendor base's
	// stage, as the bench's flash source does. A transfer the host abandons gives its bytes back (RollbackIn()), so the stream restarts where
	// it left off. The OUT endpoint never arms, because no consumer is set: the host only reads.
	class RingStoreDownloadFunction : public VendorBulkStreamFunction<ringStoreDownloadPacketsPerTransfer> {
	public:
		// The region of the store: 15 MB at address 0, in erase units of 64 KB, which is 240 erase units. The records are SensorRecord.
		static constexpr uint32 regionStart = 0U;
		static constexpr uint32 regionBytes = 15U * 1048576U;
		static constexpr uint32 eraseUnitBytes = 65536U;
		static constexpr uint32 eraseUnitCount = regionBytes / eraseUnitBytes;
		static constexpr uint32 recordBytes = static_cast<uint32>(sizeof(SensorRecord));
		static constexpr uint32 slotBytes = recordBytes + static_cast<uint32>(RingStore::slotChecksumBytes);


	private:
		// The largest fill: the count is a 31-bit number, so the store never sees a record count it cannot hold in the request.
		static constexpr uint32 maximumFillRecords = 0x7FFFFFFFU;
		// The flash stream's RAM stages: 8 KB each. Two of them: one is sent while the other is read from the flash.
		static constexpr uint32 flashStageBytes = 8192U;
		static constexpr uint8 flashStageCount = 2;


		// Free: the main loop may load it. Loading: the main loop is reading it from the flash. Ready: its bytes wait for the producer.
		enum class StageState : uint8 {
			Free = 0,
			Loading = 1,
			Ready = 2
		};


		struct Stage {
			std::array<uint8, flashStageBytes> bytes{};
			// The bytes the read put in the stage: less than the stage at the end of the stream.
			uint32 validBytes = 0;
			// The producer's position in the stage: the next byte it copies out.
			uint32 readOffset = 0;
			StageState state = StageState::Free;
		};


		// What one IN transfer needs to be committed or rolled back: the stream position its bytes start at, how many stream bytes it has, and
		// how many of them are the stream header.
		struct StagedIn {
			uint32 start = 0;
			uint32 bytes = 0;
			uint32 headerBytes = 0;
		};


		IRawFlash& rawFlash;
		RingStoreDownloadProtocol::State state = RingStoreDownloadProtocol::State::Idle;
		ResultStatus errorStatus = ResultStatus::ok;
		// The fill: its requested count, the records appended, whether the main loop has taken it, and whether an Abort asked to stop it.
		uint32 fillRequested = 0;
		uint32 fillWritten = 0;
		bool fillStarted = false;
		bool fillAbortRequested = false;
		// The StartSectors request the main loop has not taken yet: its start position and its stream id. The number counts the accepted requests,
		// so a request the main loop resolves late, after an Abort and a new request, is not completed as the new one.
		bool sectorRequestPending = false;
		uint64 sectorRequestFrom = 0;
		uint32 sectorRequestStreamId = 0;
		uint32 sectorRequestNumber = 0;
		// The stream: its runs of region bytes, in stream order, the region bytes it has (the runs' total), the bytes the host has received
		// (region bytes only), and the stream positions of the next byte the main loop reads and the next byte the producer takes. A stream
		// position counts the header first.
		std::array<RingStoreDownloadProtocol::StreamRun, RingStoreDownloadProtocol::MaximumStreamRuns> streamRuns{};
		uint8 streamRunCount = 0;
		uint32 streamLength = 0;
		uint32 streamTotal = 0;
		uint64 streamBytesSent = 0;
		uint32 streamSectorCount = 0;
		uint32 readPosition = 0;
		uint32 consumePosition = 0;
		// Changes whenever the stream is restarted or rolled back. A read that began before a change is discarded.
		uint32 generation = 0;
		// The stream header: built when the stream starts. The first stage carries it, so every IN transfer after it is whole packets.
		std::array<uint8, RingStoreDownloadProtocol::StreamHeaderBytes> header{};
		// The format's erase progress: the erase units erased so far, and the total of the region. The erased count is the block view's.
		uint32 eraseUnitsDone = 0;
		uint32 eraseUnitsTotal = regionBytes / eraseUnitBytes;
		// The store's layout as the main loop last published it.
		RingStoreLayout published;
		std::array<Stage, flashStageCount> stages{};
		uint8 loadStage = 0;
		uint8 consumeStage = 0;
		// The IN transfers the vendor base has taken and not yet committed or rolled back, oldest first.
		std::array<StagedIn, VendorBulkFunctionBase::InStageCount> staged{};
		uint8 stagedCount = 0;
		// The GetInfo answer and the data stage of StartFill, StartRead and StartSectors. They live in the object because the data stage reads
		// them after the request returns.
		std::array<uint8, RingStoreDownloadProtocol::InfoSize> answer{};
		std::array<uint8, RingStoreDownloadProtocol::SectorsRequestBytes> requestData{};
		// The bulk OUT endpoint is closed while a stream runs, so the IN chain of the USB adapter can arm (see UsbDeviceAdapterNRF52.h).
		bool outClosedForStream = false;


	public:
		RingStoreDownloadFunction(const UsbFunctionLayout& layout, IRawFlash& flash) : VendorBulkStreamFunction<ringStoreDownloadPacketsPerTransfer>(layout), rawFlash(flash) {
		}


		// The state, the progress and the failure of the device, copied under a critical section.
		void TakeStatus(RingStoreDownloadStatus& out) {
			System::CriticalSection(true);
			out.state = state;
			out.errorStatus = static_cast<uint32>(errorStatus);
			out.fillWritten = fillWritten;
			out.fillRequested = fillRequested;
			out.streamBytesSent = streamBytesSent;
			out.eraseUnitsDone = eraseUnitsDone;
			out.eraseUnitsTotal = eraseUnitsTotal;
			out.streamSectorCount = streamSectorCount;
			out.oldestPosition = published.oldestPosition;
			out.endPosition = published.endPosition;
			out.slotsPerSector = published.slotsPerSector;
			out.sectorCount = published.sectorCount;
			System::CriticalSection(false);
		}


		// Publishes the store's layout for GetInfo. The main loop calls it after the store changes: after the mount and after each step of a fill.
		void SetStoreLayout(const RingStoreLayout& storeLayout) {
			System::CriticalSection(true);
			published = storeLayout;
			System::CriticalSection(false);
		}


		// Returns true once, when a StartFill has been accepted and the main loop has not taken it yet. The count is the one requested.
		bool TakeFillStart(uint32& recordCount) {
			System::CriticalSection(true);
			bool take = state == RingStoreDownloadProtocol::State::Filling && !fillStarted;
			if (take) {
				fillStarted = true;
				recordCount = fillRequested;
			}

			System::CriticalSection(false);
			return take;
		}


		// Returns true once, when a StartSectors has been accepted and the main loop has not resolved it yet. The position is the one requested,
		// and number is the request's number, which the completion gives back.
		bool TakeSectorRequest(uint64& fromPosition, uint32& number) {
			System::CriticalSection(true);
			bool take = state == RingStoreDownloadProtocol::State::Preparing && sectorRequestPending;
			if (take) {
				sectorRequestPending = false;
				fromPosition = sectorRequestFrom;
				number = sectorRequestNumber;
			}

			System::CriticalSection(false);
			return take;
		}


		// Starts the stream of the StartSectors request with this number: the sectors are the sectorCount sectors from the erase unit firstIndex, in
		// ring order, which wrap the region's end once at most. firstSequence is the sequence of the first sector; clamped is the start-clamped flag.
		// A request that an Abort has dropped, or that a later request replaced, is not started. Main loop only.
		void CompleteSectorStream(uint32 number, uint32 firstIndex, uint32 firstSequence, uint32 sectorCount, bool clamped) {
			System::CriticalSection(true);
			if (state != RingStoreDownloadProtocol::State::Preparing || number != sectorRequestNumber) {
				System::CriticalSection(false);
				return;
			}

			streamRunCount = static_cast<uint8>(RingStoreDownloadProtocol::GetSectorRuns(regionStart, firstIndex, sectorCount, eraseUnitCount, eraseUnitBytes, streamRuns.data()));
			uint16 flags = clamped ? RingStoreDownloadProtocol::SectorFlagStartClamped : static_cast<uint16>(0);
			PutLittleEndian(header, RingStoreDownloadProtocol::SectorStreamHeaderLayout::magic, RingStoreDownloadProtocol::StreamMagic, 2);
			PutLittleEndian(header, RingStoreDownloadProtocol::SectorStreamHeaderLayout::version, RingStoreDownloadProtocol::Version, 2);
			PutLittleEndian(header, RingStoreDownloadProtocol::SectorStreamHeaderLayout::streamId, sectorRequestStreamId, 4);
			PutLittleEndian(header, RingStoreDownloadProtocol::SectorStreamHeaderLayout::firstSequence, firstSequence, 4);
			PutLittleEndian(header, RingStoreDownloadProtocol::SectorStreamHeaderLayout::sectorCount, sectorCount, 2);
			PutLittleEndian(header, RingStoreDownloadProtocol::SectorStreamHeaderLayout::flags, flags, 2);
			streamLength = sectorCount * eraseUnitBytes;
			streamSectorCount = sectorCount;
			StartStreamLocked(streamLength);
			System::CriticalSection(false);
		}


		// Ends a StartSectors request that could not be resolved: the device is in Error until an Abort. Main loop only.
		void FailSectorRequest(uint32 number, ResultStatus status) {
			System::CriticalSection(true);
			if (state == RingStoreDownloadProtocol::State::Preparing && number == sectorRequestNumber) {
				state = RingStoreDownloadProtocol::State::Error;
				errorStatus = status;
				sectorRequestPending = false;
			}

			System::CriticalSection(false);
		}


		// True when an Abort asked the running fill to stop. The main loop checks it between steps and inside the format's waits.
		bool IsFillAbortRequested() {
			System::CriticalSection(true);
			bool requested = fillAbortRequested;
			System::CriticalSection(false);
			return requested;
		}


		// The main loop's count of the records appended so far by the fill.
		void SetFillWritten(uint32 count) {
			System::CriticalSection(true);
			fillWritten = count;
			System::CriticalSection(false);
		}


		// Ends the fill. An Abort that asked for the stop returns the device to idle whatever the status; ok returns it to idle; anything else
		// is the failure, and the device is in Error until an Abort.
		void FinishFill(ResultStatus status) {
			System::CriticalSection(true);
			if (fillAbortRequested) {
				state = RingStoreDownloadProtocol::State::Idle;
				fillAbortRequested = false;
				errorStatus = ResultStatus::ok;
			}
			else if (status == ResultStatus::ok) {
				state = RingStoreDownloadProtocol::State::Idle;
			}
			else {
				state = RingStoreDownloadProtocol::State::Error;
				errorStatus = status;
			}

			fillStarted = false;
			System::CriticalSection(false);
		}


		// Reads one stage of the stream into the free stage, when a stream runs and a stage is free. Main loop only. The stream is the header and
		// then the region bytes, packed with no gap, so every stage but the last holds flashStageBytes stream bytes: a multiple of the packet
		// size. The first stage holds the header and flashStageBytes minus its length of region bytes. A stage may cross from one run of the
		// stream to the next: the pieces of GetStreamPieces are read in order. Returns true when a read ran; status is the result of that
		// read. A failed read ends the stream in Error.
		bool ReadStage(ResultStatus& status) {
			status = ResultStatus::ok;
			System::CriticalSection(true);
			uint8 index = loadStage;
			if (state != RingStoreDownloadProtocol::State::Streaming || stages[index].state != StageState::Free || readPosition >= streamTotal) {
				System::CriticalSection(false);
				return false;
			}

			stages[index].state = StageState::Loading;
			uint32 generationAtStart = generation;
			uint32 position = readPosition;
			uint32 length = std::min(flashStageBytes, streamTotal - position);
			std::array<RingStoreDownloadProtocol::StreamRun, RingStoreDownloadProtocol::MaximumStreamRuns> runs = streamRuns;
			uint8 runCount = streamRunCount;
			System::CriticalSection(false);

			std::array<RingStoreDownloadProtocol::StreamPiece, RingStoreDownloadProtocol::MaximumStreamPieces> pieces{};
			size_t pieceCount = RingStoreDownloadProtocol::GetStreamPieces(runs.data(), runCount, position, length, pieces.data());
			ResultStatus readStatus = ResultStatus::ok;
			size_t stageOffset = 0;
			for (size_t pieceIndex = 0; pieceIndex < pieceCount && readStatus == ResultStatus::ok; pieceIndex++) {
				const RingStoreDownloadProtocol::StreamPiece& piece = pieces[pieceIndex];
				for (size_t offset = 0; offset < piece.headerBytes; offset++) {
					stages[index].bytes[stageOffset + offset] = header[position + offset];
				}

				stageOffset += piece.headerBytes;
				if (piece.flashBytes > 0) {
					readStatus = rawFlash.Read(RawFlashAddress{ piece.flashAddress, 0U }, std::span<uint8>(stages[index].bytes.data() + stageOffset, piece.flashBytes));
					stageOffset += piece.flashBytes;
				}
			}

			System::CriticalSection(true);
			if (readStatus == ResultStatus::ok && generationAtStart == generation && state == RingStoreDownloadProtocol::State::Streaming) {
				stages[index].validBytes = length;
				stages[index].readOffset = 0;
				stages[index].state = StageState::Ready;
				readPosition = position + length;
				loadStage = static_cast<uint8>((index + 1U) % flashStageCount);
			}
			else {
				stages[index].state = StageState::Free;
				if (readStatus != ResultStatus::ok && generationAtStart == generation) {
					FailStreamLocked(readStatus);
				}
			}

			System::CriticalSection(false);
			status = readStatus;
			return true;
		}


		// Starts the format of the region at the start of a fill: the state is Formatting until EndFormat, and the erase progress starts at zero.
		// Main loop only.
		void BeginFormat() {
			System::CriticalSection(true);
			state = RingStoreDownloadProtocol::State::Formatting;
			eraseUnitsDone = 0;
			eraseUnitsTotal = regionBytes / eraseUnitBytes;
			System::CriticalSection(false);
		}


		// The erase units erased by the format so far, from the main loop's count. Ignored outside a format.
		void SetEraseProgress(uint32 erased) {
			System::CriticalSection(true);
			if (state == RingStoreDownloadProtocol::State::Formatting) {
				eraseUnitsDone = erased;
			}

			System::CriticalSection(false);
		}


		// Ends the format. The fill goes on as Filling, unless an Abort asked the fill to stop: then the state stays Formatting until FinishFill.
		// A failed format is the one FinishFill reports. Main loop only.
		void EndFormat() {
			System::CriticalSection(true);
			if (state == RingStoreDownloadProtocol::State::Formatting && !fillAbortRequested) {
				state = RingStoreDownloadProtocol::State::Filling;
			}

			eraseUnitsDone = 0;
			System::CriticalSection(false);
		}


		// The producer of the IN transfers, called by the vendor base. Its bytes come from the ready stage, whole packets while the stage has them.
		size_t ProduceIn(std::span<uint8> packets) override {
			System::CriticalSection(true);
			uint8 index = consumeStage;
			if (state != RingStoreDownloadProtocol::State::Streaming || stages[index].state != StageState::Ready) {
				System::CriticalSection(false);
				return 0;
			}

			uint32 generationAtStart = generation;
			uint32 start = consumePosition;
			uint32 offset = stages[index].readOffset;
			uint32 available = stages[index].validBytes - offset;
			System::CriticalSection(false);

			// Whole packets: the stages are whole packets (except the last of the stream), and the transfer takes as many of them as fit.
			size_t count = std::min(packets.size(), static_cast<size_t>(available));
			if (count == 0) {
				return 0;
			}

			for (size_t position = 0; position < count; position++) {
				packets[position] = stages[index].bytes[offset + position];
			}

			// The header bytes of this transfer: the first of the stream, when it starts inside the header.
			size_t headerCount = start < RingStoreDownloadProtocol::StreamHeaderBytes ? RingStoreDownloadProtocol::StreamHeaderBytes - start : 0;
			if (headerCount > count) {
				headerCount = count;
			}

			System::CriticalSection(true);
			size_t taken = 0;
			if (generationAtStart == generation && stages[index].state == StageState::Ready && stages[index].readOffset == offset) {
				taken = count;
				PushStaged(StagedIn{ start, static_cast<uint32>(count), static_cast<uint32>(headerCount) });
				stages[index].readOffset += static_cast<uint32>(count);
				consumePosition = start + static_cast<uint32>(count);
				if (stages[index].readOffset == stages[index].validBytes) {
					stages[index].state = StageState::Free;
					consumeStage = static_cast<uint8>((index + 1U) % flashStageCount);
				}
			}

			System::CriticalSection(false);
			return taken;
		}


		// The oldest IN transfer completed: its bytes count as received, and the stream ends when all of them are. The base calls this outside any
		// section, so a bus reset can land just before it; an empty list means nothing to commit.
		void CommitIn(size_t) override {
			System::CriticalSection(true);
			if (stagedCount > 0) {
				StagedIn completed = PopStaged();
				streamBytesSent += completed.bytes - completed.headerBytes;
				if (state == RingStoreDownloadProtocol::State::Streaming && streamBytesSent >= streamLength) {
					state = RingStoreDownloadProtocol::State::Idle;
				}
			}

			System::CriticalSection(false);
		}


		// Every outstanding transfer was abandoned: the producer's position goes back to the oldest of them, and the stages are read again from
		// there.
		void RollbackIn() override {
			System::CriticalSection(true);
			if (stagedCount > 0) {
				consumePosition = staged[0].start;
			}

			stagedCount = 0;
			ResetStagesLocked(consumePosition);
			System::CriticalSection(false);
		}


	protected:
		ResultStatus OnControlRequest(const UsbSetupPacket& setup, UsbDeviceContext& context) override {
			ReopenOutAfterStream(context);
			if (setup.type != UsbRequestType::Vendor || setup.recipient != UsbRecipient::Interface) {
				return ResultStatus::notSupported;
			}

			if (setup.index != RingStoreDownloadProtocol::InterfaceNumber) {
				return ResultStatus::notSupported;
			}

			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::GetInfo)) {
				return SendInfo(setup, context);
			}

			// The other requests take no wValue. A request with a data stage arrives in OnControlDataReceived.
			if (setup.value != 0) {
				return ResultStatus::invalidParameter;
			}

			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::Abort)) {
				if (setup.direction != UsbDirection::Out || setup.length != 0) {
					return ResultStatus::invalidParameter;
				}

				AbortRequest();
				return ResultStatus::ok;
			}

			if (setup.direction != UsbDirection::Out) {
				return ResultStatus::invalidParameter;
			}

			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::StartFill)) {
				if (setup.length != RingStoreDownloadProtocol::FillRequestBytes) {
					return ResultStatus::invalidParameter;
				}

				return context.ControlReceiveData(std::span<uint8>(requestData.data(), RingStoreDownloadProtocol::FillRequestBytes));
			}

			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::StartRead)) {
				if (setup.length != RingStoreDownloadProtocol::ReadRequestBytes) {
					return ResultStatus::invalidParameter;
				}

				return context.ControlReceiveData(std::span<uint8>(requestData.data(), RingStoreDownloadProtocol::ReadRequestBytes));
			}

			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::StartSectors)) {
				if (setup.length != RingStoreDownloadProtocol::SectorsRequestBytes) {
					return ResultStatus::invalidParameter;
				}

				return context.ControlReceiveData(std::span<uint8>(requestData.data(), RingStoreDownloadProtocol::SectorsRequestBytes));
			}

			return ResultStatus::notSupported;
		}


		ResultStatus OnControlDataReceived(const UsbSetupPacket& setup, std::span<const uint8> data, UsbDeviceContext& context) override {
			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::StartFill)) {
				if (data.size() != RingStoreDownloadProtocol::FillRequestBytes) {
					return ResultStatus::invalidParameter;
				}

				return StartFillRequest(GetLittleEndian32(data, 0));
			}

			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::StartRead)) {
				if (data.size() != RingStoreDownloadProtocol::ReadRequestBytes) {
					return ResultStatus::invalidParameter;
				}

				ResultStatus status = StartReadRequest(GetLittleEndian32(data, 0), GetLittleEndian32(data, 4), GetLittleEndian32(data, 8));
				if (status == ResultStatus::ok) {
					CloseOutForStream(context);
				}

				return status;
			}

			if (setup.request == static_cast<uint8>(RingStoreDownloadProtocol::Request::StartSectors)) {
				if (data.size() != RingStoreDownloadProtocol::SectorsRequestBytes) {
					return ResultStatus::invalidParameter;
				}

				ResultStatus status = StartSectorsRequest(GetLittleEndian64(data, 0), GetLittleEndian32(data, 8));
				if (status == ResultStatus::ok) {
					CloseOutForStream(context);
				}

				return status;
			}

			return ResultStatus::notSupported;
		}


	private:
		// The GetInfo answer. The fields are read under one critical section, so the state and the counters agree.
		ResultStatus SendInfo(const UsbSetupPacket& setup, UsbDeviceContext& context) {
			if (setup.direction != UsbDirection::In) {
				return ResultStatus::invalidParameter;
			}

			RingStoreDownloadStatus status;
			TakeStatus(status);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::version, RingStoreDownloadProtocol::Version, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::regionStart, regionStart, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::regionBytes, regionBytes, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::eraseUnitBytes, eraseUnitBytes, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::recordBytes, recordBytes, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::slotBytes, slotBytes, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::state, static_cast<uint32>(status.state), 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::recordsWritten, status.fillWritten, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::recordsRequested, status.fillRequested, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::errorStatus, status.errorStatus, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::streamBytesSent, status.streamBytesSent, 8);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::eraseUnitsDone, status.eraseUnitsDone, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::eraseUnitsTotal, status.eraseUnitsTotal, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::oldestPosition, status.oldestPosition, 8);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::endPosition, status.endPosition, 8);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::slotsPerSector, status.slotsPerSector, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::sectorCount, status.sectorCount, 4);
			PutLittleEndian(answer, RingStoreDownloadProtocol::InfoLayout::streamSectorCount, status.streamSectorCount, 4);
			return context.ControlSendData(std::span<const uint8>(answer.data(), RingStoreDownloadProtocol::InfoSize));
		}


		// StartFill: the device must be idle, and the count must be a fill the store can hold.
		ResultStatus StartFillRequest(uint32 recordCount) {
			System::CriticalSection(true);
			if (state != RingStoreDownloadProtocol::State::Idle) {
				System::CriticalSection(false);
				return ResultStatus::notReady;
			}

			if (recordCount == 0U || recordCount > maximumFillRecords) {
				System::CriticalSection(false);
				return ResultStatus::invalidParameter;
			}

			state = RingStoreDownloadProtocol::State::Filling;
			errorStatus = ResultStatus::ok;
			fillRequested = recordCount;
			fillWritten = 0;
			fillStarted = false;
			fillAbortRequested = false;
			System::CriticalSection(false);
			return ResultStatus::ok;
		}


		// StartSectors: the device must be idle. The sectors are found by the main loop, so the state is Preparing until CompleteSectorStream.
		ResultStatus StartSectorsRequest(uint64 fromPosition, uint32 streamId) {
			System::CriticalSection(true);
			if (state != RingStoreDownloadProtocol::State::Idle) {
				System::CriticalSection(false);
				return ResultStatus::notReady;
			}

			state = RingStoreDownloadProtocol::State::Preparing;
			errorStatus = ResultStatus::ok;
			sectorRequestPending = true;
			sectorRequestFrom = fromPosition;
			sectorRequestStreamId = streamId;
			sectorRequestNumber++;
			streamSectorCount = 0;
			System::CriticalSection(false);
			return ResultStatus::ok;
		}


		// Closes the bulk OUT endpoint for the stream. The requests are control transfers, and no consumer is set, so this function never takes
		// bulk OUT data: closing the endpoint stops it from taking any while the stream runs.
		void CloseOutForStream(UsbDeviceContext& context) {
			if (context.CloseEndpoint(DemoProducts::RingStoreDownloadBulkOutAddress) == ResultStatus::ok) {
				outClosedForStream = true;
			}
		}


		// Reopens the bulk OUT endpoint as a single-buffered bulk endpoint. It runs at the next control request after the stream. A request that
		// comes while the device is preparing or streaming (the host polls GetInfo for the stream's length) keeps the endpoint closed, so the IN
		// chain is not disturbed.
		void ReopenOutAfterStream(UsbDeviceContext& context) {
			if (!outClosedForStream) {
				return;
			}

			System::CriticalSection(true);
			bool busy = state == RingStoreDownloadProtocol::State::Preparing || state == RingStoreDownloadProtocol::State::Streaming;
			System::CriticalSection(false);
			if (busy) {
				return;
			}

			outClosedForStream = false;
			UsbDeviceAdapter::EndpointConfig config;
			config.address = DemoProducts::RingStoreDownloadBulkOutAddress;
			config.type = UsbEndpointType::Bulk;
			config.maxPacketSize = RingStoreDownloadProtocol::BulkPacketSize;
			config.doubleBuffer = false;
			static_cast<void>(context.OpenEndpoint(config));
		}


		// StartRead: the device must be idle, and the range must lie inside the region. The stream starts at the offset, and its header
		// (version 3, with the stream id the PC picked) leads the first IN transfer.
		ResultStatus StartReadRequest(uint32 offset, uint32 length, uint32 streamId) {
			System::CriticalSection(true);
			if (state != RingStoreDownloadProtocol::State::Idle) {
				System::CriticalSection(false);
				return ResultStatus::notReady;
			}

			if (length == 0U || offset > regionBytes || length > regionBytes - offset) {
				System::CriticalSection(false);
				return ResultStatus::invalidParameter;
			}

			PutLittleEndian(header, RingStoreDownloadProtocol::StreamHeaderLayout::magic, RingStoreDownloadProtocol::StreamMagic, 2);
			PutLittleEndian(header, RingStoreDownloadProtocol::StreamHeaderLayout::version, RingStoreDownloadProtocol::Version, 2);
			PutLittleEndian(header, RingStoreDownloadProtocol::StreamHeaderLayout::streamId, streamId, 4);
			PutLittleEndian(header, RingStoreDownloadProtocol::StreamHeaderLayout::offset, offset, 4);
			PutLittleEndian(header, RingStoreDownloadProtocol::StreamHeaderLayout::length, length, 4);
			streamRuns[0].flashAddress = regionStart + offset;
			streamRuns[0].bytes = length;
			streamRunCount = 1;
			streamSectorCount = 0;
			StartStreamLocked(length);
			System::CriticalSection(false);
			return ResultStatus::ok;
		}


		// Abort: a fill that has not started is dropped at once. A running fill, or its format, is asked to stop, and the main loop returns the
		// device to idle when it has stopped. A stream is dropped at once, and so is a failure, and a request being resolved.
		void AbortRequest() {
			System::CriticalSection(true);
			if (state == RingStoreDownloadProtocol::State::Filling || state == RingStoreDownloadProtocol::State::Formatting) {
				if (fillStarted) {
					fillAbortRequested = true;
				}
				else {
					state = RingStoreDownloadProtocol::State::Idle;
				}
			}
			else if (state == RingStoreDownloadProtocol::State::Streaming) {
				state = RingStoreDownloadProtocol::State::Idle;
				stagedCount = 0;
				ResetStagesLocked(consumePosition);
			}
			else if (state == RingStoreDownloadProtocol::State::Preparing) {
				state = RingStoreDownloadProtocol::State::Idle;
				sectorRequestPending = false;
			}
			else if (state == RingStoreDownloadProtocol::State::Error) {
				state = RingStoreDownloadProtocol::State::Idle;
				errorStatus = ResultStatus::ok;
			}

			System::CriticalSection(false);
		}


		// Starts a stream of length region bytes, from the runs that the caller has set and the header it has built. The caller holds the critical
		// section.
		void StartStreamLocked(uint32 length) {
			streamLength = length;
			streamTotal = RingStoreDownloadProtocol::StreamHeaderBytes + length;
			state = RingStoreDownloadProtocol::State::Streaming;
			errorStatus = ResultStatus::ok;
			streamBytesSent = 0;
			stagedCount = 0;
			ResetStagesLocked(0U);
		}


		// A failed stream read: the stream ends in Error with the status. The caller holds the critical section.
		void FailStreamLocked(ResultStatus status) {
			state = RingStoreDownloadProtocol::State::Error;
			errorStatus = status;
			stagedCount = 0;
			ResetStagesLocked(consumePosition);
		}


		// Frees both stages and starts the stream at the stream position. The caller holds the critical section.
		void ResetStagesLocked(uint32 position) {
			consumePosition = position;
			readPosition = position;
			for (uint8 index = 0; index < flashStageCount; index++) {
				stages[index].state = StageState::Free;
				stages[index].readOffset = 0;
				stages[index].validBytes = 0;
			}

			loadStage = 0;
			consumeStage = 0;
			generation++;
		}


		// The caller holds the critical section.
		void PushStaged(const StagedIn& record) {
			staged[stagedCount] = record;
			stagedCount++;
		}


		// The caller holds the critical section. Returns the oldest transfer.
		StagedIn PopStaged() {
			StagedIn oldest = staged[0];
			for (uint8 index = 1; index < stagedCount; index++) {
				staged[index - 1] = staged[index];
			}

			stagedCount--;
			return oldest;
		}


		static uint32 GetLittleEndian32(std::span<const uint8> data, size_t offset) {
			return static_cast<uint32>(data[offset]) | (static_cast<uint32>(data[offset + 1]) << 8U) | (static_cast<uint32>(data[offset + 2]) << 16U) |
				(static_cast<uint32>(data[offset + 3]) << 24U);
		}


		static uint64 GetLittleEndian64(std::span<const uint8> data, size_t offset) {
			return static_cast<uint64>(GetLittleEndian32(data, offset)) | (static_cast<uint64>(GetLittleEndian32(data, offset + 4)) << 32U);
		}


		// Writes value into target at offset, little-endian, size bytes. Its own loop, as the bench's answers write theirs (the shared form costs
		// flash in the Cortex-M4 image).
		static void PutLittleEndian(std::span<uint8> target, size_t offset, uint64 value, size_t size) {
			for (size_t index = 0; index < size; index++) {
				target[offset + index] = static_cast<uint8>(value >> (8U * index));
			}
		}
	};
}
