// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/dead_chats/dead_chats.h"

#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_user.h"
#include "lang/lang_keys.h"

namespace AyuFeatures::DeadChats {

std::vector<Data::UnavailableReason> ExtractAllPlatformReasons(
		const MTPvector<MTPRestrictionReason> *list) {
	auto result = std::vector<Data::UnavailableReason>();
	if (!list) {
		return result;
	}
	result.reserve(list->v.size());
	for (const auto &restriction : list->v) {
		const auto &fields = restriction.data();
		const auto platform = qs(fields.vplatform());
		const auto reason = qs(fields.vreason());
		if (platform != u"all"_q || reason == u"sensitive"_q) {
			continue;
		}
		result.push_back({ reason, qs(fields.vtext()) });
	}
	return result;
}

Reason Classify(const Facts &facts) {
	if (facts.deletedAccount) {
		return Reason::DeletedAccount;
	} else if (!facts.group
		|| facts.creator
		|| facts.probe == Probe::NotChecked
		|| facts.temporaryBan) {
		return Reason::None;
	} else if (facts.probe == Probe::Unavailable) {
		return Reason::Unavailable;
	} else if (facts.forbidden) {
		return Reason::Forbidden;
	} else if (facts.deactivated) {
		return Reason::Deactivated;
	} else if (!facts.restrictionText.isEmpty()) {
		return Reason::Restricted;
	}
	return Reason::None;
}

Facts FactsFor(not_null<PeerData*> peer, Probe probe) {
	auto result = Facts{ .probe = probe };
	const auto chat = peer->asChat();
	const auto channel = peer->asChannel();
	const auto user = peer->asUser();
	result.deletedAccount = user && user->isInaccessible();
	result.group = (chat || channel) && !peer->isMonoforum();
	if (chat) {
		result.creator = chat->amCreator();
		result.forbidden = chat->isForbidden();
		result.deactivated = chat->isDeactivated() && !chat->isMigrated();
	} else if (channel) {
		result.creator = channel->amCreator();
		result.forbidden = channel->isForbidden();
		result.temporaryBan = channel->isForbidden()
			&& (channel->ayuForbiddenUntil() != 0);
		const auto &reasons = channel->ayuRestrictionReasons();
		if (!reasons.empty()) {
			const auto &first = reasons.front();
			result.restrictionText = first.text.isEmpty()
				? first.reason
				: first.text;
		}
	}
	return result;
}

QString ReasonText(Reason reason, const Facts &facts) {
	switch (reason) {
	case Reason::Forbidden:
		return tr::ayu_DeadChatsReasonForbidden(tr::now);
	case Reason::Deactivated:
		return tr::ayu_DeadChatsReasonDeactivated(tr::now);
	case Reason::Restricted:
		return facts.restrictionText;
	case Reason::Unavailable:
		return tr::ayu_DeadChatsReasonUnavailable(tr::now);
	case Reason::DeletedAccount:
		return tr::ayu_DeadChatsReasonDeletedAccount(tr::now);
	case Reason::None:
		break;
	}
	return QString();
}

} // namespace AyuFeatures::DeadChats
