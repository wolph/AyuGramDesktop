// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/chat_noise/chat_noise_unread.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/chat_noise/chat_noise.h"
#include "ayu/features/chat_noise/chat_noise_settings.h"
#include "ayu/features/filters/filters_cache_controller.h"
#include "ayu/features/filters/filters_controller.h"
#include "ayu/features/link_health/link_health.h"
#include "core/application.h"
#include "crl/crl_on_main.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_histories.h"
#include "data/data_peer.h"
#include "data/data_replies_list.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"
#include "rpl/event_stream.h"
#include "window/notifications_manager.h"

#include <map>
#include <memory>
#include <set>
#include <unordered_map>

namespace AyuFeatures::ChatNoise {
namespace {

using Key = std::pair<not_null<History*>, MsgId>;

struct SessionState {
	explicit SessionState(not_null<Main::Session*> session)
	: session(session) {
	}

	const not_null<Main::Session*> session;
	std::map<Key, int> counts;
	std::set<Key> dirty;
	std::set<Key> queued;
	std::set<not_null<History*>> runs;
	std::set<not_null<Data::Forum*>> forums;
	bool scheduled = false;
	rpl::lifetime lifetime;
};

using States = std::unordered_map<
	Main::Session*,
	std::unique_ptr<SessionState>>;

[[nodiscard]] States &AllStates() {
	static auto result = States();
	return result;
}

[[nodiscard]] rpl::event_stream<not_null<Data::Thread*>> &ChangesStream() {
	static auto result = rpl::event_stream<not_null<Data::Thread*>>();
	return result;
}

[[nodiscard]] ReadTill &ReadTillOverride() {
	static auto result = ReadTill();
	return result;
}

[[nodiscard]] LoadedSource &SourceOverride() {
	static auto result = LoadedSource();
	return result;
}

#ifdef _DEBUG
[[nodiscard]] ReadsAllowed &ReadsAllowedOverride() {
	static auto result = ReadsAllowed();
	return result;
}
#endif // _DEBUG

[[nodiscard]] bool ReadsAllowedFor(not_null<History*> history) {
#ifdef _DEBUG
	if (const auto &override = ReadsAllowedOverride()) {
		return override(history);
	}
#endif // _DEBUG
	return AyuSettings::ghost(&history->session()).sendReadMessages();
}

[[nodiscard]] SessionState *StateIf(not_null<Main::Session*> session) {
	const auto &states = AllStates();
	const auto i = states.find(session);
	return (i != end(states)) ? i->second.get() : nullptr;
}

[[nodiscard]] Key KeyOf(not_null<Data::Thread*> thread) {
	const auto topic = thread->asTopic();
	return { thread->owningHistory(), topic ? topic->rootId() : MsgId() };
}

[[nodiscard]] Data::Thread *ThreadOf(const Key &key) {
	if (!key.second) {
		return key.first;
	}
	const auto forum = key.first->asForum();
	return forum ? forum->topicFor(key.second) : nullptr;
}

[[nodiscard]] bool Counted(not_null<Data::Thread*> thread) {
	if (thread->asTopic()) {
		return true;
	}
	const auto history = thread->asHistory();
	return history && !history->isForum() && !history->amMonoforumAdmin();
}

[[nodiscard]] bool IncomingUnread(
		not_null<HistoryItem*> item,
		not_null<Data::Thread*> thread) {
	return item->isRegular() && !item->out() && item->unread(thread);
}

[[nodiscard]] LoadedUnread CollectBlocks(not_null<History*> history) {
	const auto till = history->inboxReadTillId();
	auto entries = std::vector<LoadedEntry>();
	auto items = std::vector<not_null<HistoryItem*>>();
	const auto add = [&](not_null<HistoryItem*> item) {
		const auto regular = item->isRegular();
		entries.push_back({ .id = item->id, .regular = regular });
		items.push_back(item);
		return regular && (item->id <= till);
	};
	const auto walk = [&] {
		const auto &blocks = history->blocks;
		for (auto b = blocks.rbegin(); b != blocks.rend(); ++b) {
			const auto &messages = (*b)->messages;
			for (auto m = messages.rbegin(); m != messages.rend(); ++m) {
				if (add((*m)->data())) {
					return;
				}
			}
		}
	};
	walk();
	const auto range = WalkLoadedBottomUp(
		entries,
		till,
		history->loadedAtTop());
	auto result = LoadedUnread{ .fromPointer = range.fromPointer };
	for (const auto index : range.indices) {
		result.items.push_back(items[index]);
	}
	return result;
}

[[nodiscard]] LoadedUnread CollectTopic(not_null<Data::ForumTopic*> topic) {
	auto result = LoadedUnread();
	const auto replies = topic->replies();
	const auto till = replies->inboxReadTillId();
	const auto history = topic->owningHistory();
	for (const auto id : replies->loadedIds()) {
		if (id <= till) {
			result.fromPointer = true;
			break;
		} else if (const auto item = history->owner().message(
				history->peer,
				id)) {
			result.items.push_back(item);
		}
	}
	ranges::reverse(result.items);
	return result;
}

[[nodiscard]] LoadedUnread Collect(not_null<Data::Thread*> thread) {
	return SourceOverride()
		? SourceOverride()(thread)
		: CollectLoadedUnread(thread);
}

[[nodiscard]] int CountHidden(not_null<Data::Thread*> thread) {
	if (!Counted(thread)) {
		return 0;
	}
	auto result = 0;
	for (const auto item : Collect(thread).items) {
		if (IncomingUnread(item, thread)
			&& FiltersController::filtered(item)) {
			++result;
		}
	}
	return result;
}

[[nodiscard]] std::optional<bool> VerdictOf(not_null<HistoryItem*> item) {
	if (Enabled(item->history()->peer, Filter::DeadLinks)
		&& LinkHealth::HasPendingLinks(item)) {
		return std::nullopt;
	}
	return FiltersController::filtered(item);
}

void SendReadTill(not_null<History*> history, MsgId tillId) {
	DEBUG_LOG(("ChatNoise: reading hidden run of %1 till %2."
		).arg(history->peer->id.value
		).arg(tillId.bare));
	if (const auto &override = ReadTillOverride()) {
		override(history, tillId);
	} else {
		history->owner().histories().readInboxTillKeepNotifications(
			history,
			tillId);
	}
}

void ClearRunNotifications(
		not_null<History*> history,
		const std::vector<not_null<HistoryItem*>> &run) {
	auto &notifications = Core::App().notifications();
	for (const auto item : run) {
		history->removeNotification(item);
		notifications.clearFromItem(item);
	}
}

void ReadLeadingRun(not_null<History*> history) {
	if (!Counted(history)
		|| !FactsFor(history->peer).groupOrChannel
		|| history->unreadCount() <= 0) {
		return;
	} else if (!ReadsAllowedFor(history)) {
		return;
	}
	const auto loaded = Collect(history);
	if (!loaded.fromPointer) {
		return;
	}
	auto list = std::vector<UnreadItem>();
	auto run = std::vector<not_null<HistoryItem*>>();
	for (const auto item : loaded.items) {
		if (IncomingUnread(item, history)) {
			list.push_back({ .id = item->id, .hidden = VerdictOf(item) });
			run.push_back(item);
		}
	}
	const auto till = LeadingHiddenRunEnd(list);
	if (till <= history->inboxReadTillId()) {
		return;
	}
	SendReadTill(history, till);
	run.erase(
		ranges::remove_if(run, [&](not_null<HistoryItem*> item) {
			return item->id > till;
		}),
		end(run));
	ClearRunNotifications(history, run);
}

void QueueUnreadLinks(not_null<Data::Thread*> thread) {
	if (!Enabled(thread->owningHistory()->peer, Filter::DeadLinks)) {
		return;
	}
	for (const auto item : Collect(thread).items) {
		if (IncomingUnread(item, thread)) {
			LinkHealth::ItemUnreadIncoming(item);
		}
	}
}

void Schedule(SessionState &state);

void Refresh(SessionState &state, const Key &key) {
	const auto i = state.counts.find(key);
	if (i == end(state.counts)) {
		return;
	}
	const auto thread = ThreadOf(key);
	if (!thread) {
		state.counts.erase(i);
		return;
	}
	const auto fresh = CountHidden(thread);
	if (fresh == i->second) {
		return;
	}
	const auto apply = [&] {
		state.counts[key] = fresh;
	};
	const auto topic = thread->asTopic();
	const auto applied = topic
		? topic->applyHiddenUnreadChange(apply)
		: thread->asHistory()->applyHiddenUnreadChange(apply);
	if (!applied) {
		state.dirty.insert(key);
		Schedule(state);
		return;
	}
	ChangesStream().fire_copy(thread);
}

void Flush(not_null<Main::Session*> session) {
	const auto state = StateIf(session);
	if (!state) {
		return;
	}
	state->scheduled = false;
	for (const auto &key : base::take(state->dirty)) {
		Refresh(*state, key);
	}
	for (const auto &key : base::take(state->queued)) {
		if (const auto thread = ThreadOf(key)) {
			QueueUnreadLinks(thread);
		}
	}
	for (const auto history : base::take(state->runs)) {
		ReadLeadingRun(history);
	}
}

void Schedule(SessionState &state) {
	if (state.scheduled) {
		return;
	}
	state.scheduled = true;
	const auto session = state.session;
	crl::on_main(session.get(), [=] {
		Flush(session);
	});
}

void MarkDirty(SessionState &state, const Key &key) {
	if (state.counts.contains(key)) {
		state.dirty.insert(key);
	}
	Schedule(state);
}

[[nodiscard]] std::vector<Key> KeysOf(
		const SessionState &state,
		not_null<History*> history) {
	auto result = std::vector<Key>();
	auto i = state.counts.lower_bound(Key(history, MsgId()));
	for (; i != end(state.counts) && i->first.first == history; ++i) {
		result.push_back(i->first);
	}
	return result;
}

void VerdictChanged(SessionState &state, not_null<History*> history) {
	for (const auto &key : KeysOf(state, history)) {
		Refresh(state, key);
	}
	state.runs.insert(history);
	Schedule(state);
}

void FiltersChanged(SessionState &state) {
	auto keys = std::vector<Key>();
	keys.reserve(state.counts.size());
	for (const auto &[key, count] : state.counts) {
		keys.push_back(key);
	}
	for (const auto &key : keys) {
		Refresh(state, key);
		if (!key.second) {
			state.runs.insert(key.first);
		}
	}
	Schedule(state);
}

void ItemTouched(
		SessionState &state,
		not_null<const HistoryItem*> item,
		bool added) {
	const auto history = item->history();
	MarkDirty(state, Key(history, MsgId()));
	if (history->isForum()) {
		MarkDirty(state, Key(history, item->topicRootId()));
	}
	if (added && !item->out()) {
		state.runs.insert(history);
	}
}

void SubscribeSession(SessionState &state) {
	const auto raw = &state;
	const auto data = &state.session->data();
	data->newItemAdded(
	) | rpl::on_next([=](not_null<HistoryItem*> item) {
		ItemTouched(*raw, item, true);
	}, state.lifetime);
	data->itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		ItemTouched(*raw, item, false);
	}, state.lifetime);
	data->historyUnloaded(
	) | rpl::on_next([=](not_null<const History*> history) {
		MarkDirty(*raw, Key(const_cast<History*>(history.get()), MsgId()));
	}, state.lifetime);
	verdictChanges(
	) | rpl::filter([=](not_null<History*> history) {
		return (&history->session() == raw->session);
	}) | rpl::on_next([=](not_null<History*> history) {
		VerdictChanged(*raw, history);
	}, state.lifetime);
	FiltersCacheController::updates(
	) | rpl::on_next([=] {
		FiltersChanged(*raw);
	}, state.lifetime);
}

