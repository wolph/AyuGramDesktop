// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/link_health/link_health_checker.h"

#include "base/unixtime.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "mtproto/sender.h"

#include <algorithm>
#include <limits>
#include <map>
#include <memory>

namespace AyuFeatures::LinkHealth {
namespace {

constexpr auto kInviteInterval = crl::time(60000);
constexpr auto kNameInterval = crl::time(20000);
constexpr auto kFloodMargin = crl::time(5000);
constexpr auto kFloodCooldown = crl::time(30 * 60 * 1000);
constexpr auto kInviteBudgetPerHour = 20;
constexpr auto kNameBudgetPerHour = 30;
constexpr auto kBudgetWindow = crl::time(3600 * 1000);
constexpr auto kUnreadLaneLimit = 500;

[[nodiscard]] CheckResult FromError(
		const MTP::Error &error,
		Status (*map)(const MTP::Error &)) {
	if (MTP::IsFloodError(error)) {
		return { .floodWait = FloodWaitFrom(error) };
	}
	return { .status = map(error) };
}

[[nodiscard]] std::map<Main::Session*, std::unique_ptr<Checker>> &Checkers() {
	static auto result = std::map<
		Main::Session*,
		std::unique_ptr<Checker>>();
	return result;
}

[[nodiscard]] RequestFactory &TestRequestFactory() {
	static auto result = RequestFactory();
	return result;
}

} // namespace

Request MakeServerRequest(not_null<Main::Session*> session) {
	const auto sender = std::make_shared<MTP::Sender>(&session->mtp());
	return [=](
			Kind kind,
			QString identity,
			Fn<void(CheckResult)> done) {
		if (kind == Kind::Invite) {
			sender->request(MTPmessages_CheckChatInvite(
				MTP_string(identity)
			)).done([=](const MTPChatInvite &result) {
				done({ .status = StatusFromInvite(result) });
			}).fail([=](const MTP::Error &error) {
				done(FromError(error, StatusFromInviteError));
			}).handleFloodErrors().send();
		} else if (kind == Kind::Name) {
			sender->request(MTPcontacts_ResolveUsername(
				MTP_flags(0),
				MTP_string(identity),
				MTP_string()
			)).done([=](const MTPcontacts_ResolvedPeer &result) {
				const auto &data = result.data();
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				const auto peer = session->data().peerLoaded(
					peerFromMTP(data.vpeer()));
				done({
					.status = peer
						? StatusFromPeer(peer)
						: Status::Unchecked,
				});
			}).fail([=](const MTP::Error &error) {
				done(FromError(error, StatusFromNameError));
			}).handleFloodErrors().send();
		} else {
			done({});
		}
	};
}

size_t Checker::KeyHash::operator()(const Key &key) const {
	return qHash(key.identity, size_t(key.kind));
}

Checker::Checker(not_null<Main::Session*> session, Request request)
: _session(session)
, _request(request ? std::move(request) : MakeServerRequest(session))
, _timer([=] { pump(); }) {
	applyDefaultPacing();
}

void Checker::applyDefaultPacing() {
	_interval[int(Kind::Invite)] = kInviteInterval;
	_interval[int(Kind::Name)] = kNameInterval;
	_budget[int(Kind::Invite)] = kInviteBudgetPerHour;
	_budget[int(Kind::Name)] = kNameBudgetPerHour;
	_budgetWindow = kBudgetWindow;
	_floodMargin = kFloodMargin;
	_floodCooldown = kFloodCooldown;
	_pausedUntil = 0;
	delayFirstRequests();
}

void Checker::delayFirstRequests() {
	const auto now = crl::now();
	for (const auto kind : { Kind::Invite, Kind::Name }) {
		_nextAllowed[int(kind)] = now + _interval[int(kind)];
	}
}

Checker::LaneState &Checker::lane(Lane which) {
	return _lanes[int(which)];
}

bool Checker::inFlight(const Key &key) const {
	return _inFlight && (*_inFlight == key);
}

bool Checker::needsRequest(const Key &key) {
	auto &store = Store::Instance();
	if (!NeedsCheck(
			key.kind,
			store.status(key.kind, key.identity),
			store.checkedAt(key.kind, key.identity),
			base::unixtime::now())) {
		return false;
	} else if (key.kind != Kind::Name) {
		return true;
	}
	const auto peer = _session->data().peerByUsername(key.identity);
	if (!peer) {
		return true;
	}
	store.setStatus(key.kind, key.identity, StatusFromPeer(peer));
	_tried.emplace(key);
	return false;
}

void Checker::want(
		Kind kind,
		const QString &identity,
		FullMsgId owner,
		Lane which) {
	if (((kind != Kind::Invite) && (kind != Kind::Name))
		|| identity.isEmpty()
		|| (which == Lane::Unread && kind == Kind::Name)) {
		return;
	}
	const auto key = Key{ kind, identity };
	if (_tried.contains(key)) {
		return;
	} else if (!inFlight(key) && !needsRequest(key)) {
		return;
	}
	addOwner(key, owner, which);
	pump();
}

void Checker::addOwner(const Key &key, FullMsgId owner, Lane which) {
	auto &state = lane(which);
	auto i = state.entries.find(key);
	if (i == end(state.entries)) {
		const auto order = ++_order;
		i = state.entries.emplace(key, Entry{ .order = order }).first;
		state.byKind[int(key.kind)].emplace(order, key.identity);
	}
	if (i->second.owners.emplace(owner).second) {
		state.owned[owner].push_back(key);
	}
	if (which == Lane::Unread) {
		trimUnread();
	}
}

void Checker::trimUnread() {
	auto &state = lane(Lane::Unread);
	while (int(state.entries.size()) > kUnreadLaneLimit) {
		auto oldest = std::optional<Key>();
		auto order = std::numeric_limits<uint64>::max();
		for (auto kind = 0; kind != int(state.byKind.size()); ++kind) {
			const auto &list = state.byKind[kind];
			if (!list.empty() && list.begin()->first < order) {
				order = list.begin()->first;
				oldest = Key{ Kind(kind), list.begin()->second };
			}
		}
		if (!oldest) {
			return;
		}
		dropFromLane(state, *oldest);
	}
}

void Checker::dropFromLane(LaneState &state, const Key &key) {
	const auto i = state.entries.find(key);
	if (i == end(state.entries)) {
		return;
	}
	for (const auto &owner : i->second.owners) {
		const auto j = state.owned.find(owner);
		if (j == end(state.owned)) {
			continue;
		}
		auto &keys = j->second;
		keys.erase(ranges::remove(keys, key), end(keys));
		if (keys.empty()) {
			state.owned.erase(j);
		}
	}
	state.byKind[int(key.kind)].erase(i->second.order);
	state.entries.erase(i);
}

void Checker::dropFromLanes(const Key &key) {
	for (auto &state : _lanes) {
		dropFromLane(state, key);
	}
}

void Checker::release(FullMsgId owner, Lane which) {
	auto &state = lane(which);
	const auto j = state.owned.find(owner);
	if (j == end(state.owned)) {
		return;
	}
	const auto keys = std::move(j->second);
	state.owned.erase(j);
	for (const auto &key : keys) {
		const auto i = state.entries.find(key);
		if (i == end(state.entries)) {
			continue;
		}
		i->second.owners.remove(owner);
		if (i->second.owners.empty()) {
			state.byKind[int(key.kind)].erase(i->second.order);
			state.entries.erase(i);
		}
	}
}

void Checker::resolved(Kind kind, const QString &identity) {
	const auto key = Key{ kind, identity };
	dropFromLanes(key);
	_tried.emplace(key);
	if (inFlight(key)) {
		_inFlightIgnored = true;
	}
}

void Checker::flood(crl::time wait) {
	pause(wait);
	pump();
}

void Checker::pause(crl::time wait) {
	const auto length = std::max(wait + _floodMargin, _floodCooldown);
	_pausedUntil = std::max(_pausedUntil, crl::now() + length);
}

void Checker::setRequestForTest(Request request) {
	_request = std::move(request);
}

void Checker::setIntervalsForTest(
		crl::time invite,
		crl::time name,
		crl::time floodMargin) {
	_interval[int(Kind::Invite)] = invite;
	_interval[int(Kind::Name)] = name;
	_floodMargin = floodMargin;
	delayFirstRequests();
	pump();
}

void Checker::setBudgetsForTest(int invites, int names, crl::time window) {
	_budget[int(Kind::Invite)] = invites;
	_budget[int(Kind::Name)] = names;
	_budgetWindow = window;
}

void Checker::setFloodCooldownForTest(crl::time cooldown) {
	_floodCooldown = cooldown;
}

void Checker::resetPacingForTest() {
	applyDefaultPacing();
	pump();
}

crl::time Checker::pausedUntilForTest() const {
	return _pausedUntil;
}

int Checker::pendingForTest() const {
	const auto &screen = _lanes[int(Lane::Screen)].entries;
	auto result = int(screen.size());
	for (const auto &[key, entry] : _lanes[int(Lane::Unread)].entries) {
		if (!screen.contains(key)) {
			++result;
		}
	}
	return result;
}

bool Checker::queuedForTest(Kind kind, const QString &identity) const {
	const auto key = Key{ kind, identity };
	return ranges::any_of(_lanes, [&](const LaneState &state) {
		return state.entries.contains(key);
	});
}

void Checker::expireBudgets(crl::time now) {
	for (auto &sent : _sent) {
		while (!sent.empty() && (sent.front() + _budgetWindow <= now)) {
			sent.pop_front();
		}
	}
}

crl::time Checker::readyAt(Kind kind) const {
	const auto index = int(kind);
	const auto result = std::max(_pausedUntil, _nextAllowed[index]);
	const auto &sent = _sent[index];
	if (sent.empty() || int(sent.size()) < _budget[index]) {
		return result;
	}
	return std::max(result, sent.front() + _budgetWindow);
}

std::optional<Checker::Key> Checker::pick(
		const LaneState &state,
		crl::time now,
		crl::time &earliest) const {
	auto result = std::optional<Key>();
	auto newest = uint64(0);
	for (const auto kind : { Kind::Invite, Kind::Name }) {
		const auto &list = state.byKind[int(kind)];
		if (list.empty()) {
			continue;
		}
		const auto ready = readyAt(kind);
		if (ready > now) {
			if (earliest < 0 || ready < earliest) {
				earliest = ready;
			}
			continue;
		}
		const auto &[order, identity] = *list.rbegin();
		if (!result || order > newest) {
			result = Key{ kind, identity };
			newest = order;
		}
	}
	return result;
}

void Checker::pump() {
	_timer.cancel();
	if (_inFlight) {
		return;
	}
	const auto now = crl::now();
	expireBudgets(now);
	auto earliest = crl::time(-1);
	for (const auto which : { Lane::Screen, Lane::Unread }) {
		if (auto key = pick(lane(which), now, earliest)) {
			send(std::move(*key));
			return;
		}
	}
	if (earliest >= 0) {
		_timer.callOnce(earliest - now);
	}
}

void Checker::send(Key key) {
	const auto now = crl::now();
	_inFlight = key;
	_inFlightIgnored = false;
	_nextAllowed[int(key.kind)] = now + _interval[int(key.kind)];
	_sent[int(key.kind)].push_back(now);
	const auto kind = key.kind;
	const auto identity = key.identity;
	_request(kind, identity, crl::guard(this, [=](CheckResult result) {
		finish(Key{ kind, identity }, result);
	}));
}

void Checker::finish(const Key &key, CheckResult result) {
	_inFlight = std::nullopt;
	const auto ignored = base::take(_inFlightIgnored);
	if (result.floodWait > 0) {
		const auto now = crl::now();
		pause(result.floodWait);
		_interval[int(key.kind)] *= 2;
		_nextAllowed[int(key.kind)] = now + _interval[int(key.kind)];
	} else {
		dropFromLanes(key);
		_tried.emplace(key);
		if (!ignored && result.status != Status::Unchecked) {
			Store::Instance().setStatus(key.kind, key.identity, result.status);
		}
	}
	pump();
}

Checker &CheckerFor(not_null<Main::Session*> session) {
	auto &checkers = Checkers();
	auto i = checkers.find(session);
	if (i == checkers.end()) {
		const auto &factory = TestRequestFactory();
		i = checkers.emplace(
			session.get(),
			std::make_unique<Checker>(
				session,
				factory ? factory(session) : nullptr)).first;
		session->lifetime().add([=] {
			Checkers().erase(session.get());
		});
	}
	return *i->second;
}

Checker *CheckerIf(not_null<Main::Session*> session) {
	const auto &checkers = Checkers();
	const auto i = checkers.find(session);
	return (i != checkers.end()) ? i->second.get() : nullptr;
}

void SetRequestFactoryForTest(RequestFactory factory) {
	TestRequestFactory() = std::move(factory);
	for (const auto &[session, checker] : Checkers()) {
		checker->setRequestForTest(TestRequestFactory()
			? TestRequestFactory()(session)
			: MakeServerRequest(session));
	}
}

} // namespace AyuFeatures::LinkHealth
