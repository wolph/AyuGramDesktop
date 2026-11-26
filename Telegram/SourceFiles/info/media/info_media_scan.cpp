/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_scan.h"

#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/data_forum_topic.h"
#include "data/data_media_types.h"
#include "data/data_messages.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "data/data_types.h"
#include "history/history.h"
#include "history/history_item.h"
#include "info/info_controller.h"
#include "main/main_session.h"
#include "storage/storage_facade.h"
#include "storage/storage_shared_media.h"

namespace Info::Media {
namespace {

constexpr auto kTopOffsetId = MsgId(0x3FFFFFFF);

using ScanRegistry = std::map<ScanKey, std::unique_ptr<MediaScan>>;

[[nodiscard]] ScanRegistry &RegistryFor(not_null<Main::Session*> session) {
	static auto registries = std::map<not_null<Main::Session*>, ScanRegistry>();
	const auto i = registries.find(session);
	if (i != end(registries)) {
		return i->second;
	}
	session->lifetime().add([=] {
		registries.erase(session);
	});
	return registries[session];
}

} // namespace

MediaScan::MediaScan(not_null<Main::Session*> session, ScanKey key)
: _session(session)
, _key(key)
, _api(&session->mtp()) {
}

MediaScan::~MediaScan() = default;

not_null<PeerData*> MediaScan::currentPeer() const {
	return _session->data().peer(_migratedPass
		? _key.migratedPeerId
		: _key.peerId);
}

MsgId MediaScan::currentTopicRootId() const {
	return _migratedPass ? MsgId() : _key.topicRootId;
}

PeerId MediaScan::currentMonoforumPeerId() const {
	return _migratedPass ? PeerId() : _key.monoforumPeerId;
}

void MediaScan::start() {
	if (_state == State::Running) {
		return;
	}
	_changesLifetime.destroy();
	_entries.clear();
	_total = std::nullopt;
	_skipped = 0;
	_migratedPass = false;
	_state = State::Running;
	_updates.fire({});
	requestPage(kTopOffsetId);
}

void MediaScan::cancel() {
	_api.request(base::take(_requestId)).cancel();
	_changesLifetime.destroy();
	_entries.clear();
	_total = std::nullopt;
	_skipped = 0;
	_migratedPass = false;
	_state = State::Idle;
	_updates.fire({});
}

void MediaScan::requestPage(MsgId offsetId) {
	auto request = Api::PrepareSearchRequest(
		currentPeer(),
		currentTopicRootId(),
		currentMonoforumPeerId(),
		_key.type,
		QString(),
		offsetId,
		Data::LoadDirection::Before);
	if (!request) {
		finish(State::Failed);
		return;
	}
	_requestId = _api.request(
		std::move(*request)
	).done([=](const Api::SearchRequestResult &result) {
		_requestId = 0;
		applyPage(offsetId, result);
	}).fail([=] {
		_requestId = 0;
		finish(State::Failed);
	}).send();
}

void MediaScan::applyPage(
		MsgId offsetId,
		const Api::SearchRequestResult &result) {
	const auto peer = currentPeer();
	auto parsed = Api::ParseSearchResult(
		peer,
		_key.type,
		offsetId,
		Data::LoadDirection::Before,
		result);
	if (!_migratedPass && !_total) {
		_total = parsed.fullCount;
	} else if (_migratedPass && _total && offsetId == kTopOffsetId) {
		_total = *_total + parsed.fullCount;
	}
	auto received = 0;
	auto smallest = offsetId;
	// The page is counted from the raw messages, while the entries and the
	// storage slice use the parsed ids. Api::ParseSearchResult drops every
	// message without a shared media type, such as view-once media, so a
	// page can parse to fewer ids than the server sent. Paging on the parsed
	// count would end the scan early, so the next offset comes from the
	// smallest raw id instead.
	result.match([](const MTPDmessages_messagesNotModified &) {
	}, [&](const auto &data) {
		for (const auto &message : data.vmessages().v) {
			++received;
			smallest = std::min(smallest, IdFromMessage(message));
		}
	});
	_skipped += received - int(parsed.messageIds.size());
	for (const auto id : parsed.messageIds) {
		const auto item = _session->data().message(FullMsgId(peer->id, id));
		if (item) {
			addEntry(item);
		}
	}
	if (!parsed.messageIds.empty()) {
		_session->storage().add(Storage::SharedMediaAddSlice(
			peer->id,
			currentTopicRootId(),
			currentMonoforumPeerId(),
			_key.type,
			std::move(parsed.messageIds),
			parsed.noSkipRange,
			parsed.fullCount));
	}
	_updates.fire({});
	if (_state != State::Running) {
		return;
	}
	if (smallest >= offsetId) {
		finishPass();
	} else {
		requestPage(smallest);
	}
}

void MediaScan::addEntry(not_null<HistoryItem*> item) {
	if (const auto entry = ScanEntryFor(item)) {
		_entries.push_back(*entry);
	}
}

void MediaScan::finishPass() {
	if (!_migratedPass && _key.migratedPeerId) {
		_migratedPass = true;
		requestPage(kTopOffsetId);
		return;
	}
	finish(State::Done);
}

void MediaScan::finish(State state) {
	_state = state;
	if (state == State::Done) {
		trackChanges();
	}
	_updates.fire({});
}

void MediaScan::trackChanges() {
	_changesLifetime.destroy();

	_session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		const auto i = ranges::find(
			_entries,
			item->fullId(),
			&ScanEntry::fullId);
		if (i != end(_entries)) {
			_entries.erase(i);
			_updates.fire({});
		}
	}, _changesLifetime);

	_session->data().newItemAdded(
	) | rpl::filter([=](not_null<HistoryItem*> item) {
		const auto peerId = item->history()->peer->id;
		const auto mine = (peerId == _key.peerId)
			|| (peerId == _key.migratedPeerId);
		return mine
			&& item->sharedMediaTypes().test(_key.type)
			&& (!_key.topicRootId
				|| item->topicRootId() == _key.topicRootId)
			&& (!_key.monoforumPeerId
				|| item->sublistPeerId() == _key.monoforumPeerId)
			&& !ranges::contains(_entries, item->fullId(), &ScanEntry::fullId);
	}) | rpl::on_next([=](not_null<HistoryItem*> item) {
		addEntry(item);
		ranges::sort(_entries, std::greater<>(), &ScanEntry::universalId);
		_updates.fire({});
	}, _changesLifetime);
}

