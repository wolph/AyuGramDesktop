/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_common.h"

#include "data/data_chat.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_peer_values.h"
#include "data/data_user.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "storage/storage_shared_media.h"
#include "styles/style_info.h"
#include "styles/style_overview.h"

namespace Info::Media {

UniversalMsgId GetUniversalId(FullMsgId itemId) {
	return peerIsChannel(itemId.peer)
		? UniversalMsgId(itemId.msg)
		: UniversalMsgId(itemId.msg - ServerMaxMsgId);
}

UniversalMsgId GetUniversalId(not_null<const HistoryItem*> item) {
	return GetUniversalId(item->fullId());
}

UniversalMsgId GetUniversalId(not_null<const BaseLayout*> layout) {
	return GetUniversalId(layout->getItem()->fullId());
}

uint64 GetLayoutCacheKey(not_null<const BaseLayout*> layout) {
	return uint64(reinterpret_cast<quintptr>(layout.get()));
}

bool ChangeItemSelection(
		ListSelectedMap &selected,
		not_null<const HistoryItem*> item,
		ListItemSelectionData selectionData,
		int limit) {
	if (!limit) {
		limit = MaxSelectedItems;
	}
	const auto changeExisting = [&](auto it) {
		if (it == selected.cend()) {
			return false;
		} else if (it->second != selectionData) {
			it->second = selectionData;
			return true;
		}
		return false;
	};
	if (selected.size() < limit) {
		const auto &[i, ok] = selected.try_emplace(item, selectionData);
		if (ok) {
			return true;
		}
		return changeExisting(i);
	}
	return changeExisting(selected.find(item));
}

int MinItemHeight(Type type, int width) {
	const auto &songSt = st::overviewFileLayout;

	switch (type) {
	case Type::Photo:
	case Type::GIF:
	case Type::Video:
	case Type::PhotoVideo:
	case Type::RoundFile: {
		auto itemsLeft = st::infoMediaSkip;
		auto itemsInRow = (width - itemsLeft)
			/ (st::infoMediaMinGridSize + st::infoMediaSkip);
		return (st::infoMediaMinGridSize + st::infoMediaSkip) / itemsInRow;
	} break;

	case Type::RoundVoiceFile:
		return songSt.songPadding.top()
			+ songSt.songThumbSize
			+ songSt.songPadding.bottom()
			+ st::lineWidth;
	case Type::File:
		return songSt.filePadding.top()
			+ songSt.fileThumbSize
			+ songSt.filePadding.bottom()
			+ st::lineWidth;
	case Type::MusicFile:
		return songSt.songPadding.top()
			+ songSt.songThumbSize
			+ songSt.songPadding.bottom();
	case Type::Link:
		return st::linksPhotoSize
			+ st::linksMargin.top()
			+ st::linksMargin.bottom()
			+ st::linksBorder;
	}
	Unexpected("Type in MinItemHeight()");
}

bool PeerHasSelectRestriction(not_null<PeerData*> peer) {
	if (peer->session().frozen()) {
		return true;
	} else if (peer->allowsForwarding()) {
		return false;
	} else if (const auto chat = peer->asChat()) {
		return !chat->canDeleteMessages();
	} else if (const auto channel = peer->asChannel()) {
		return !channel->canDeleteMessages();
	}
	return true;
}

rpl::producer<bool> PeerSelectRestrictionChanges(
		not_null<PeerData*> peer) {
	if (const auto user = peer->asUser()) {
		return rpl::combine(
			Data::PeerFlagValue(user, UserDataFlag::NoForwardsMyEnabled),
			Data::PeerFlagValue(user, UserDataFlag::NoForwardsPeerEnabled)
		) | rpl::map([=] {
			return PeerHasSelectRestriction(peer);
		}) | rpl::distinct_until_changed() | rpl::skip(1);
	}
	const auto chat = peer->asChat();
	const auto channel = peer->asChannel();
	auto noForwards = chat
		? Data::PeerFlagValue(chat, ChatDataFlag::NoForwards)
		: Data::PeerFlagValue(
			channel,
			ChannelDataFlag::NoForwards
		) | rpl::type_erased;
	auto rights = chat
		? chat->adminRightsValue()
		: channel->adminRightsValue();
	auto canDelete = std::move(
		rights
	) | rpl::map([=] {
		return chat
			? chat->canDeleteMessages()
			: channel->canDeleteMessages();
	});
	return rpl::combine(
		std::move(noForwards),
		std::move(canDelete)
	) | rpl::map([=] {
		return PeerHasSelectRestriction(peer);
	}) | rpl::distinct_until_changed() | rpl::skip(1);
}

} // namespace Info::Media
