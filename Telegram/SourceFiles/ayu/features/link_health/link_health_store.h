// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/link_health/link_health_parse.h"
#include "base/basic_types.h"
#include "mtproto/mtproto_response.h"

#include <rpl/event_stream.h>
#include <rpl/producer.h>

#include <QtCore/QString>

#include <unordered_map>
#include <unordered_set>

class PeerData;

namespace AyuFeatures::LinkHealth {

enum class Status : uchar {
	Unchecked = 0,
	Working = 1,
	Dead = 2,
	Paid = 3,
	Flagged = 4,
};

[[nodiscard]] bool NotWorking(Status status);
[[nodiscard]] bool NeedsCheck(
	Kind kind,
	Status status,
	TimeId checkedAt,
	TimeId now);
[[nodiscard]] Status StatusFromInvite(const MTPChatInvite &result);
[[nodiscard]] Status StatusFromInviteError(const MTP::Error &error);
[[nodiscard]] Status StatusFromPeer(not_null<PeerData*> peer);
[[nodiscard]] Status StatusFromNameError(const MTP::Error &error);
[[nodiscard]] crl::time FloodWaitFrom(const MTP::Error &error);

class Store final {
public:
	[[nodiscard]] static Store &Instance();

	[[nodiscard]] Status status(Kind kind, const QString &identity) const;
	[[nodiscard]] TimeId checkedAt(Kind kind, const QString &identity) const;
	void setStatus(Kind kind, const QString &identity, Status status);

	[[nodiscard]] bool clicked(uint64 clickHash) const;
	void markClicked(uint64 clickHash);

	[[nodiscard]] rpl::producer<QString> statusChanges() const;
	[[nodiscard]] rpl::producer<uint64> clickChanges() const;

private:
	Store();

	struct Entry {
		Status status = Status::Unchecked;
		TimeId checkedAt = 0;
	};

	std::unordered_map<std::string, Entry> _statuses;
	std::unordered_set<uint64> _clicked;
	rpl::event_stream<QString> _statusChanges;
	rpl::event_stream<uint64> _clickChanges;

};

} // namespace AyuFeatures::LinkHealth
