// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/link_health/link_health.h"

#include "ayu/features/chat_noise/chat_noise.h"
#include "ayu/features/chat_noise/chat_noise_settings.h"
#include "ayu/features/link_health/link_health_checker.h"
#include "core/local_url_handlers.h"
#include "crl/crl_on_main.h"
#include "data/data_groups.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "ui/chat/chat_style.h"

#include <rpl/event_stream.h>

#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace AyuFeatures::LinkHealth {
namespace {

constexpr auto kPendingClickTimeout = crl::time(5 * 60 * 1000);
constexpr auto kPendingClickLimit = 64;

struct PendingClick {
	Kind kind = Kind::Other;
	QString identity;
	uint64 click = 0;
	crl::time at = 0;
};

struct ItemLinks {
	not_null<HistoryItem*> item;
	std::vector<Link> links;
	bool onlyDead = false;
	bool hasShare = false;
};

struct PendingEdit {
	not_null<HistoryItem*> item;
	bool wasOnlyDead = false;
	bool wasShare = false;
};

enum class LinksVerdict : uchar {
	None,
	Dead,
	Pending,
	Visible,
};

using ItemSet = std::unordered_set<const HistoryItem*>;

struct SessionState {
	explicit SessionState(not_null<Main::Session*> session)
	: session(session) {
	}

