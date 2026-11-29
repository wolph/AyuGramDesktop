// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/dead_chats/dead_chats_leave.h"

#include "apiwrap.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_histories.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "main/main_session.h"

#include <map>
#include <memory>

namespace AyuFeatures::DeadChats {
namespace {

[[nodiscard]] bool IsGoneError(const QString &type) {
	return (type == u"USER_NOT_PARTICIPANT"_q)
		|| (type == u"CHANNEL_PRIVATE"_q)
		|| (type == u"CHANNEL_INVALID"_q);
}

void LeaveChannel(
		not_null<Main::Session*> session,
		not_null<ChannelData*> channel,
		Fn<void(bool ok)> done) {
	const auto finish = [=](bool ok) {
		if (ok) {
			session->data().deleteConversationLocally(channel);
		}
		done(ok);
	};
	channel->ptsSetWaitingForShortPoll(-1);
	session->api().request(MTPchannels_LeaveChannel(
		channel->inputChannel()
	)).done([=](const MTPUpdates &result) {
		session->api().applyUpdates(result);
		finish(true);
	}).fail([=](const MTP::Error &error) {
		finish(IsGoneError(error.type()));
	}).send();
}

void LeaveChat(
		not_null<Main::Session*> session,
		not_null<ChatData*> chat,
		Fn<void(bool ok)> done) {
	const auto finish = [=] {
		session->data().histories().deleteAllMessages(
			session->data().history(chat),
			MsgId(0),
			false,
			false);
		session->data().deleteConversationLocally(chat);
		done(true);
	};
	session->api().request(MTPmessages_DeleteChatUser(
		MTP_flags(0),
		chat->inputChat(),
		session->user()->inputUser()
	)).done([=](const MTPUpdates &result) {
		session->api().applyUpdates(result);
		finish();
	}).fail([=] {
		finish();
	}).send();
}

void DeleteUserChat(
		not_null<Main::Session*> session,
		not_null<UserData*> user,
		Fn<void(bool ok)> done) {
	if (!user->isInaccessible()) {
		done(false);
		return;
	}
	session->api().deleteConversation(user, false);
	done(true);
}

[[nodiscard]] LeaveOne DefaultLeaveOne(not_null<Main::Session*> session) {
	return [=](not_null<PeerData*> peer, Fn<void(bool ok)> done) {
		if (const auto channel = peer->asChannel()) {
			LeaveChannel(session, channel, std::move(done));
		} else if (const auto chat = peer->asChat()) {
			LeaveChat(session, chat, std::move(done));
		} else if (const auto user = peer->asUser()) {
			DeleteUserChat(session, user, std::move(done));
		} else {
			done(false);
		}
	};
}

using QueueRegistry = std::map<
	not_null<Main::Session*>,
	std::unique_ptr<LeaveQueue>>;

[[nodiscard]] QueueRegistry &Registry() {
	static auto registry = QueueRegistry();
	return registry;
}

} // namespace

LeaveQueue::LeaveQueue(
	not_null<Main::Session*> session,
	LeaveOne leaveOne)
: _leaveOne(leaveOne ? std::move(leaveOne) : DefaultLeaveOne(session)) {
}

bool LeaveQueue::running() const {
	return _running;
}

void LeaveQueue::start(std::vector<not_null<PeerData*>> peers) {
	if (_running) {
		return;
	}
	if (peers.empty()) {
		_finished.fire({});
		return;
	}
	_running = true;
	_result = LeaveResult();
	_pending.assign(peers.begin(), peers.end());
	next();
}

rpl::producer<LeaveResult> LeaveQueue::finished() const {
	return _finished.events();
}

void LeaveQueue::next() {
	if (_pending.empty()) {
		finish();
		return;
	}
	const auto peer = _pending.front();
	_pending.pop_front();
	const auto answered = std::make_shared<bool>(false);
	_leaveOne(peer, crl::guard(this, [=](bool ok) {
		if (std::exchange(*answered, true)) {
			return;
		}
		++(ok ? _result.left : _result.failed);
		crl::on_main(this, [=] {
			next();
		});
	}));
}

void LeaveQueue::finish() {
	_running = false;
	_finished.fire_copy(_result);
}

not_null<LeaveQueue*> LookupLeaveQueue(not_null<Main::Session*> session) {
	auto &registry = Registry();
	auto i = registry.find(session);
	if (i == end(registry)) {
		session->lifetime().add([=] {
			Registry().erase(session);
		});
		i = registry.emplace(
			session,
			std::make_unique<LeaveQueue>(session)).first;
	}
	return i->second.get();
}

} // namespace AyuFeatures::DeadChats
