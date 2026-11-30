// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"
#include "data/data_msg_id.h"
#include "data/data_peer_id.h"

#include <map>
#include <optional>
#include <utility>

struct TextWithEntities;

namespace AyuFeatures::ChatNoise {

[[nodiscard]] std::optional<uint64> RepeatKey(const TextWithEntities &text);

struct ThreadKey {
	PeerId peer = 0;
	MsgId topicRootId = 0;
	friend inline auto operator<=>(ThreadKey, ThreadKey) = default;
};

class RepeatIndex final {
public:
	[[nodiscard]] bool isRepeat(ThreadKey thread, uint64 key, FullMsgId unit);
	[[nodiscard]] bool isKeeper(FullMsgId unit) const;
	void forget(FullMsgId unit);
	void forgetThread(ThreadKey thread);

private:
	using Slot = std::pair<ThreadKey, uint64>;

	std::map<Slot, FullMsgId> _keepers;
	std::map<FullMsgId, Slot> _slots;

};

} // namespace AyuFeatures::ChatNoise
