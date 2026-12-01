// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/chat_noise/chat_noise.h"

#include "ayu/features/chat_noise/chat_noise_repeats.h"
#include "ayu/features/link_health/link_health.h"
#include "crl/crl_on_main.h"
#include "data/data_groups.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "rpl/event_stream.h"
#include "ui/text/text_entity.h"

#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace AyuFeatures::ChatNoise {
namespace {

struct Bucket {
	Main::Session *session = nullptr;
	std::unordered_set<const HistoryItem*> items;
};

using Registry = std::unordered_map<not_null<History*>, Bucket>;

struct RepeatState {
	std::optional<uint64> key;
	FullMsgId unit;
	int groupSize = 0;
	Main::Session *session = nullptr;

	friend inline bool operator==(
		const RepeatState &,
		const RepeatState &) = default;
};

[[nodiscard]] Registry &MembershipItems() {
	static auto result = Registry();
	return result;
}

[[nodiscard]] Registry &RepeatHidden() {
	static auto result = Registry();
	return result;
}

[[nodiscard]] Registry &DeadLinkHidden() {
	static auto result = Registry();
	return result;
}

[[nodiscard]] Registry &ShareHidden() {
	static auto result = Registry();
	return result;
}

[[nodiscard]] std::unordered_map<const HistoryItem*, RepeatState> &RepeatStates() {
	static auto result = std::unordered_map<const HistoryItem*, RepeatState>();
	return result;
}

using RepeatIndexes = std::unordered_map<Main::Session*, RepeatIndex>;

[[nodiscard]] RepeatIndexes &SessionRepeats() {
	static auto result = RepeatIndexes();
	return result;
}

[[nodiscard]] RepeatIndex &Repeats(not_null<const HistoryItem*> item) {
	return SessionRepeats()[&item->history()->session()];
}

[[nodiscard]] std::unordered_set<Main::Session*> &Subscribed() {
	static auto result = std::unordered_set<Main::Session*>();
	return result;
}

[[nodiscard]] rpl::event_stream<not_null<History*>> &VerdictStream() {
	static auto result = rpl::event_stream<not_null<History*>>();
	return result;
}

void ClearSession(not_null<Main::Session*> session) {
	SessionRepeats().erase(session);
	const auto ofSession = [&](const auto &entry) {
		return entry.second.session == session;
	};
	std::erase_if(RepeatStates(), ofSession);
	std::erase_if(MembershipItems(), ofSession);
	std::erase_if(RepeatHidden(), ofSession);
	std::erase_if(DeadLinkHidden(), ofSession);
	std::erase_if(ShareHidden(), ofSession);
}

void SubscribeToRemoval(not_null<Main::Session*> session) {
	if (Subscribed().contains(session.get())) {
		return;
	}
	Subscribed().emplace(session.get());
	session->data().itemRemoved(
	) | rpl::on_next([](not_null<const HistoryItem*> item) {
		ItemRemoved(item);
	}, session->lifetime());
	session->lifetime().add([=] {
		ClearSession(session);
		Subscribed().erase(session.get());
	});
}

void NotifyLater(not_null<PeerData*> peer) {
	crl::on_main(&peer->session(), [=] {
		NotifyVerdictChanges(peer);
	});
}

[[nodiscard]] ThreadKey ThreadOf(not_null<const HistoryItem*> item) {
	const auto peer = item->history()->peer;
	return {
		.peer = peer->id,
		.topicRootId = peer->isForum() ? item->topicRootId() : MsgId(),
	};
}

[[nodiscard]] TextWithEntities TextOf(
		not_null<HistoryItem*> item,
		const Data::Group *group) {
	if (!group) {
		return item->originalText();
	}
	auto result = TextWithEntities();
	for (const auto &member : group->items) {
		const auto text = member->originalText();
		const auto shift = int(result.text.size());
		for (const auto &entity : text.entities) {
			result.entities.push_back(EntityInText(
				entity.type(),
				entity.offset() + shift,
				entity.length(),
				entity.data()));
		}
		result.text.append(text.text).append(QChar('\n'));
	}
	return result;
}

[[nodiscard]] FullMsgId UnitOf(
		not_null<HistoryItem*> item,
		const Data::Group *group) {
	return (group && !group->items.empty())
		? group->items.front()->fullId()
		: item->fullId();
}

[[nodiscard]] int GroupSizeOf(const Data::Group *group) {
	return group ? int(group->items.size()) : 0;
}

[[nodiscard]] RepeatState ComputeRepeatState(
		not_null<HistoryItem*> item,
		const Data::Group *group) {
	return {
		.key = RepeatKey(TextOf(item, group)),
		.unit = UnitOf(item, group),
		.groupSize = GroupSizeOf(group),
		.session = &item->history()->session(),
	};
}

void MarkHidden(
		Registry &items,
		not_null<const HistoryItem*> item,
		bool hidden) {
	const auto history = item->history();
	const auto i = items.find(history);
	const auto known = (i != end(items)) && i->second.items.contains(item);
	if (hidden == known) {
		return;
	} else if (hidden) {
		auto &bucket = (i != end(items)) ? i->second : items[history];
		bucket.session = &history->session();
		bucket.items.insert(item);
		return;
	}
	i->second.items.erase(item);
	if (i->second.items.empty()) {
		items.erase(i);
	}
}

void MarkRepeatHidden(not_null<const HistoryItem*> item, bool hidden) {
	MarkHidden(RepeatHidden(), item, hidden);
}

void MarkDeadLinkHidden(not_null<const HistoryItem*> item, bool hidden) {
	if (hidden) {
		SubscribeToRemoval(&item->history()->session());
	}
	MarkHidden(DeadLinkHidden(), item, hidden);
}

void MarkShareHidden(not_null<const HistoryItem*> item, bool hidden) {
	if (hidden) {
		SubscribeToRemoval(&item->history()->session());
	}
	MarkHidden(ShareHidden(), item, hidden);
}

[[nodiscard]] bool HasInRegistry(
		const Registry &registry,
		not_null<History*> history) {
	const auto i = registry.find(history);
	return (i != end(registry)) && !i->second.items.empty();
}

void RemoveMembership(not_null<const HistoryItem*> item) {
	auto &items = MembershipItems();
	const auto i = items.find(item->history());
	if (i == end(items)) {
		return;
	}
	const auto removed = (i->second.items.erase(item) > 0);
	if (i->second.items.empty()) {
		items.erase(i);
	}
	const auto peer = item->history()->peer;
	if (removed && Enabled(peer, Filter::Membership)) {
		NotifyVerdictChanges(peer);
	}
}

void ForgetRepeat(not_null<const HistoryItem*> item) {
	auto &states = RepeatStates();
	const auto i = states.find(item);
	if (i == end(states)) {
		return;
	}
	const auto unit = i->second.unit;
	const auto owns = (unit == item->fullId());
	auto &repeats = Repeats(item);
	const auto wasKeeper = owns && repeats.isKeeper(unit);
	states.erase(i);
	MarkRepeatHidden(item, false);
	if (owns) {
		repeats.forget(unit);
	}
	if (wasKeeper) {
		NotifyVerdictChanges(item->history()->peer);
	}
}

} // namespace