ScanKey ScanKeyFor(not_null<AbstractController*> controller) {
	const auto key = controller->key();
	const auto topic = key.topic();
	const auto sublist = key.sublist();
	const auto migrated = controller->migrated();
	return ScanKey{
		.peerId = key.peer()->id,
		.topicRootId = topic ? topic->rootId() : MsgId(),
		.monoforumPeerId = sublist ? sublist->sublistPeer()->id : PeerId(),
		.migratedPeerId = (migrated && !topic) ? migrated->id : PeerId(),
		.type = controller->section().mediaType(),
	};
}

ScanKey ScanKeyFor(not_null<Data::Thread*> thread) {
	const auto peer = thread->peer();
	const auto topic = thread->asTopic();
	const auto sublist = thread->asSublist();
	const auto migrated = topic ? nullptr : peer->migrateFrom();
	return ScanKey{
		.peerId = peer->id,
		.topicRootId = topic ? topic->rootId() : MsgId(),
		.monoforumPeerId = sublist ? sublist->sublistPeer()->id : PeerId(),
		.migratedPeerId = migrated ? migrated->id : PeerId(),
	};
}

std::optional<ScanEntry> ScanEntryFor(not_null<const HistoryItem*> item) {
	const auto media = item->media();
	if (!media) {
		return std::nullopt;
	}
	auto entry = ScanEntry{
		.universalId = GetUniversalId(item),
		.fullId = item->fullId(),
		.date = item->date(),
	};
	if (const auto document = media->document()) {
		entry.size = document->size;
		entry.duration = document->hasDuration() ? document->duration() : 0;
	} else if (const auto photo = media->photo()) {
		entry.size = photo->imageByteSize(Data::PhotoSize::Large);
	} else {
		return std::nullopt;
	}
	return entry;
}

bool HasPhotoOrVideo(not_null<const HistoryItem*> item) {
	const auto media = item->media();
	if (!media) {
		return false;
	} else if (media->photo()) {
		return true;
	}
	const auto document = media->document();
	return document && document->isVideoFile();
}

not_null<MediaScan*> LookupScan(
		not_null<Main::Session*> session,
		const ScanKey &key) {
	auto &scan = RegistryFor(session)[key];
	if (!scan) {
		scan = std::make_unique<MediaScan>(session, key);
	}
	return scan.get();
}

} // namespace Info::Media
