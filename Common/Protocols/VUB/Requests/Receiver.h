#pragma once
#include <Protocols/VUB/Meta.h>
#include <Protocols/VUB/Requests/Commands.h>
#include <Protocols/VUB/Requests/Concurrent.h>
#include <Protocols/VUB/Requests/Receive.h>
#include <Protocols/VUB/Requests/Ticket.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


namespace VUB {


// The receiver of the transfers of a requester or a responder: one entry per transfer the layer runs, each bound to the request whose start it
// takes. A download is received by a requester, and its start is a START packet. An upload is received by a responder, and its start is the
// tail of the request. The host is a view of the layer that holds the entries: it supplies the request of a slot, the deadline arm, the sends,
// and the start of a request. The receiver keeps no pointer to its host, so it has no storage beyond its entries.
template<typename Commands, typename Plan, TransferDirection direction>
class TransferReceiver {
public:
	using Entry = ReceiveTransfer<Plan::transferWindow, Plan::transferCrc, typename Plan::TransferCrcType>;


	// The entry that is free, or nullptr when every entry is claimed. Called in a section.
	Entry* Free() {
		for (Entry& entry : entries) {
			if (!entry.claimed) {
				return &entry;
			}
		}

		return nullptr;
	}


	// The claimed entry of the request in the slot with the index, or nullptr. Called in a section.
	Entry* For(std::size_t slotIndex) {
		for (Entry& entry : entries) {
			if (entry.claimed && entry.slot != Entry::noSlot && entry.slot == slotIndex) {
				return &entry;
			}
		}

		return nullptr;
	}


	// True while the request in the slot waits for parts of a transfer that runs: its START came, no end was given to its sink, and not every
	// part is held. Its deadline is then the loss rule's, not the request's; once every part is held, the request's deadline ends it again,
	// so a FINAL that never comes does not hold the slot.
	bool Waiting(std::size_t slotIndex) const {
		for (const Entry& entry : entries) {
			// A part that came since the last Process has not re-armed the deadline yet: Expire runs before the transfer's work, so the guard stays
			// up until that work has set the deadline from the arrival.
			if (entry.claimed && entry.slot == slotIndex && entry.started && !entry.finished && (entry.base != entry.parts || entry.arrived)) {
				return true;
			}
		}

		return false;
	}


	// Pauses or resumes the transfer of the request in the slot. False when the request has no transfer that runs: no entry, or one that has
	// finished. Called in a section.
	bool SetPaused(std::size_t slotIndex, bool paused) {
		Entry* entry = For(slotIndex);
		if (entry == nullptr || entry->finished) {
			return false;
		}

		if (paused) {
			entry->Pause();
		} else {
			entry->Resume();
		}

		return true;
	}


	// Gives the sink the result of its transfer, once. A transfer that ended in another way than its data is complete reports that way.
	static void Finish(Entry& entry, ResultStatus result) {
		if (entry.finished) {
			return;
		}

		entry.finished = true;
		entry.sink->Finish(result, entry.size, entry.FinalCrc());
	}


	// Records the CRC-32 that came with the FINAL of a download or the END of an upload, and checks it. A START CRC must equal it, and so must the CRC
	// read back. A packet without a CRC is a mismatch when the transfer expects one. Returns invalidData for a mismatch, and ok otherwise. Called in
	// a section.
	ResultStatus CheckEndCrc(std::size_t slotIndex, bool present, uint32 value) {
		if constexpr (Plan::transferCrc) {
			Entry* entry = For(slotIndex);
			if (entry == nullptr) {
				return ResultStatus::ok;
			}

			if (!present) {
				return entry->crc.startKnown || entry->crc.readBack ? ResultStatus::invalidData : ResultStatus::ok;
			}

			entry->crc.endKnown = true;
			entry->crc.endValue = value;
			if (entry->crc.startKnown && entry->crc.startValue != value) {
				return ResultStatus::invalidData;
			}

			if (entry->crc.readBack && entry->crc.running.Get() != value) {
				return ResultStatus::invalidData;
			}

			return ResultStatus::ok;
		} else {
			(void)slotIndex;
			(void)present;
			(void)value;
			return ResultStatus::ok;
		}
	}