bool IsRepeat(not_null<HistoryItem*> item) {
	if (item->out() || !Enabled(item->history()->peer, Filter::Repeats)) {
		return false;
	}
	const auto group = item->history()->owner().groups().find(item);
	auto &repeats = Repeats(item);
	auto &states = RepeatStates();
	auto i = states.find(item);
	if (i != end(states)
		&& (i->second.unit != UnitOf(item, group)
			|| i->second.groupSize != GroupSizeOf(group))) {
		if (repeats.isKeeper(i->second.unit)) {
			repeats.forget(i->second.unit);
			NotifyLater(item->history()->peer);
		}
		states.erase(i);
		i = end(states);
	}
	if (i == end(states)) {
		SubscribeToRemoval(&item->history()->session());
		i = states.emplace(
			item.get(),
			ComputeRepeatState(item, group)).first;
	}
	const auto &state = i->second;
	const auto repeat = state.key
		&& repeats.isRepeat(ThreadOf(item), *state.key, state.unit);
	MarkRepeatHidden(item, repeat);
	return repeat;
}

void ReleaseRepeat(not_null<HistoryItem*> item) {
	const auto &states = RepeatStates();
	const auto i = states.find(item);
	if (i == end(states)) {
		return;
	}
	MarkRepeatHidden(item, false);
	auto &repeats = Repeats(item);
	if (!repeats.isKeeper(i->second.unit)) {
		return;
	}
	repeats.forget(i->second.unit);
	NotifyLater(item->history()->peer);
}

