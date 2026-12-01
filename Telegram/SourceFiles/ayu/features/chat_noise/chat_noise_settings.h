// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"
#include "rpl/producer.h"

#include <optional>

class PeerData;

namespace AyuFeatures::ChatNoise {

enum class Filter : uchar {
	Membership = 0,
	Repeats = 1,
	DeadLinks = 2,
	ShareLinks = 3,
};

enum class Override : uchar {
	Auto = 0,
	On = 1,
	Off = 2,
};

struct ChatFacts {
	bool groupOrChannel = false;
	std::optional<int> members;
};

[[nodiscard]] bool EffectiveFromFacts(
	Filter filter,
	Override value,
	const ChatFacts &facts);
[[nodiscard]] ChatFacts FactsFor(not_null<PeerData*> peer);
[[nodiscard]] bool Enabled(not_null<PeerData*> peer, Filter filter);
void Toggle(not_null<PeerData*> peer, Filter filter);
[[nodiscard]] rpl::producer<> changes();

} // namespace AyuFeatures::ChatNoise