	const not_null<Main::Session*> session;
	std::unordered_map<const HistoryItem*, ItemLinks> items;
	std::unordered_map<QString, ItemSet> byIdentity;
	std::unordered_map<uint64, ItemSet> byClick;
	std::map<FullMsgId, int> onScreen;
	std::map<FullMsgId, MsgId> unread;
	std::unordered_set<QString> pendingIdentities;
	std::unordered_set<uint64> pendingClicks;
	std::unordered_map<const HistoryItem*, PendingEdit> pendingEdits;
	bool flushScheduled = false;
	rpl::lifetime lifetime;
};

using States = std::unordered_map<
	Main::Session*,
	std::unique_ptr<SessionState>>;

[[nodiscard]] States &AllStates() {
	static auto result = States();
	return result;
}

[[nodiscard]] rpl::event_stream<FullMsgId> &ItemStream() {
	static auto result = rpl::event_stream<FullMsgId>();
	return result;
}

[[nodiscard]] std::deque<PendingClick> &PendingClicks() {
	static auto result = std::deque<PendingClick>();
	return result;
}

void ExpirePendingClicks(crl::time now) {
	auto &list = PendingClicks();
	while (!list.empty()
		&& (list.front().at + kPendingClickTimeout <= now)) {
		list.pop_front();
	}
}

[[nodiscard]] bool OpensThroughResolver(const QString &url) {
	const auto local = Core::TryConvertUrlToLocal(url);
	return local.startsWith(u"tg://join?"_q, Qt::CaseInsensitive)
		|| local.startsWith(u"tg://resolve?"_q, Qt::CaseInsensitive);
}

void AddPendingClick(const Link &link) {
	const auto now = crl::now();
	ExpirePendingClicks(now);
	auto &list = PendingClicks();
	const auto click = ClickHash(link.clickIdentity);
	std::erase_if(list, [&](const PendingClick &entry) {
		return (entry.kind == link.kind)
			&& (entry.identity == link.identity)
			&& (entry.click == click);
	});
	list.push_back({
		.kind = link.kind,
		.identity = link.identity,
		.click = click,
		.at = now,
	});
	while (int(list.size()) > kPendingClickLimit) {
		list.pop_front();
	}
}

void SettlePendingClicks(Kind kind, const QString &identity, bool opened) {
	ExpirePendingClicks(crl::now());
	auto clicks = std::vector<uint64>();
	std::erase_if(PendingClicks(), [&](const PendingClick &entry) {
		if (entry.kind != kind || entry.identity != identity) {
			return false;
		}
		clicks.push_back(entry.click);
		return true;
	});
	if (!opened) {
		return;
	}
	for (const auto click : clicks) {
		Store::Instance().markClicked(click);
	}
}

[[nodiscard]] SessionState *StateIf(not_null<Main::Session*> session) {
	const auto &states = AllStates();
	const auto i = states.find(session);
	return (i != end(states)) ? i->second.get() : nullptr;
}

[[nodiscard]] bool Checkable(const Link &link) {
	return ((link.kind == Kind::Invite) || (link.kind == Kind::Name))
		&& !link.identity.isEmpty();
}

void Index(SessionState &state, const ItemLinks &entry) {
	const auto key = entry.item.get();
	for (const auto &link : entry.links) {
		if (Checkable(link)) {
			state.byIdentity[link.identity].insert(key);
		}
		state.byClick[ClickHash(link.clickIdentity)].insert(key);
	}
}

template <typename Map, typename Key>
void EraseFromIndex(Map &map, const Key &key, const HistoryItem *item) {
	const auto i = map.find(key);
	if (i == end(map)) {
		return;
	}
	i->second.erase(item);
	if (i->second.empty()) {
		map.erase(i);
	}
}

void Unindex(SessionState &state, const ItemLinks &entry) {
	const auto key = entry.item.get();
	for (const auto &link : entry.links) {
		EraseFromIndex(state.byIdentity, link.identity, key);
		EraseFromIndex(state.byClick, ClickHash(link.clickIdentity), key);
	}
}

[[nodiscard]] bool ContainsShare(const std::vector<Link> &links) {
	return ranges::any_of(links, [](const Link &link) {
		return link.kind == Kind::Share;
	});
}

[[nodiscard]] const ItemLinks &Ensure(
		SessionState &state,
		not_null<HistoryItem*> item) {
	auto i = state.items.find(item);
	if (i == end(state.items)) {
		auto links = ExtractLinks(item);
		const auto onlyDead = OnlyDeadLinks(links);
		const auto hasShare = ContainsShare(links);
		i = state.items.emplace(item.get(), ItemLinks{
			.item = item,
			.links = std::move(links),
			.onlyDead = onlyDead,
			.hasShare = hasShare,
		}).first;
		Index(state, i->second);
	}
	return i->second;
}

void ReleaseLane(
		SessionState &state,
		FullMsgId id,
		Lane lane) {
	if (const auto checker = CheckerIf(state.session)) {
		checker->release(id, lane);
	}
}

void Forget(SessionState &state, not_null<const HistoryItem*> item) {
	state.pendingEdits.erase(item);
	const auto i = state.items.find(item);
	if (i != end(state.items)) {
		Unindex(state, i->second);
		state.items.erase(i);
	}
	const auto id = item->fullId();
	if (state.unread.erase(id)) {
		ReleaseLane(state, id, Lane::Unread);
	}
	if (state.onScreen.erase(id)) {
		ReleaseLane(state, id, Lane::Screen);
	}
}

void Flush(not_null<Main::Session*> session);

void ScheduleFlush(SessionState &state) {
	if (state.flushScheduled) {
		return;
	}
	state.flushScheduled = true;
	const auto session = state.session;
	crl::on_main(session.get(), [=] {
		Flush(session);
	});
}

void Subscribe(SessionState &state) {
	const auto raw = &state;
	state.session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		Forget(*raw, item);
	}, state.lifetime);
	Store::Instance().statusChanges(
	) | rpl::on_next([=](const QString &identity) {
		if (raw->byIdentity.contains(identity)) {
			raw->pendingIdentities.insert(identity);
			ScheduleFlush(*raw);
		}
	}, state.lifetime);
	Store::Instance().clickChanges(
	) | rpl::on_next([=](uint64 hash) {
		if (raw->byClick.contains(hash)) {
			raw->pendingClicks.insert(hash);
			ScheduleFlush(*raw);
		}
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
	Subscribe(*i->second);
	session->lifetime().add([=] {
		AllStates().erase(session.get());
	});
	return *i->second;
}

[[nodiscard]] ItemSet TakeTouched(SessionState &state) {
	auto result = ItemSet();
	const auto add = [&](const auto &map, const auto &key) {
		const auto i = map.find(key);
		if (i != end(map)) {
			result.insert(i->second.begin(), i->second.end());
		}
	};
	for (const auto &identity : base::take(state.pendingIdentities)) {
		add(state.byIdentity, identity);
	}
	for (const auto hash : base::take(state.pendingClicks)) {
		add(state.byClick, hash);
	}
	return result;
}

[[nodiscard]] bool Recompute(SessionState &state, const HistoryItem *key) {
	const auto i = state.items.find(key);
	if (i == end(state.items)) {
		return false;
	}
	const auto onlyDead = OnlyDeadLinks(i->second.links);
	const auto changed = (onlyDead != i->second.onlyDead);
	i->second.onlyDead = onlyDead;
	return changed;
}

void Announce(
		SessionState &state,
		not_null<HistoryItem*> item,
		bool verdictChanged,
		std::vector<not_null<PeerData*>> &peers) {
	state.session->data().requestItemTextRefresh(item);
	ItemStream().fire(item->fullId());
	const auto peer = item->history()->peer;
	const auto noisy = ChatNoise::Enabled(peer, ChatNoise::Filter::DeadLinks)
		|| ChatNoise::Enabled(peer, ChatNoise::Filter::ShareLinks);
	if (verdictChanged && noisy && !ranges::contains(peers, peer)) {
		peers.push_back(peer);
	}
}

void Flush(not_null<Main::Session*> session) {
	const auto state = StateIf(session);
	if (!state) {
		return;
	}
	state->flushScheduled = false;
	auto peers = std::vector<not_null<PeerData*>>();
	for (const auto key : TakeTouched(*state)) {
		const auto changed = Recompute(*state, key);
		const auto i = state->items.find(key);
		if (i != end(state->items)) {
			Announce(*state, i->second.item, changed, peers);
		}
	}
	for (const auto &[key, edit] : base::take(state->pendingEdits)) {
		const auto &entry = Ensure(*state, edit.item);
		const auto changed = (entry.onlyDead != edit.wasOnlyDead)
			|| (entry.hasShare != edit.wasShare);
		Announce(*state, edit.item, changed, peers);
	}
	for (const auto peer : peers) {
		ChatNoise::NotifyVerdictChanges(peer);
	}
}

void Enter(SessionState &state, FullMsgId id) {
	++state.onScreen[id];
}

void Leave(SessionState &state, FullMsgId id) {
	const auto i = state.onScreen.find(id);
	if (i == end(state.onScreen)) {
		return;
	} else if (--i->second > 0) {
		return;
	}
	state.onScreen.erase(i);
	ReleaseLane(state, id, Lane::Screen);
}

void WantAll(
		not_null<Main::Session*> session,
		const ItemLinks &entry,
		Lane lane) {
	auto &checker = CheckerFor(session);
	for (const auto &link : entry.links) {
		if (Checkable(link)) {
			checker.want(link.kind, link.identity, entry.item->fullId(), lane);
		}
	}
}

[[nodiscard]] bool HasCheckable(const ItemLinks &entry) {
	return ranges::any_of(entry.links, Checkable);
}

[[nodiscard]] LinksVerdict VerdictOf(const ItemLinks &entry) {
	if (entry.links.empty()) {
		return LinksVerdict::None;
	}
	const auto &store = Store::Instance();
	auto pending = false;
	for (const auto &link : entry.links) {
		if (!Checkable(link)) {
			return LinksVerdict::Visible;
		}
		const auto status = store.status(link.kind, link.identity);
		if (status == Status::Unchecked) {
			pending = true;
		} else if (!NotWorking(status)) {
			return LinksVerdict::Visible;
		}
	}
	return pending ? LinksVerdict::Pending : LinksVerdict::Dead;
}

[[nodiscard]] LinksVerdict UnitVerdict(
		SessionState &state,
		not_null<HistoryItem*> item) {
	const auto group = item->history()->owner().groups().find(item);
	if (!group) {
		return VerdictOf(Ensure(state, item));
	}
	auto result = LinksVerdict::None;
	for (const auto member : group->items) {
		const auto verdict = VerdictOf(Ensure(state, member));
		if (verdict == LinksVerdict::Visible) {
			return verdict;
		}
		result = std::max(result, verdict);
	}
	return result;
}

[[nodiscard]] bool GroupOnlyDead(
		SessionState &state,
		not_null<const Data::Group*> group) {
	auto any = false;
	for (const auto member : group->items) {
		const auto &entry = Ensure(state, member);
		if (entry.links.empty()) {
			continue;
		} else if (!entry.onlyDead) {
			return false;
		}
		any = true;
	}
	return any;
}

void Record(
		not_null<Main::Session*> session,
		Kind kind,
		const QString &identity,
		Status status) {
	if (identity.isEmpty()) {
		return;
	}
	SettlePendingClicks(kind, identity, status != Status::Unchecked);
	if (status == Status::Unchecked) {
		return;
	}
	Store::Instance().setStatus(kind, identity, status);
	CheckerFor(session).resolved(kind, identity);
}

void FeedEntered(
		SessionState &state,
		const std::vector<FullMsgId> &shown,
		const std::vector<not_null<HistoryItem*>> &items) {
	auto batch = std::vector<not_null<HistoryItem*>>();
	const auto send = [&] {
		if (!batch.empty()) {
			ItemsOnScreen(batch.front()->history(), batch);
			batch.clear();
		}
	};
	for (const auto item : items) {
		const auto id = item->fullId();
		if (ranges::binary_search(shown, id)) {
			continue;
		}
		Enter(state, id);
		if (!batch.empty() && batch.front()->history() != item->history()) {
			send();
		}
		batch.push_back(item);
	}
	send();
}

void ReleaseRead(
		SessionState &state,
		PeerId peerId,
		MsgId upTo,
		std::optional<MsgId> topicRootId) {
	auto &unread = state.unread;
	auto i = unread.lower_bound(FullMsgId(peerId, MsgId(0)));
	while (i != end(unread)
		&& i->first.peer == peerId
		&& i->first.msg <= upTo) {
		if (topicRootId && (i->second != *topicRootId)) {
			++i;
			continue;
		}
		const auto id = i->first;
		i = unread.erase(i);
		ReleaseLane(state, id, Lane::Unread);
	}
}

void TrackUnread(not_null<HistoryItem*> item, MsgId rootId) {
	const auto history = item->history();
	if (!item->isRegular()
		|| item->out()
		|| !ChatNoise::Enabled(history->peer, ChatNoise::Filter::DeadLinks)) {
		return;
	}
	const auto session = &history->session();
	auto &state = StateFor(session);
	const auto &entry = Ensure(state, item);
	if (!HasCheckable(entry)) {
		return;
	}
	state.unread.emplace(item->fullId(), rootId);
	WantAll(session, entry, Lane::Unread);
}

} // namespace

