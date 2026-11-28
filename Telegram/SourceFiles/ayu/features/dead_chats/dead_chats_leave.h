// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/weak_ptr.h"
#include "data/data_peer.h"

#include <rpl/event_stream.h>

#include <deque>
#include <vector>

namespace Main {
class Session;
} // namespace Main

namespace AyuFeatures::DeadChats {

struct LeaveResult {
	int left = 0;
	int failed = 0;
};

using LeaveOne = Fn<void(not_null<PeerData*> peer, Fn<void(bool ok)> done)>;

class LeaveQueue final : public base::has_weak_ptr {
public:
	explicit LeaveQueue(
		not_null<Main::Session*> session,
		LeaveOne leaveOne = nullptr);

	[[nodiscard]] bool running() const;
	void start(std::vector<not_null<PeerData*>> peers);

	[[nodiscard]] rpl::producer<LeaveResult> finished() const;

private:
	void next();
	void finish();

	const LeaveOne _leaveOne;
	rpl::event_stream<LeaveResult> _finished;
	std::deque<not_null<PeerData*>> _pending;
	LeaveResult _result;
	bool _running = false;

};

[[nodiscard]] not_null<LeaveQueue*> LookupLeaveQueue(
	not_null<Main::Session*> session);

} // namespace AyuFeatures::DeadChats