[[nodiscard]] SessionState &StateFor(not_null<Main::Session*> session) {
	if (const auto state = StateIf(session)) {
		return *state;
	}
	auto &states = AllStates();
	const auto i = states.emplace(
		session.get(),
		std::make_unique<SessionState>(session)).first;
	SubscribeSession(*i->second);
	session->lifetime().add([=] {
		AllStates().erase(session.get());
	});
	return *i->second;
}

void ForgetForum(SessionState &state, not_null<Data::Forum*> forum) {
	const auto history = forum->history();
	for (const auto &key : KeysOf(state, history)) {
		if (key.second) {
			state.counts.erase(key);
			state.dirty.erase(key);
		}
	}
	state.forums.erase(forum);
}

void WatchForum(SessionState &state, not_null<Data::Forum*> forum) {
	if (!state.forums.emplace(forum).second) {
		return;
	}
	const auto raw = &state;
	forum->topicDestroyed(
	) | rpl::on_next([=](not_null<Data::ForumTopic*> topic) {
		const auto key = Key(topic->owningHistory(), topic->rootId());
		raw->counts.erase(key);
		raw->dirty.erase(key);
	}, state.lifetime);
	forum->destroyed(
	) | rpl::on_next([=] {
		ForgetForum(*raw, forum);
	}, state.lifetime);
}

} // namespace

