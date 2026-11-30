// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/chat_noise/chat_noise_settings.h"
#include "base/basic_types.h"
#include "rpl/producer.h"

class HistoryItem;
class History;
class PeerData;

namespace AyuFeatures::ChatNoise {

enum class Membership : uchar {
	None,
	AboutOther,
	AboutSelf,
};

struct Verdict {
	bool hidden = false;
	Filter by = Filter::Membership;
};

[[nodiscard]] Verdict Evaluate(not_null<HistoryItem*> item);
[[nodiscard]] bool IsRepeat(not_null<HistoryItem*> item);
void ReleaseRepeat(not_null<HistoryItem*> item);
[[nodiscard]] bool HasHidden(not_null<PeerData*> peer);
void ItemChanged(not_null<HistoryItem*> item);
void ItemEdited(not_null<HistoryItem*> item);
void ItemRemoved(not_null<const HistoryItem*> item);
void NotifyVerdictChanges(not_null<PeerData*> peer);
[[nodiscard]] rpl::producer<not_null<History*>> verdictChanges();

} // namespace AyuFeatures::ChatNoise