void ItemsOnScreen(
		not_null<History*> history,
		const std::vector<not_null<HistoryItem*>> &items) {
	const auto session = &history->session();
	auto &state = StateFor(session);
	const auto queue = ChatNoise::FactsFor(history->peer).groupOrChannel;
	for (const auto item : items) {
		const auto &entry = Ensure(state, item);
		if (queue && item->isRegular()) {
			WantAll(session, entry, Lane::Screen);
		}
	}
}

void ItemUnreadIncoming(not_null<HistoryItem*> item) {
	const auto history = item->history();
	TrackUnread(item, history->isForum() ? item->topicRootId() : MsgId());
}

void ItemUnreadIncomingInTopicForTest(
		not_null<HistoryItem*> item,
		MsgId rootId) {
	TrackUnread(item, rootId);
}

void ItemsReadTill(not_null<History*> history, MsgId upTo) {
	if (history->isForum() && !history->peer->useSubsectionTabs()) {
		return;
	}
	if (const auto state = StateIf(&history->session())) {
		ReleaseRead(*state, history->peer->id, upTo, std::nullopt);
	}
}

void TopicItemsReadTill(
		not_null<History*> history,
		MsgId rootId,
		MsgId upTo) {
	if (!rootId) {
		return;
	}
	if (const auto state = StateIf(&history->session())) {
		ReleaseRead(*state, history->peer->id, upTo, rootId);
	}
}

