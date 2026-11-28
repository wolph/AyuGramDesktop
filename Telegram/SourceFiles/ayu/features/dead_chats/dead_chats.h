// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "data/data_peer.h"

namespace AyuFeatures::DeadChats {

enum class Reason {
	None,
	Forbidden,
	Deactivated,
	Restricted,
	Unavailable,
	DeletedAccount,
};

enum class Probe {
	Refreshed,
	Unavailable,
	NotChecked,
};

struct Facts {
	bool group = false;
	bool creator = false;
	bool forbidden = false;
	bool temporaryBan = false;
	bool deactivated = false;
	bool deletedAccount = false;
	QString restrictionText;
	Probe probe = Probe::NotChecked;
};

struct Entry {
	not_null<PeerData*> peer;
	Reason reason = Reason::None;
	QString text;
};

[[nodiscard]] std::vector<Data::UnavailableReason> ExtractAllPlatformReasons(
	const MTPvector<MTPRestrictionReason> *list);
[[nodiscard]] Reason Classify(const Facts &facts);
[[nodiscard]] Facts FactsFor(not_null<PeerData*> peer, Probe probe);
[[nodiscard]] QString ReasonText(Reason reason, const Facts &facts);

} // namespace AyuFeatures::DeadChats
