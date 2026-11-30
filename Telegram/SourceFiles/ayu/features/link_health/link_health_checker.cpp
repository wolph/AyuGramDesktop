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
#include <map>
#include <memory>

namespace AyuFeatures::LinkHealth {
namespace {

constexpr auto kInviteInterval = crl::time(5000);
constexpr auto kNameInterval = crl::time(20000);
constexpr auto kFloodMargin = crl::time(5000);

[[nodiscard]] crl::time FloodWaitFrom(const MTP::Error &error) {
	const auto &type = error.type();
	const auto seconds = type.mid(type.lastIndexOf(QChar('_')) + 1).toInt();
	return crl::time(std::max(seconds, 1)) * 1000;
}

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

Checker::Checker(not_null<Main::Session*> session, Request request)
: _session(session)
, _request(request ? std::move(request) : MakeServerRequest(session))
, _floodMargin(kFloodMargin)
, _timer([=] { pump(); }) {
	_interval[int(Kind::Invite)] = kInviteInterval;
	_interval[int(Kind::Name)] = kNameInterval;
}

std::vector<Checker::Entry> &Checker::lane(Lane which) {
	return _lanes[int(which)];
}

bool Checker::inFlight(Kind kind, const QString &identity) const {
	return std::find(_inFlight.begin(), _inFlight.end(), Key{ kind, identity })
		!= _inFlight.end();
}

bool Checker::wasTried(Kind kind, const QString &identity) const {
	return std::find(_tried.begin(), _tried.end(), Key{ kind, identity })
		!= _tried.end();
}

void Checker::markTried(Kind kind, const QString &identity) {
	if (!wasTried(kind, identity)) {
		_tried.push_back({ kind, identity });
	}
}

void Checker::want(
		Kind kind,
		const QString &identity,
		FullMsgId owner,
		Lane which) {
	if (kind == Kind::Other
		|| identity.isEmpty()
		|| wasTried(kind, identity)) {
		return;
	}
	if (!inFlight(kind, identity)) {
		auto &store = Store::Instance();
		if (!NeedsCheck(
				kind,
				store.status(kind, identity),
				store.checkedAt(kind, identity),
				base::unixtime::now())) {
			return;
		}
		if (kind == Kind::Name) {
			if (const auto peer = _session->data().peerByUsername(identity)) {
				store.setStatus(kind, identity, StatusFromPeer(peer));
				markTried(kind, identity);
				return;
			}
		}
	}
	addOwner(kind, identity, owner, which);
	pump();
}

void Checker::addOwner(
		Kind kind,
		const QString &identity,
		FullMsgId owner,
		Lane which) {
	auto &entries = lane(which);
	const auto i = std::find_if(entries.begin(), entries.end(), [&](
			const Entry &entry) {
		return entry.kind == kind && entry.identity == identity;
	});
	if (i == entries.end()) {
		entries.push_back({ kind, identity, { owner } });
	} else if (std::find(i->owners.begin(), i->owners.end(), owner)
		== i->owners.end()) {
		i->owners.push_back(owner);
	}
}

void Checker::release(FullMsgId owner, Lane which) {
	auto &entries = lane(which);
	for (auto &entry : entries) {
		entry.owners.erase(
			std::remove(entry.owners.begin(), entry.owners.end(), owner),
			entry.owners.end());
	}
	entries.erase(
		std::remove_if(entries.begin(), entries.end(), [](const Entry &entry) {
			return entry.owners.empty();
		}),
		entries.end());
}

void Checker::dropFromLanes(Kind kind, const QString &identity) {
	for (auto &entries : _lanes) {
		entries.erase(
			std::remove_if(entries.begin(), entries.end(), [&](
					const Entry &entry) {
				return entry.kind == kind && entry.identity == identity;
			}),
			entries.end());
	}
}

void Checker::resolved(Kind kind, const QString &identity) {
	dropFromLanes(kind, identity);
	markTried(kind, identity);
	if (inFlight(kind, identity)) {
		_inFlightIgnored = true;
	}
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
}

int Checker::pendingForTest() const {
	auto keys = std::vector<Key>();
	for (const auto &entries : _lanes) {
		for (const auto &entry : entries) {
			const auto key = Key{ entry.kind, entry.identity };
			if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
				keys.push_back(key);
			}
		}
	}
	return int(keys.size());
}

void Checker::pump() {
	_timer.cancel();
	if (!_inFlight.empty()) {
		return;
	}
	const auto now = crl::now();
	auto earliest = crl::time(-1);
	for (const auto which : { Lane::Screen, Lane::Unread }) {
		const auto &entries = lane(which);
		for (auto i = entries.rbegin(); i != entries.rend(); ++i) {
			const auto ready = std::max(
				_pausedUntil,
				_nextAllowed[int(i->kind)]);
			if (ready <= now) {
				send(i->kind, i->identity);
				return;
			} else if (earliest < 0 || ready < earliest) {
				earliest = ready;
			}
		}
	}
	if (earliest >= 0) {
		_timer.callOnce(earliest - now);
	}
}

void Checker::send(Kind kind, const QString &identity) {
	_inFlight.push_back({ kind, identity });
	_inFlightIgnored = false;
	_nextAllowed[int(kind)] = crl::now() + _interval[int(kind)];
	_request(kind, identity, crl::guard(this, [=](CheckResult result) {
		finish(kind, identity, result);
	}));
}

void Checker::finish(
		Kind kind,
		const QString &identity,
		CheckResult result) {
	_inFlight.clear();
	const auto ignored = base::take(_inFlightIgnored);
	if (result.floodWait > 0) {
		const auto now = crl::now();
		_pausedUntil = std::max(
			_pausedUntil,
			now + result.floodWait + _floodMargin);
		_interval[int(kind)] *= 2;
		_nextAllowed[int(kind)] = now + _interval[int(kind)];
	} else {
		dropFromLanes(kind, identity);
		markTried(kind, identity);
		if (!ignored && result.status != Status::Unchecked) {
			Store::Instance().setStatus(kind, identity, result.status);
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
