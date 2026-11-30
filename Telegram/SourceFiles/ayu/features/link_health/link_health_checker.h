// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/link_health/link_health_store.h"
#include "base/basic_types.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "data/data_msg_id.h"

#include <array>
#include <vector>

namespace Main {
class Session;
} // namespace Main

namespace AyuFeatures::LinkHealth {

enum class Lane : uchar {
	Screen,
	Unread,
};

struct CheckResult {
	Status status = Status::Unchecked;
	crl::time floodWait = 0;
};

using Request = Fn<void(
	Kind kind,
	QString identity,
	Fn<void(CheckResult)> done)>;

[[nodiscard]] Request MakeServerRequest(not_null<Main::Session*> session);

class Checker final : public base::has_weak_ptr {
public:
	Checker(not_null<Main::Session*> session, Request request = nullptr);

	void want(
		Kind kind,
		const QString &identity,
		FullMsgId owner,
		Lane lane);
	void release(FullMsgId owner, Lane lane);
	void resolved(Kind kind, const QString &identity);

	void setRequestForTest(Request request);
	void setIntervalsForTest(
		crl::time invite,
		crl::time name,
		crl::time floodMargin);
	[[nodiscard]] int pendingForTest() const;

private:
	struct Entry {
		Kind kind = Kind::Other;
		QString identity;
		std::vector<FullMsgId> owners;
	};
	struct Key {
		Kind kind = Kind::Other;
		QString identity;

		friend inline bool operator==(const Key &, const Key &) = default;
	};

	[[nodiscard]] std::vector<Entry> &lane(Lane which);
	[[nodiscard]] bool inFlight(Kind kind, const QString &identity) const;
	[[nodiscard]] bool wasTried(Kind kind, const QString &identity) const;
	void markTried(Kind kind, const QString &identity);
	void addOwner(
		Kind kind,
		const QString &identity,
		FullMsgId owner,
		Lane which);
	void dropFromLanes(Kind kind, const QString &identity);
	void pump();
	void send(Kind kind, const QString &identity);
	void finish(Kind kind, const QString &identity, CheckResult result);

	const not_null<Main::Session*> _session;
	Request _request;
	std::array<std::vector<Entry>, 2> _lanes;
	std::vector<Key> _tried;
	std::vector<Key> _inFlight;
	bool _inFlightIgnored = false;
	std::array<crl::time, 3> _interval = {};
	std::array<crl::time, 3> _nextAllowed = {};
	crl::time _floodMargin = 0;
	crl::time _pausedUntil = 0;
	base::Timer _timer;

};

[[nodiscard]] Checker &CheckerFor(not_null<Main::Session*> session);
[[nodiscard]] Checker *CheckerIf(not_null<Main::Session*> session);

using RequestFactory = Fn<Request(not_null<Main::Session*> session)>;
void SetRequestFactoryForTest(RequestFactory factory);

} // namespace AyuFeatures::LinkHealth