MsgId LeadingHiddenRunEnd(const std::vector<UnreadItem> &unreadAscending) {
	auto result = MsgId();
	for (const auto &item : unreadAscending) {
		if (!item.hidden || !*item.hidden) {
			break;
		}
		result = item.id;
	}
	return result;
}

LoadedRange WalkLoadedBottomUp(
		const std::vector<LoadedEntry> &bottomUp,
		MsgId till,
		bool loadedAtTop) {
	auto result = LoadedRange{ .fromPointer = loadedAtTop };
	for (auto i = 0; i != int(bottomUp.size()); ++i) {
		const auto &entry = bottomUp[i];
		if (!entry.regular) {
			continue;
		} else if (entry.id <= till) {
			result.fromPointer = true;
			break;
		}
		result.indices.push_back(i);
	}
	ranges::reverse(result.indices);
	return result;
}

int HiddenUnreadCount(not_null<Data::Thread*> thread) {
	if (!Counted(thread)) {
		return 0;
	}
	auto &state = StateFor(&thread->session());
	const auto key = KeyOf(thread);
	if (const auto i = state.counts.find(key); i != end(state.counts)) {
		return i->second;
	}
	const auto count = CountHidden(thread);
	state.counts.emplace(key, count);
	if (const auto topic = thread->asTopic()) {
		WatchForum(state, topic->forum());
	}
	state.queued.insert(key);
	Schedule(state);
	return count;
}

