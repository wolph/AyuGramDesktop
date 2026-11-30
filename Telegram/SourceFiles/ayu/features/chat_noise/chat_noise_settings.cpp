// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/chat_noise/chat_noise_settings.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/chat_noise/chat_noise.h"
#include "ayu/features/chat_noise/chat_noise_unread.h"
#include "ayu/utils/telegram_helpers.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "rpl/event_stream.h"

namespace AyuFeatures::ChatNoise {
namespace {

constexpr auto kMembersForAuto = 20;

[[nodiscard]] rpl::event_stream<> &ChangesStream() {
	static auto result = rpl::event_stream<>();
	return result;
}

} // namespace

bool EffectiveFromFacts(
		Filter filter,
		Override value,
		const ChatFacts &facts) {
	if (!facts.groupOrChannel) {
		return false;
	} else if (value == Override::On) {
		return true;
	} else if (value == Override::Off) {
		return false;
	} else if (filter == Filter::Membership) {
		return facts.members && (*facts.members > kMembersForAuto);
	}
	return true;
}

ChatFacts FactsFor(not_null<PeerData*> peer) {
	auto result = ChatFacts();
	result.groupOrChannel = (peer->isChat() || peer->isChannel())
		&& !peer->isMonoforum();
	if (const auto channel = peer->asChannel()) {
		if (channel->membersCountKnown()) {
			result.members = channel->membersCount();
		}
	} else if (const auto chat = peer->asChat()) {
		if (chat->count > 0) {
			result.members = chat->count;
		}
	}
	return result;
}

bool Enabled(not_null<PeerData*> peer, Filter filter) {
	const auto value = AyuSettings::getInstance().chatNoiseOverride(
		getDialogIdFromPeer(peer),
		filter);
	return EffectiveFromFacts(filter, value, FactsFor(peer));
}

void Toggle(not_null<PeerData*> peer, Filter filter) {
	if (!FactsFor(peer).groupOrChannel) {
		return;
	}
	const auto enabled = Enabled(peer, filter);
	AyuSettings::getInstance().setChatNoiseOverride(
		getDialogIdFromPeer(peer),
		filter,
		enabled ? Override::Off : Override::On);
	ChangesStream().fire({});
	NotifyVerdictChanges(peer);
	if (filter == Filter::DeadLinks && !enabled) {
		DeadLinksTurnedOn(peer);
	}
}

rpl::producer<> changes() {
	return ChangesStream().events();
}

} // namespace AyuFeatures::ChatNoise