int UnreadTrackedForTest(not_null<Main::Session*> session) {
	const auto state = StateIf(session);
	return state ? int(state->unread.size()) : 0;
}

void ItemTextChanged(not_null<HistoryItem*> item) {
	const auto state = StateIf(&item->history()->session());
	if (!state) {
		return;
	}
	const auto i = state->items.find(item);
	if (i == end(state->items)) {
		return;
	}
	state->pendingEdits.emplace(item.get(), PendingEdit{
		.item = item,
		.wasOnlyDead = i->second.onlyDead,
		.wasShare = i->second.hasShare,
	});
	Unindex(*state, i->second);
	state->items.erase(i);
	ScheduleFlush(*state);
}

void RecordClick(const QString &url) {
	if (url.isEmpty()) {
		return;
	}
	const auto link = ParseUrl(url);
	if (Checkable(link) && OpensThroughResolver(url)) {
		AddPendingClick(link);
	} else {
		Store::Instance().markClicked(ClickHash(link.clickIdentity));
	}
}

void RecordInviteResult(
		not_null<Main::Session*> session,
		const QString &hash,
		Status status) {
	Record(session, Kind::Invite, hash, status);
}

void RecordNameResult(
		not_null<Main::Session*> session,
		const QString &name,
		Status status) {
	const auto link = ParseUrl(u"tg://resolve?domain="_q + name);
	if (link.kind == Kind::Name) {
		Record(session, Kind::Name, link.identity, status);
	}
}