	// Ends the transfer of the request in the slot, when the request closes: its sink gets the result, unless it has one already, and the entry
	// is freed. A final of ok with parts still missing is invalidData. Called in a section.
	void Close(std::size_t slotIndex, ResultStatus result) {
		Entry* entry = For(slotIndex);
		if (entry == nullptr) {
			return;
		}

		ResultStatus ended = result;
		if (ended == ResultStatus::ok && entry->base != entry->parts) {
			ended = ResultStatus::invalidData;
		}

		Finish(*entry, ended);
		entry->Release();
	}


	// The first refusal of a START, or ok: a size over the largest transfer, a width that the largest transfer does not need or that the
	// part number cannot hold, and a part that does not fit the receive buffer (the layer's largest packet).
	static ResultStatus StartRefusal(const RequestWire::StartFields& start) {
		if (start.size > Plan::maxTransferBytes) {
			return ResultStatus::invalidParameter;
		}

		const uint32 parts = PartCountOf(start.size, start.partBytes);
		const uint32 largestParts = PartCountOf(Plan::maxTransferBytes, start.partBytes);
		if (start.width > RequestWire::PartWidthFor(largestParts - 1)) {
			return ResultStatus::invalidParameter;
		}

		if (parts > 0 && parts - 1 > RequestWire::MaxPartIndex(start.width)) {
			return ResultStatus::invalidParameter;
		}

		if (static_cast<std::size_t>(start.partBytes) + RequestWire::PartHeader + start.width > Plan::largestPacket) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// The number of parts of a size: the last one may be shorter. partBytes is not 0 where this is called, since the decoders refuse a START
	// with a part size of 0. The division is in 32 bits, which a 64-bit division would link as a runtime call.
	static uint32 PartCountOf(uint32 size, uint32 partBytes) {
		return size / partBytes + (size % partBytes != 0 ? 1U : 0U);
	}


	// The download of a request with a sink: a free entry takes the sink, and the request is sent as the host's StartAt sends it. The entry is
	// claimed before the send, so a request is not sent when no entry is free; busy then. The START of the request comes later, into TakeStart.
	template<auto Id, auto OnFinal, auto OnInterim, typename Host>
	Result<RequestId> Start(Host& host, const typename CommandOf<Commands, Id>::BodyType& body, ISink& sink, const typename Host::Outbox& outbox, const ResumeAt* resume) {
		Entry* entry = nullptr;
		{
			RequestSection<Plan::concurrent> section;
			entry = Free();
			if (entry != nullptr) {
				entry->Claim(sink);
				if (resume != nullptr) {
					entry->ExpectStart(resume->size, resume->dataTag);
					entry->ResumeFrom(resume->base);
				}
			}
		}

		if (entry == nullptr) {
			return ResultStatus::busy;
		}

		// The entry is bound to the request's slot inside StartAt, before the REQUEST goes out.
		Result<RequestId> sent = host.template StartAt<Id, OnFinal, OnInterim>(NoPeer{}, body, outbox, entry);
		if (sent.IsErr()) {
			RequestSection<Plan::concurrent> section;
			entry->Release();
		}

		return sent;
	}


	// Takes the START of a download, from the peer of the request it opens. A START that the receiver cannot take ends the transfer at once,
	// with invalidParameter, and a CANCEL of the request goes out from the next Process. A START that opens no download of this layer is dropped.
	template<typename Host>
	ResultStatus TakeStart(Host& host, typename Host::PeerArg peer, std::span<const uint8> packet) requires (direction == TransferDirection::download) {
		RequestWire::StartFields start{};
		if (!RequestWire::DecodeStart(packet, start)) {
			return ResultStatus::invalidData;
		}

		RequestSection<Plan::concurrent> section;
		Entry* entry = EntryOfRequest(host, peer, start.number, start.tag);
		if (entry == nullptr) {
			return ResultStatus::ok;
		}

		// A resumed download whose START has another size or data tag: the sink gets invalidData with no size, and the CANCEL goes out, then the
		// request ends with the data-changed error. No ASK goes out for the transfer.
		if (entry->expectStart && (start.size != entry->expectedSize || start.dataTag != entry->expectedTag)) {
			entry->cancelPending = true;
			entry->dataChangedPending = true;
			Finish(*entry, ResultStatus::invalidData);
			return ResultStatus::ok;
		}

		ResultStatus refusal = Accept(*entry, start);
		if (refusal != ResultStatus::ok) {
			entry->cancelPending = true;
			Finish(*entry, refusal);
		}

		return ResultStatus::ok;
	}


	// Takes the start of an upload: the tail that the host cut from the packet of the request after its body, with the request's number and tag.
	// A tail that does not decode is invalidData. A tail the receiver cannot take ends the transfer with the refusal, which the sink gets too and
	// which is returned, so the host can send the request's error final. A tail of a request that opens no upload of this layer is dropped.
	template<typename Host>
	ResultStatus TakeTail(Host& host, typename Host::PeerArg peer, uint16 number, uint8 tag, std::span<const uint8> tail) requires (direction == TransferDirection::upload) {
		RequestWire::StartFields start{};
		if (!RequestWire::DecodeUploadTail(tail, start)) {
			return ResultStatus::invalidData;
		}

		RequestSection<Plan::concurrent> section;
		Entry* entry = EntryOfRequest(host, peer, number, tag);
		if (entry == nullptr) {
			return ResultStatus::ok;
		}

		ResultStatus refusal = Accept(*entry, start);
		if (refusal != ResultStatus::ok) {
			Finish(*entry, refusal);
		}

		return refusal;
	}


	// Takes a PART of a transfer: a PART of a download, or an UPLOAD PART of an upload, whose kind the direction gives. A part is written to the
	// sink at its offset when it is in the window and not held; a busy sink drops it unmarked and pauses the next ask; any other error ends the
	// transfer with a CANCEL. A part of a closed request, or a duplicate, is dropped. An upload ignores a packet of another kind.
	template<typename Host>
	ResultStatus TakePart(Host& host, typename Host::PeerArg peer, std::span<const uint8> packet) {
		if constexpr (direction == TransferDirection::upload) {
			if (packet.empty() || packet[0] != PartKindOf(direction)) {
				return ResultStatus::ok;
			}
		}

		if (packet.size() < RequestWire::PartHeader) {
			return ResultStatus::invalidData;
		}

		RequestSection<Plan::concurrent> section;
		typename Host::Slot* slot = host.FindOpen(peer, GetLe16(packet.data() + 1), packet[3]);
		if (slot == nullptr) {
			return ResultStatus::ok;
		}

		Entry* entry = For(host.SlotIndexOf(*slot));
		if (entry == nullptr || !entry->started || entry->finished) {
			return ResultStatus::ok;
		}

		RequestWire::PartFields part{};
		std::span<const uint8> bytes;
		if (!RequestWire::DecodePartOfKind(PartKindOf(direction), packet, entry->width, part, bytes)) {
			return ResultStatus::invalidData;
		}

		if (part.index >= entry->parts || !entry->InWindow(part.index) || entry->Held(part.index)) {
			return ResultStatus::ok;
		}

		if (bytes.size() != entry->PartLength(part.index)) {
			return ResultStatus::invalidData;
		}

		if constexpr (!Plan::reorders) {
			entry->LoseBelow(part.index);
		}

		const uint64 offset = static_cast<uint64>(part.index) * entry->partBytes;
		const ResultStatus status = entry->sink->Write(static_cast<uint32>(offset), bytes);
		if (status == ResultStatus::busy) {
			// The sender is alive, so the part counts for StallAsks as progress, even though the sink dropped it.
			if (entry->Asked(part.index)) {
				entry->progress = true;
			}

			entry->paused = true;
			return ResultStatus::ok;
		}

		if (status != ResultStatus::ok) {
			entry->cancelPending = true;
			Finish(*entry, status);
			return ResultStatus::ok;
		}

		if constexpr (Plan::transferCrc) {
			// A part at the cursor is added from its packet; a part above a hole, or below a resumed base, is read back when the cursor reaches it.
			if (entry->crc.readBack && part.index == entry->crc.cursor) {
				entry->crc.running.Add(bytes);
				entry->crc.cursor++;
			}
		}

		entry->Hold(part.index);
		entry->progress = true;
		entry->arrived = true;
		entry->Advance();
		return ResultStatus::ok;
	}


	// The receiver's work of each transfer, from Process: its deadline, the CANCEL that waits, the ASK with the done flag, and the ASK of the
	// parts that the window asks for. A send the stack refuses is kept for the next Process.
	template<typename Host>
	void Serve(Host& host, uint32 nowUs, const typename Host::Outbox& outbox) {
		for (Entry& entry : entries) {
			if constexpr (Plan::transferCrc) {
				ReadBackOf(entry);
			}

			ServeOne(host, entry, nowUs, outbox);
		}
	}


private:
	// The command kind this direction receives: a download's command carries a download, and an upload's carries an upload.
	static constexpr CommandTransfer transferKind = direction == TransferDirection::download ? CommandTransfer::download : CommandTransfer::upload;

	std::array<Entry, Plan::transferCount> entries{};


	// Begins the transfer of an entry from the fields of its start: the START of a download, or the tail of an upload. The first refusal of the
	// fields is returned, and the entry is left as it was. ok begins the transfer, whose first ask goes out at the next Process.
	static ResultStatus Accept(Entry& entry, const RequestWire::StartFields& start) {
		ResultStatus refusal = StartRefusal(start);
		if (refusal != ResultStatus::ok) {
			return refusal;
		}

		entry.Begin(start.size, start.partBytes, start.width, start.dataTag);
		if constexpr (Plan::transferCrc) {
			entry.BeginCrc(start.hasCrc, start.crc);
		}

		return ResultStatus::ok;
	}


	// The entry of the request with the number and tag from the peer, when that entry can take the start of the transfer: the request is open,
	// its entry is claimed and has not started or finished, and its command carries a transfer of this direction. Called in a section.
	template<typename Host>
	Entry* EntryOfRequest(Host& host, typename Host::PeerArg peer, uint16 number, uint8 tag) {
		typename Host::Slot* slot = host.FindOpen(peer, number, tag);
		if (slot == nullptr) {
			return nullptr;
		}

		Entry* entry = For(host.SlotIndexOf(*slot));
		if (entry == nullptr || entry->started || entry->finished || Commands::commandTable[slot->command].transfer != transferKind) {
			return nullptr;
		}

		return entry;
	}


	// The read-back of the CRC of one transfer, from Serve: the parts that the packets did not add are read back from the sink. A sink error ends
	// the transfer, as a sink error does in TakePart. Called before the transfer's work, in a section.
	void ReadBackOf(Entry& entry) {
		if constexpr (Plan::transferCrc) {
			RequestSection<Plan::concurrent> section;
			if (!entry.claimed || !entry.started || entry.finished || !entry.crc.readBack || entry.crc.cursor >= entry.base) {
				return;
			}

			const ResultStatus status = entry.ReadBackCrc();
			if (status != ResultStatus::ok && status != ResultStatus::busy) {
				entry.cancelPending = true;
				Finish(entry, status);
			}
		} else {
			(void)entry;
		}
	}


	// The receiver's work of one transfer, in Process: the state is read and written in sections, and the packet is sent outside them.
	template<typename Host>
	void ServeOne(Host& host, Entry& entry, uint32 nowUs, const typename Host::Outbox& outbox) {
		constexpr std::size_t askBytes = RequestWire::AskHeader + Plan::askCount * (static_cast<std::size_t>(RequestWire::MaxPartWidth) + 2);
		std::array<uint8, askBytes> packet{};
		std::array<RequestWire::PartRange, Plan::askCount> ranges{};
		std::array<uint8, RequestWire::CancelSize> cancel{};
		std::size_t count = 0;
		std::size_t length = 0;
		bool done = false;
		bool sendCancel = false;
		// The request the ASK is sent for: its slot, number and tag. The outcome is recorded only for that request, after the send.
		uint8 askSlot = 0;
		uint16 askNumber = 0;
		uint8 askTag = 0;
		typename Host::PeerArg peer{};
		{
			RequestSection<Plan::concurrent> section;
			if (!entry.claimed || !host.IsOpen(entry.slot)) {
				return;
			}

			typename Host::Slot& slot = host.SlotAt(entry.slot);
			peer = slot.Peer();
			askSlot = entry.slot;
			askNumber = slot.number;
			askTag = slot.tag;
			if (entry.cancelPending) {
				if constexpr (direction == TransferDirection::upload) {
					// The sink of an upload failed: its ticket ends with invalidData, and the requester learns the error from the final. No CANCEL goes out.
					entry.cancelPending = false;
					host.Settle(static_cast<std::size_t>(entry.slot), ResultStatus::invalidData);
					return;
				} else {
					sendCancel = true;
					cancel[0] = RequestWire::KindCancel;
					PutLe16(cancel.data() + 1, slot.number);
					cancel[3] = slot.tag;
				}
			} else if (entry.started && !entry.finished) {
				// While parts are missing, the deadline is the loss timeout: one reply timeout of the command, on both hosts. Once every part is held,
				// it guards the END (on an upload responder) or the FINAL (on a download requester), and the host gives that timeout.
				const uint32 timeoutUs = entry.base == entry.parts ? host.DoneTimeoutUsOf(slot.command) : host.LossTimeoutUsOf(slot.command);
				if (entry.rearm || entry.arrived) {
					entry.rearm = false;
					entry.arrived = false;
					slot.deadlineUs = nowUs + timeoutUs;
				}

				if (entry.progress) {
					entry.progress = false;
					entry.stalled = 0;
				}

				const bool pausedNow = entry.paused;
				entry.paused = false;
				if (Ticks::Reached(nowUs, slot.deadlineUs)) {
					entry.LoseAll();
					slot.deadlineUs = nowUs + timeoutUs;
				}

				// A paused transfer asks for nothing, the ASK with the done flag included.
				if (!entry.pauseRequested) {
					if (entry.base == entry.parts) {
						// Every part is held, so the sink commits them once, before the done flag reports the transfer complete: a busy commit
						// asks again at the next Process, and any other error ends the transfer as a Write error does.
						if (!entry.committed && entry.CrcComplete()) {
							const ResultStatus commit = entry.sink->Commit();
							if (commit == ResultStatus::ok) {
								entry.committed = true;
							} else if (commit != ResultStatus::busy) {
								entry.cancelPending = true;
								Finish(entry, commit);
							}
						}

						done = entry.committed && !entry.doneSent;
					} else if (!pausedNow && entry.Outstanding() < Plan::transferWindow / 2) {
						count = entry.Candidates(ranges);
					}
				}

				if (done || count > 0) {
					RequestWire::AskFields ask{};
					ask.number = slot.number;
					ask.tag = slot.tag;
					ask.flags = static_cast<uint8>(done ? RequestWire::AskDoneFlag : 0);
					if (entry.resumeAskPending) {
						ask.flags = static_cast<uint8>(ask.flags | RequestWire::AskResumeFlag);
					}

					ask.dataTag = entry.dataTag;
					length = RequestWire::EncodeAskOfKind(AskKindOf(direction), ask, std::span<const RequestWire::PartRange>(ranges.data(), count), entry.width, packet);
				}
			}
		}

		ResultStatus status = ResultStatus::ok;
		if (sendCancel) {
			status = host.Transmit(peer, std::span<const uint8>(cancel.data(), cancel.size()), 0, outbox);
		} else if (length > 0) {
			status = host.Transmit(peer, std::span<const uint8>(packet.data(), length), 0, outbox);
		} else {
			return;
		}

		if (status != ResultStatus::ok) {
			return;
		}

		RequestSection<Plan::concurrent> section;
		if (sendCancel) {
			entry.cancelPending = false;
			// The CANCEL of a resume that did not match is out: its request now ends with the data-changed error, as its final.
			if constexpr (direction == TransferDirection::download) {
				if (entry.dataChangedPending && entry.claimed && entry.slot == askSlot) {
					entry.dataChangedPending = false;
					host.SettleDataChanged(static_cast<std::size_t>(askSlot));
				}
			}
		} else if (entry.claimed && entry.slot == askSlot && !entry.finished && host.IsOpen(askSlot) && host.SlotAt(askSlot).number == askNumber && host.SlotAt(askSlot).tag == askTag) {
			// The request the ASK was sent for is still the one of this entry: the entry may have closed during the send, and its slot been taken
			// by another request. Only then is the ASK recorded, and its stall counted.
			if (done) {
				entry.doneSent = true;
			} else {
				for (std::size_t index = 0; index < count; index++) {
					for (uint32 part = ranges[index].first; part < ranges[index].first + ranges[index].length; part++) {
						entry.SetAsked(part, true);
					}
				}
			}

			// The resume flag went out with this ASK, so the next one does not carry it.
			entry.resumeAskPending = false;

			// StallAsks: the ASKs in a row with no new part. The k-th ends the transfer with timeout, and its request is settled with it.
			entry.stalled++;
			if (entry.stalled >= Plan::stallAsks) {
				host.Settle(askSlot, ResultStatus::timeout);
			}
		}
	}
};


}
