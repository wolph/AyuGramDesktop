// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/link_health/link_health_store.h"
#include "base/basic_types.h"
#include "base/flat_set.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "data/data_msg_id.h"

#include <array>
#include <deque>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>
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
	void flood(crl::time wait);

	void setRequestForTest(Request request);
	void setIntervalsForTest(
		crl::time invite,
		crl::time name,
		crl::time floodMargin);
	void setBudgetsForTest(int invites, int names, crl::time window);
	void setFloodCooldownForTest(crl::time cooldown);
	void resetPacingForTest();
	[[nodiscard]] crl::time pausedUntilForTest() const;
	[[nodiscard]] int pendingForTest() const;
	[[nodiscard]] bool queuedForTest(
		Kind kind,
		const QString &identity) const;

private:
	struct Key {
		Kind kind = Kind::Other;
		QString identity;

		friend inline bool operator==(const Key &, const Key &) = default;
	};
	struct KeyHash {
		[[nodiscard]] size_t operator()(const Key &key) const;
	};
	struct Entry {
		uint64 order = 0;
		base::flat_set<FullMsgId> owners;
	};
	struct LaneState {
		std::unordered_map<Key, Entry, KeyHash> entries;
		std::array<std::map<uint64, QString>, 3> byKind;
		std::map<FullMsgId, std::vector<Key>> owned;
	};

	[[nodiscard]] LaneState &lane(Lane which);
	[[nodiscard]] bool inFlight(const Key &key) const;
	[[nodiscard]] bool needsRequest(const Key &key);
	void addOwner(const Key &key, FullMsgId owner, Lane which);
	void trimUnread();
	void dropFromLane(LaneState &state, const Key &key);
	void dropFromLanes(const Key &key);
	void applyDefaultPacing();
	void delayFirstRequests();
	void expireBudgets(crl::time now);
	void pause(crl::time wait);
	[[nodiscard]] crl::time readyAt(Kind kind) const;
	[[nodiscard]] std::optional<Key> pick(
		const LaneState &state,
		crl::time now,
		crl::time &earliest) const;
	void pump();
	void send(Key key);
	void finish(const Key &key, CheckResult result);

	const not_null<Main::Session*> _session;
	Request _request;
	std::array<LaneState, 2> _lanes;
	std::unordered_set<Key, KeyHash> _tried;
	std::optional<Key> _inFlight;
	bool _inFlightIgnored = false;
	uint64 _order = 0;
	std::array<crl::time, 3> _interval = {};
	std::array<crl::time, 3> _nextAllowed = {};
	std::array<std::deque<crl::time>, 3> _sent;
	std::array<int, 3> _budget = {};
	crl::time _budgetWindow = 0;
	crl::time _floodMargin = 0;
	crl::time _floodCooldown = 0;
	crl::time _pausedUntil = 0;
	base::Timer _timer;

};

[[nodiscard]] Checker &CheckerFor(not_null<Main::Session*> session);
[[nodiscard]] Checker *CheckerIf(not_null<Main::Session*> session);

using RequestFactory = Fn<Request(not_null<Main::Session*> session)>;
void SetRequestFactoryForTest(RequestFactory factory);

} // namespace AyuFeatures::LinkHealth