void RecordResolvedName(
		not_null<Main::Session*> session,
		const QString &name,
		const MTPcontacts_ResolvedPeer &result) {
	const auto &data = result.data();
	session->data().processUsers(data.vusers());
	session->data().processChats(data.vchats());
	const auto peer = session->data().peerLoaded(peerFromMTP(data.vpeer()));
	RecordNameResult(
		session,
		name,
		peer ? StatusFromPeer(peer) : Status::Unchecked);
}

void RecordFlood(not_null<Main::Session*> session, crl::time wait) {
	CheckerFor(session).flood(wait);
}

bool OnlyDeadLinks(const std::vector<Link> &links) {
	const auto &store = Store::Instance();
	auto any = false;
	for (const auto &link : links) {
		if (!Checkable(link)
			|| !NotWorking(store.status(link.kind, link.identity))) {
			return false;
		}
		any = true;
	}
	return any;
}

bool HasOnlyDeadLinks(not_null<HistoryItem*> item) {
	auto &state = StateFor(&item->history()->session());
	const auto group = item->history()->owner().groups().find(item);
	return group
		? GroupOnlyDead(state, group)
		: Ensure(state, item).onlyDead;
}

bool HasShareLinks(not_null<HistoryItem*> item) {
	auto &state = StateFor(&item->history()->session());
	const auto group = item->history()->owner().groups().find(item);
	if (!group) {
		return Ensure(state, item).hasShare;
	}
	return ranges::any_of(group->items, [&](not_null<HistoryItem*> member) {
		return Ensure(state, member).hasShare;
	});
}

bool HasPendingLinks(not_null<HistoryItem*> item) {
	auto &state = StateFor(&item->history()->session());
	return (UnitVerdict(state, item) == LinksVerdict::Pending);
}

rpl::producer<FullMsgId> itemChanges() {
	return ItemStream().events();
}

ScreenItems::~ScreenItems() {
	clear();
}

void ScreenItems::update(std::vector<not_null<HistoryItem*>> items) {
	std::erase_if(items, [](not_null<HistoryItem*> item) {
		return !item->isRegular();
	});
	auto ids = std::vector<FullMsgId>();
	ids.reserve(items.size());
	for (const auto item : items) {
		ids.push_back(item->fullId());
	}
	ranges::sort(ids);
	if (ids == _shown) {
		return;
	} else if (ids.empty()) {
		clear();
		return;
	}
	const auto session = &items.front()->history()->session();
	if (_session.get() != session) {
		clear();
		_session = base::make_weak(session);
	}
	auto &state = StateFor(session);
	for (const auto &id : _shown) {
		if (!ranges::binary_search(ids, id)) {
			Leave(state, id);
		}
	}
	FeedEntered(state, _shown, items);
	_shown = std::move(ids);
}

void ScreenItems::clear() {
	const auto session = _session.get();
	if (const auto state = session ? StateIf(session) : nullptr) {
		for (const auto &id : _shown) {
			Leave(*state, id);
		}
	}
	_shown.clear();
}

TextWithEntities DecorateLinks(
		TextWithEntities text,
		not_null<HistoryItem*> item) {
	const auto &store = Store::Instance();
	const auto out = item->out();
	const auto grey = out ? Ui::kAyuLinkGreyOut : Ui::kAyuLinkGreyIn;
	const auto visited = out
		? Ui::kAyuLinkVisitedOut
		: Ui::kAyuLinkVisitedIn;
	auto added = std::vector<EntityInText>();
	for (const auto &entity : text.entities) {
		const auto type = entity.type();
		if ((type != EntityType::Url && type != EntityType::CustomUrl)
			|| entity.offset() < 0
			|| entity.length() <= 0
			|| entity.offset() + entity.length() > text.text.size()) {
			continue;
		}
		const auto url = (type == EntityType::Url)
			? text.text.mid(entity.offset(), entity.length())
			: entity.data();
		const auto link = ParseUrl(url);
		const auto dead = NotWorking(store.status(link.kind, link.identity));
		if (!dead && !store.clicked(ClickHash(link.clickIdentity))) {
			continue;
		}
		added.push_back({
			EntityType::Colorized,
			entity.offset(),
			entity.length(),
			QString(QChar((dead ? grey : visited) + 1)),
		});
	}
	if (added.empty()) {
		return text;
	}
	for (auto &entity : added) {
		text.entities.push_back(std::move(entity));
	}
	std::stable_sort(
		text.entities.begin(),
		text.entities.end(),
		[](const EntityInText &a, const EntityInText &b) {
			return a.offset() < b.offset();
		});
	return text;
}

} // namespace AyuFeatures::LinkHealth
