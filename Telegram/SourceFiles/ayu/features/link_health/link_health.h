// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/link_health/link_health_parse.h"
#include "ayu/features/link_health/link_health_store.h"
#include "base/basic_types.h"
#include "base/weak_ptr.h"
#include "data/data_msg_id.h"
#include "rpl/producer.h"
#include "ui/text/text_entity.h"

#include <QtCore/QString>

#include <vector>

class History;
class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace AyuFeatures::LinkHealth {

void ItemsOnScreen(
	not_null<History*> history,
	const std::vector<not_null<HistoryItem*>> &items);
void ItemUnreadIncoming(not_null<HistoryItem*> item);
void ItemUnreadIncomingInTopicForTest(
	not_null<HistoryItem*> item,
	MsgId rootId);
void ItemsReadTill(not_null<History*> history, MsgId upTo);
void TopicItemsReadTill(
	not_null<History*> history,
	MsgId rootId,
	MsgId upTo);
[[nodiscard]] int UnreadTrackedForTest(not_null<Main::Session*> session);
void ItemTextChanged(not_null<HistoryItem*> item);
void RecordClick(const QString &url);
void RecordInviteResult(
	not_null<Main::Session*> session,
	const QString &hash,
	Status status);
void RecordNameResult(
	not_null<Main::Session*> session,
	const QString &name,
	Status status);
void RecordResolvedName(
	not_null<Main::Session*> session,
	const QString &name,
	const MTPcontacts_ResolvedPeer &result);
void RecordFlood(not_null<Main::Session*> session, crl::time wait);
[[nodiscard]] bool OnlyDeadLinks(const std::vector<Link> &links);
[[nodiscard]] bool HasOnlyDeadLinks(not_null<HistoryItem*> item);
[[nodiscard]] bool HasShareLinks(not_null<HistoryItem*> item);
[[nodiscard]] bool HasPendingLinks(not_null<HistoryItem*> item);
[[nodiscard]] rpl::producer<FullMsgId> itemChanges();
[[nodiscard]] TextWithEntities DecorateLinks(
	TextWithEntities text,
	not_null<HistoryItem*> item);

class ScreenItems final {
public:
	ScreenItems() = default;
	ScreenItems(const ScreenItems &) = delete;
	ScreenItems &operator=(const ScreenItems &) = delete;
	~ScreenItems();

	void update(std::vector<not_null<HistoryItem*>> items);
	void clear();

private:
	base::weak_ptr<Main::Session> _session;
	std::vector<FullMsgId> _shown;

};

} // namespace AyuFeatures::LinkHealth
