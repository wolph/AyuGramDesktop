// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/dead_chats/dead_chats_scan.h"

#include "apiwrap.h"
#include "base/flat_set.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_folder.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "main/main_session.h"

#include <algorithm>

namespace AyuFeatures::DeadChats {
namespace {

constexpr auto kBatchSize = 100;

[[nodiscard]] bool IsUnavailableError(const QString &type) {
	return (type == u"CHANNEL_PRIVATE"_q)
		|| (type == u"CHANNEL_INVALID"_q);
}

[[nodiscard]] bool IsCandidate(not_null<PeerData*> peer) {
	const auto chat = peer->asChat();
	const auto channel = peer->asChannel();
	if (const auto user = peer->asUser()) {
		return user->isInaccessible();
	} else if (!chat && !channel) {
		return false;
	}
	return !peer->isMonoforum()
		&& !(chat && chat->amCreator())
		&& !(channel && channel->amCreator());
}

void AppendList(
		not_null<Dialogs::MainList*> list,
		std::vector<not_null<PeerData*>> &result,
		base::flat_set<not_null<PeerData*>> &seen) {
	for (const auto &row : list->indexed()->all()) {
		const auto history = row->history();
		if (!history || !IsCandidate(history->peer)) {
			continue;
		}
		if (seen.emplace(history->peer).second) {
			result.push_back(history->peer);
		}
	}
}

[[nodiscard]] std::vector<std::vector<not_null<PeerData*>>> SplitIntoBatches(
		const std::vector<not_null<PeerData*>> &peers) {
	auto result = std::vector<std::vector<not_null<PeerData*>>>();
	for (const auto channels : { true, false }) {
		auto current = std::vector<not_null<PeerData*>>();
		for (const auto &peer : peers) {
			if (peer->isUser()
				|| (peer->asChannel() != nullptr) != channels) {
				continue;
			}
			current.push_back(peer);
			if (int(current.size()) == kBatchSize) {
				result.push_back(std::move(current));
				current = {};
			}
		}
		if (!current.empty()) {
			result.push_back(std::move(current));
		}
	}
	return result;
}

} // namespace

std::vector<not_null<PeerData*>> CollectCandidates(
		not_null<Main::Session*> session) {
	auto result = std::vector<not_null<PeerData*>>();
	auto seen = base::flat_set<not_null<PeerData*>>();
	auto &data = session->data();
	AppendList(data.chatsList(), result, seen);
	if (const auto folder = data.folderLoaded(Data::Folder::kId)) {
		AppendList(data.chatsList(folder), result, seen);
	}
	return result;
}

std::vector<not_null<PeerData*>> CollectCandidates(
		not_null<Dialogs::MainList*> list) {
	auto result = std::vector<not_null<PeerData*>>();
	auto seen = base::flat_set<not_null<PeerData*>>();
	AppendList(list, result, seen);
	return result;
}

Scan::Scan(
	not_null<Main::Session*> session,
	Fetch fetch,
	ListSource list)
: _session(session)
, _fetch(std::move(fetch))
, _list(std::move(list))
, _api(&session->mtp()) {
}

rpl::producer<ScanState> Scan::stateValue() const {
	return _state.value();
}

void Scan::start() {
	if (_loading || _running) {
		return;
	}
	_loading = true;
	auto &data = _session->data();
	rpl::merge(
		data.chatsListLoadedEvents() | rpl::to_empty,
		data.chatsListChanges() | rpl::to_empty
	) | rpl::on_next([=] {
		checkListsLoaded();
	}, _lifetime);
	checkListsLoaded();
}

void Scan::checkListsLoaded() {
	if (!_loading) {
		return;
	}
	auto &data = _session->data();
	auto pending = false;
	if (!data.chatsListLoaded(nullptr)) {
		pending = true;
		_session->api().requestDialogs(nullptr);
	}
	if (const auto folder = data.folderLoaded(Data::Folder::kId)) {
		if (!data.chatsListLoaded(folder)) {
			pending = true;
			_session->api().requestDialogs(folder);
		}
	}
	if (!pending) {
		_loading = false;
		startWith(_list
			? CollectCandidates(_list())
			: CollectCandidates(_session));
	}
}

void Scan::startWith(std::vector<not_null<PeerData*>> candidates) {
	if (_running) {
		return;
	}
	_loading = false;
	_running = true;
	_candidates = std::move(candidates);
	_probes.clear();
	_queue.clear();
	_state = ScanState{ .total = int(_candidates.size()) };
	for (const auto &peer : _candidates) {
		if (peer->isUser()) {
			_probes[peer] = Probe::Refreshed;
		}
	}
	for (auto &batch : SplitIntoBatches(_candidates)) {
		_queue.push_back(std::move(batch));
	}
	processNext();
}

void Scan::processNext() {
	if (_busy) {
		return;
	} else if (_queue.empty()) {
		finish();
		return;
	}
	auto batch = std::move(_queue.front());
	_queue.pop_front();
	fetchNext(std::move(batch));
}

void Scan::fetchNext(Batch batch) {
	_busy = true;
	const auto answered = std::make_shared<bool>(false);
	auto done = crl::guard(this, [=] {
		if (std::exchange(*answered, true)) {
			return;
		}
		_busy = false;
		batchDone(batch);
		processNext();
	});
	auto fail = crl::guard(this, [=](QString type) {
		if (std::exchange(*answered, true)) {
			return;
		}
		_busy = false;
		batchFailed(batch, type);
		processNext();
	});
	auto copy = batch;
	if (_fetch) {
		_fetch(std::move(copy), std::move(done), std::move(fail));
	} else {
		fetchFromServer(std::move(copy), std::move(done), std::move(fail));
	}
}

void Scan::batchDone(const Batch &batch) {
	for (const auto &peer : batch) {
		_probes[peer] = Probe::Refreshed;
	}
	publish();
}

void Scan::batchFailed(Batch batch, const QString &type) {
	const auto unavailable = IsUnavailableError(type);
	if (unavailable && batch.size() > 1) {
		const auto middle = batch.size() / 2;
		auto second = Batch(batch.begin() + middle, batch.end());
		batch.erase(batch.begin() + middle, batch.end());
		_queue.push_front(std::move(second));
		_queue.push_front(std::move(batch));
		return;
	}
	const auto probe = unavailable ? Probe::Unavailable : Probe::NotChecked;
	for (const auto &peer : batch) {
		_probes[peer] = probe;
	}
	publish();
}

void Scan::publish() {
	auto state = _state.current();
	state.checked = int(_probes.size());
	state.notChecked = 0;
	for (const auto &[peer, probe] : _probes) {
		if (probe == Probe::NotChecked) {
			++state.notChecked;
		}
	}
	_state = std::move(state);
}

void Scan::finish() {
	auto state = _state.current();
	state.checked = int(_probes.size());
	state.notChecked = 0;
	for (const auto &peer : _candidates) {
		const auto i = _probes.find(peer);
		const auto probe = (i != _probes.end())
			? i->second
			: Probe::NotChecked;
		if (probe == Probe::NotChecked) {
			++state.notChecked;
		}
		const auto facts = FactsFor(peer, probe);
		const auto reason = Classify(facts);
		if (reason != Reason::None) {
			state.dead.push_back({
				.peer = peer,
				.reason = reason,
				.text = ReasonText(reason, facts),
			});
		}
	}
	std::stable_sort(
		state.dead.begin(),
		state.dead.end(),
		[](const Entry &a, const Entry &b) {
			return a.peer->name().compare(
				b.peer->name(),
				Qt::CaseInsensitive) < 0;
		});
	state.done = true;
	_running = false;
	_state = std::move(state);
}

void Scan::fetchFromServer(
		Batch batch,
		Fn<void()> done,
		Fn<void(QString)> fail) {
	const auto session = _session;
	const auto handle = [=](const MTPmessages_Chats &result) {
		result.match([&](const auto &data) {
			session->data().processChats(data.vchats());
		});
		done();
	};
	const auto failed = [=](const MTP::Error &error) {
		fail(error.type());
	};
	if (batch.front()->asChannel()) {
		auto inputs = QVector<MTPInputChannel>();
		inputs.reserve(batch.size());
		for (const auto &peer : batch) {
			inputs.push_back(peer->asChannel()->inputChannel());
		}
		_api.request(MTPchannels_GetChannels(
			MTP_vector<MTPInputChannel>(std::move(inputs))
		)).done(handle).fail(failed).handleAllErrors().send();
	} else {
		auto ids = QVector<MTPlong>();
		ids.reserve(batch.size());
		for (const auto &peer : batch) {
			ids.push_back(peer->asChat()->inputChat());
		}
		_api.request(MTPmessages_GetChats(
			MTP_vector<MTPlong>(std::move(ids))
		)).done(handle).fail(failed).handleAllErrors().send();
	}
}

} // namespace AyuFeatures::DeadChats
