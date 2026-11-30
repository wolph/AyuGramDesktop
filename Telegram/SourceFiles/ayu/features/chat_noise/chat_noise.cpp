// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/chat_noise/chat_noise.h"

#include "ayu/features/filters/filters_cache_controller.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "rpl/event_stream.h"

#include <unordered_map>
#include <unordered_set>

namespace AyuFeatures::ChatNoise {
namespace {

using Registry = std::unordered_map<
	not_null<History*>,
	std::unordered_set<const HistoryItem*>>;

[[nodiscard]] Registry &MembershipItems() {
	static auto result = Registry();
	return result;
}

[[nodiscard]] std::unordered_set<Main::Session*> &Subscribed() {
	static auto result = std::unordered_set<Main::Session*>();
	return result;
}

[[nodiscard]] rpl::event_stream<not_null<History*>> &VerdictStream() {
	static auto result = rpl::event_stream<not_null<History*>>();
	return result;
}

void SubscribeToRemoval(not_null<Main::Session*> session) {
	if (!Subscribed().emplace(session.get()).second) {
		return;
	}
	session->data().itemRemoved(
	) | rpl::on_next([](not_null<const HistoryItem*> item) {
		ItemRemoved(item);
	}, session->lifetime());
	session->lifetime().add([=] {
		Subscribed().erase(session.get());
	});
}

} // namespace

Verdict Evaluate(not_null<HistoryItem*> item) {
	if (item->ayuMembership() != Membership::AboutOther) {
		return {};
	}
	return { .hidden = Enabled(item->history()->peer, Filter::Membership) };
}

bool HasHidden(not_null<PeerData*> peer) {
	const auto &items = MembershipItems();
	const auto i = items.find(peer->owner().history(peer));
	return (i != end(items))
		&& !i->second.empty()
		&& Enabled(peer, Filter::Membership);
}

void ItemChanged(not_null<HistoryItem*> item) {
	const auto history = item->history();
	if (item->ayuMembership() == Membership::AboutOther) {
		SubscribeToRemoval(&history->session());
		MembershipItems()[history].insert(item);
	} else {
		ItemRemoved(item);
	}
}

void ItemRemoved(not_null<const HistoryItem*> item) {
	auto &items = MembershipItems();
	const auto i = items.find(item->history());
	if (i == end(items)) {
		return;
	}
	const auto removed = (i->second.erase(item) > 0);
	if (i->second.empty()) {
		items.erase(i);
	}
	const auto peer = item->history()->peer;
	if (removed && Enabled(peer, Filter::Membership)) {
		NotifyVerdictChanges(peer);
	}
}

void NotifyVerdictChanges(not_null<PeerData*> peer) {
	FiltersCacheController::fireUpdate();
	VerdictStream().fire(peer->owner().history(peer));
}

rpl::producer<not_null<History*>> verdictChanges() {
	return VerdictStream().events();
}

} // namespace AyuFeatures::ChatNoise
