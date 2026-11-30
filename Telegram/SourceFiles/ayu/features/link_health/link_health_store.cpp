// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/link_health/link_health_store.h"

#include "ayu/data/ayu_database.h"
#include "base/unixtime.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_user.h"

namespace AyuFeatures::LinkHealth {
namespace {

constexpr auto kDay = TimeId(24 * 60 * 60);
constexpr auto kWorkingRecheck = 7 * kDay;
constexpr auto kDeadNameRecheck = 30 * kDay;
constexpr auto kPaidRecheck = 30 * kDay;
constexpr auto kFlaggedRecheck = 30 * kDay;

[[nodiscard]] std::string Key(Kind kind, const QString &identity) {
	return std::string(1, char('0' + int(kind))) + identity.toStdString();
}

[[nodiscard]] bool ChatIsFlagged(const MTPChat &chat) {
	return chat.match([](const MTPDchannel &data) {
		return (data.vflags().v & MTPDchannel::Flag::f_scam)
			|| (data.vflags().v & MTPDchannel::Flag::f_fake);
	}, [](const auto &) {
		return false;
	});
}

} // namespace

bool NotWorking(Status status) {
	return (status == Status::Dead)
		|| (status == Status::Paid)
		|| (status == Status::Flagged);
}

bool NeedsCheck(Kind kind, Status status, TimeId checkedAt, TimeId now) {
	const auto age = now - checkedAt;
	switch (status) {
	case Status::Unchecked: return true;
	case Status::Working: return age > kWorkingRecheck;
	case Status::Dead:
		return (kind != Kind::Invite) && (age > kDeadNameRecheck);
	case Status::Paid: return age > kPaidRecheck;
	case Status::Flagged: return age > kFlaggedRecheck;
	}
	return true;
}

Status StatusFromInvite(const MTPChatInvite &result) {
	return result.match([](const MTPDchatInvite &data) {
		if ((data.vflags().v & MTPDchatInvite::Flag::f_scam)
			|| (data.vflags().v & MTPDchatInvite::Flag::f_fake)) {
			return Status::Flagged;
		} else if (data.vsubscription_pricing()) {
			return Status::Paid;
		}
		return Status::Working;
	}, [](const MTPDchatInviteAlready &data) {
		return ChatIsFlagged(data.vchat())
			? Status::Flagged
			: Status::Working;
	}, [](const MTPDchatInvitePeek &data) {
		return ChatIsFlagged(data.vchat())
			? Status::Flagged
			: Status::Working;
	});
}

Status StatusFromInviteError(const MTP::Error &error) {
	const auto &type = error.type();
	return (type == u"INVITE_HASH_EXPIRED"_q
		|| type == u"INVITE_HASH_INVALID"_q)
		? Status::Dead
		: Status::Unchecked;
}

Status StatusFromPeer(not_null<PeerData*> peer) {
	if (const auto user = peer->asUser()) {
		return (user->isScam() || user->isFake())
			? Status::Flagged
			: Status::Working;
	} else if (const auto channel = peer->asChannel()) {
		return (channel->isScam() || channel->isFake())
			? Status::Flagged
			: Status::Working;
	}
	return Status::Working;
}

Status StatusFromNameError(const MTP::Error &error) {
	const auto &type = error.type();
	return (type == u"USERNAME_NOT_OCCUPIED"_q
		|| type == u"USERNAME_INVALID"_q)
		? Status::Dead
		: Status::Unchecked;
}

crl::time FloodWaitFrom(const MTP::Error &error) {
	const auto &type = error.type();
	const auto seconds = type.mid(type.lastIndexOf(QChar('_')) + 1).toInt();
	return crl::time(std::max(seconds, 1)) * 1000;
}

Store::Store() {
	for (const auto &row : AyuDatabase::getAllLinkStatuses()) {
		_statuses[std::string(1, char('0' + row.kind)) + row.identity] = {
			.status = Status(row.status),
			.checkedAt = TimeId(row.checkedAt),
		};
	}
	for (const auto &row : AyuDatabase::getAllClickedLinks()) {
		_clicked.emplace(static_cast<uint64>(row.hash));
	}
}

Store &Store::Instance() {
	static auto instance = Store();
	return instance;
}

Status Store::status(Kind kind, const QString &identity) const {
	const auto i = _statuses.find(Key(kind, identity));
	return (i != end(_statuses)) ? i->second.status : Status::Unchecked;
}

TimeId Store::checkedAt(Kind kind, const QString &identity) const {
	const auto i = _statuses.find(Key(kind, identity));
	return (i != end(_statuses)) ? i->second.checkedAt : TimeId();
}

void Store::setStatus(Kind kind, const QString &identity, Status status) {
	if (status == Status::Unchecked) {
		return;
	}
	const auto now = base::unixtime::now();
	auto &entry = _statuses[Key(kind, identity)];
	const auto changed = (entry.status != status);
	entry.status = status;
	entry.checkedAt = now;
	AyuDatabase::upsertLinkStatus({
		.kind = int(kind),
		.identity = identity.toStdString(),
		.status = int(status),
		.checkedAt = now,
	});
	if (changed) {
		_statusChanges.fire_copy(identity);
	}
}

bool Store::clicked(uint64 clickHash) const {
	return _clicked.contains(clickHash);
}

void Store::markClicked(uint64 clickHash) {
	if (!_clicked.emplace(clickHash).second) {
		return;
	}
	AyuDatabase::insertClickedLink({
		.hash = static_cast<long long>(clickHash),
		.firstClick = base::unixtime::now(),
	});
	_clickChanges.fire_copy(clickHash);
}

rpl::producer<QString> Store::statusChanges() const {
	return _statusChanges.events();
}

rpl::producer<uint64> Store::clickChanges() const {
	return _clickChanges.events();
}

} // namespace AyuFeatures::LinkHealth