LoadedUnread CollectLoadedUnread(not_null<Data::Thread*> thread) {
	if (const auto topic = thread->asTopic()) {
		return CollectTopic(topic);
	}
	const auto history = thread->asHistory();
	if (!history) {
		return {};
	}
	return CollectBlocks(history);
}

void ThreadUnreadChanged(not_null<History*> history, MsgId topicRootId) {
	const auto state = StateIf(&history->session());
	if (!state) {
		return;
	}
	MarkDirty(*state, Key(history, topicRootId));
	if (!topicRootId) {
		state->runs.insert(history);
	}
}

void DeadLinksTurnedOn(not_null<PeerData*> peer) {
	const auto state = StateIf(&peer->session());
	const auto history = peer->owner().historyLoaded(peer);
	if (!state || !history) {
		return;
	}
	for (const auto &key : KeysOf(*state, history)) {
		state->queued.insert(key);
	}
	Schedule(*state);
}

rpl::producer<not_null<Data::Thread*>> hiddenUnreadChanges() {
	return ChangesStream().events();
}

void SetReadTillForTest(ReadTill readTill) {
	ReadTillOverride() = std::move(readTill);
}

void SetLoadedSourceForTest(LoadedSource source) {
	SourceOverride() = std::move(source);
}

#ifdef _DEBUG
void SetReadsAllowedForTest(ReadsAllowed allowed) {
	ReadsAllowedOverride() = std::move(allowed);
}
#endif // _DEBUG

} // namespace AyuFeatures::ChatNoise
