/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "info/media/info_media_common.h"
#include "data/data_search_controller.h"
#include "mtproto/sender.h"

class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Data {
class Thread;
} // namespace Data

namespace Info {
class AbstractController;
} // namespace Info

namespace Info::Media {

struct ScanKey {
	PeerId peerId;
	MsgId topicRootId;
	PeerId monoforumPeerId;
	PeerId migratedPeerId;
	Type type = Type::Photo;

	friend inline auto operator<=>(
		const ScanKey &,
		const ScanKey &) = default;
};

struct ScanEntry {
	UniversalMsgId universalId;
	FullMsgId fullId;
	int64 size = 0;
	crl::time duration = 0;
	TimeId date = 0;
};

class MediaScan final : public base::has_weak_ptr {
public:
	enum class State : uchar {
		Idle,
		Running,
		Done,
		Failed,
	};

	MediaScan(not_null<Main::Session*> session, ScanKey key);
	~MediaScan();

	[[nodiscard]] State state() const {
		return _state;
	}
	[[nodiscard]] int scanned() const {
		return int(_entries.size());
	}
	[[nodiscard]] int skipped() const {
		return _skipped;
	}
	[[nodiscard]] std::optional<int> total() const {
		return _total;
	}
	[[nodiscard]] const std::vector<ScanEntry> &entries() const {
		return _entries;
	}
	[[nodiscard]] rpl::producer<> updates() const {
		return _updates.events();
	}

	void start();
	void cancel();

private:
	[[nodiscard]] not_null<PeerData*> currentPeer() const;
	[[nodiscard]] MsgId currentTopicRootId() const;
	[[nodiscard]] PeerId currentMonoforumPeerId() const;
	void requestPage(MsgId offsetId);
	void applyPage(MsgId offsetId, const Api::SearchRequestResult &result);
	void addEntry(not_null<HistoryItem*> item);
	void finishPass();
	void finish(State state);
	void trackChanges();

	const not_null<Main::Session*> _session;
	const ScanKey _key;
	MTP::Sender _api;
	mtpRequestId _requestId = 0;
	State _state = State::Idle;
	std::vector<ScanEntry> _entries;
	std::optional<int> _total;
	int _skipped = 0;
	bool _migratedPass = false;
	rpl::event_stream<> _updates;
	rpl::lifetime _changesLifetime;

};

[[nodiscard]] ScanKey ScanKeyFor(not_null<AbstractController*> controller);
[[nodiscard]] ScanKey ScanKeyFor(not_null<Data::Thread*> thread);

[[nodiscard]] std::optional<ScanEntry> ScanEntryFor(
	not_null<const HistoryItem*> item);
[[nodiscard]] bool HasPhotoOrVideo(not_null<const HistoryItem*> item);

[[nodiscard]] not_null<MediaScan*> LookupScan(
	not_null<Main::Session*> session,
	const ScanKey &key);

} // namespace Info::Media
