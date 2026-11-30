// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"
#include "data/data_msg_id.h"
#include "rpl/producer.h"

#include <optional>
#include <vector>

class History;
class HistoryItem;
class PeerData;

namespace Data {
class Thread;
} // namespace Data

namespace AyuFeatures::ChatNoise {

struct UnreadItem {
	MsgId id = 0;
	std::optional<bool> hidden;
};

struct LoadedUnread {
	std::vector<not_null<HistoryItem*>> items;
	bool fromPointer = false;
};

struct LoadedEntry {
	MsgId id = 0;
	bool regular = false;
};

struct LoadedRange {
	std::vector<int> indices;
	bool fromPointer = false;
};

[[nodiscard]] MsgId LeadingHiddenRunEnd(
	const std::vector<UnreadItem> &unreadAscending);
[[nodiscard]] LoadedRange WalkLoadedBottomUp(
	const std::vector<LoadedEntry> &bottomUp,
	MsgId till,
	bool loadedAtTop);
[[nodiscard]] int HiddenUnreadCount(not_null<Data::Thread*> thread);
[[nodiscard]] LoadedUnread CollectLoadedUnread(
	not_null<Data::Thread*> thread);
void ThreadUnreadChanged(not_null<History*> history, MsgId topicRootId);
void DeadLinksTurnedOn(not_null<PeerData*> peer);
[[nodiscard]] rpl::producer<not_null<Data::Thread*>> hiddenUnreadChanges();

using ReadTill = Fn<void(not_null<History*> history, MsgId tillId)>;
void SetReadTillForTest(ReadTill readTill);

using LoadedSource = Fn<LoadedUnread(not_null<Data::Thread*> thread)>;
void SetLoadedSourceForTest(LoadedSource source);

#ifdef _DEBUG
using ReadsAllowed = Fn<bool(not_null<History*> history)>;
void SetReadsAllowedForTest(ReadsAllowed allowed);
#endif // _DEBUG

} // namespace AyuFeatures::ChatNoise