Verdict Evaluate(not_null<HistoryItem*> item) {
	const auto peer = item->history()->peer;
	if (item->ayuMembership() == Membership::AboutOther) {
		return { .hidden = Enabled(peer, Filter::Membership) };
	}
	if (Enabled(peer, Filter::ShareLinks)
		&& LinkHealth::HasShareLinks(item)) {
		MarkDeadLinkHidden(item, false);
		MarkShareHidden(item, true);
		return { .hidden = true, .by = Filter::ShareLinks };
	}
	MarkShareHidden(item, false);
	const auto dead = Enabled(peer, Filter::DeadLinks)
		&& LinkHealth::HasOnlyDeadLinks(item);
	MarkDeadLinkHidden(item, dead);
	return dead
		? Verdict{ .hidden = true, .by = Filter::DeadLinks }
		: Verdict();
}

bool HasHidden(not_null<PeerData*> peer) {
	const auto history = peer->owner().history(peer);
	return (HasInRegistry(MembershipItems(), history)
			&& Enabled(peer, Filter::Membership))
		|| (HasInRegistry(RepeatHidden(), history)
			&& Enabled(peer, Filter::Repeats))
		|| (HasInRegistry(DeadLinkHidden(), history)
			&& Enabled(peer, Filter::DeadLinks))
		|| (HasInRegistry(ShareHidden(), history)
			&& Enabled(peer, Filter::ShareLinks));
}

void ItemChanged(not_null<HistoryItem*> item) {
	LinkHealth::ItemTextChanged(item);
	const auto history = item->history();
	if (item->ayuMembership() == Membership::AboutOther) {
		SubscribeToRemoval(&history->session());
		auto &bucket = MembershipItems()[history];
		bucket.session = &history->session();
		bucket.items.insert(item);
	} else {
		RemoveMembership(item);
	}
}

void ItemEdited(not_null<HistoryItem*> item) {
	LinkHealth::ItemTextChanged(item);
	auto &states = RepeatStates();
	if (states.empty()) {
		return;
	}
	const auto group = item->history()->owner().groups().find(item);
	auto members = group ? group->items : HistoryItemsList{ item };
	auto changed = false;
	for (const auto member : members) {
		const auto i = states.find(member);
		if (i == end(states)) {
			continue;
		}
		auto &repeats = Repeats(member);
		auto fresh = ComputeRepeatState(member, group);
		if (fresh == i->second) {
			continue;
		}
		const auto wasKeeper = repeats.isKeeper(i->second.unit);
		if (wasKeeper) {
			repeats.forget(i->second.unit);
		}
		i->second = std::move(fresh);
		MarkRepeatHidden(member, false);
		if (wasKeeper
			&& i->second.key
			&& Enabled(member->history()->peer, Filter::Repeats)) {
			(void)repeats.isRepeat(
				ThreadOf(member),
				*i->second.key,
				i->second.unit);
		}
		changed = true;
	}
	if (changed) {
		NotifyVerdictChanges(item->history()->peer);
	}
}

void ItemRemoved(not_null<const HistoryItem*> item) {
	MarkDeadLinkHidden(item, false);
	MarkShareHidden(item, false);
	ForgetRepeat(item);
	RemoveMembership(item);
}

void NotifyVerdictChanges(not_null<PeerData*> peer) {
	VerdictStream().fire(peer->owner().history(peer));
}

rpl::producer<not_null<History*>> verdictChanges() {
	return VerdictStream().events();
}

} // namespace AyuFeatures::ChatNoise
