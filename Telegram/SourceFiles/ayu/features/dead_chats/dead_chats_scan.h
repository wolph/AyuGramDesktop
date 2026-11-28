// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/dead_chats/dead_chats.h"
#include "base/flat_map.h"
#include "base/weak_ptr.h"
#include "mtproto/sender.h"

#include <deque>

namespace Main {
class Session;
} // namespace Main

namespace Dialogs {
class MainList;
} // namespace Dialogs

namespace AyuFeatures::DeadChats {

struct ScanState {
	int total = 0;
	int checked = 0;
	int notChecked = 0;
	bool done = false;
	std::vector<Entry> dead;
};

using Fetch = Fn<void(
	std::vector<not_null<PeerData*>> batch,
	Fn<void()> done,
	Fn<void(QString)> fail)>;

using ListSource = Fn<not_null<Dialogs::MainList*>()>;

class Scan final : public base::has_weak_ptr {
public:
	explicit Scan(
		not_null<Main::Session*> session,
		Fetch fetch = nullptr,
		ListSource list = nullptr);

	void start();
	void startWith(std::vector<not_null<PeerData*>> candidates);

	[[nodiscard]] rpl::producer<ScanState> stateValue() const;

private:
	using Batch = std::vector<not_null<PeerData*>>;

	void checkListsLoaded();
	void processNext();
	void fetchNext(Batch batch);
	void batchDone(const Batch &batch);
	void batchFailed(Batch batch, const QString &type);
	void publish();
	void finish();
	void fetchFromServer(
		Batch batch,
		Fn<void()> done,
		Fn<void(QString)> fail);

	const not_null<Main::Session*> _session;
	const Fetch _fetch;
	const ListSource _list;
	MTP::Sender _api;
	rpl::variable<ScanState> _state;
	base::flat_map<not_null<PeerData*>, Probe> _probes;
	std::vector<not_null<PeerData*>> _candidates;
	std::deque<Batch> _queue;
	bool _loading = false;
	bool _running = false;
	bool _busy = false;
	rpl::lifetime _lifetime;

};

[[nodiscard]] std::vector<not_null<PeerData*>> CollectCandidates(
	not_null<Main::Session*> session);
[[nodiscard]] std::vector<not_null<PeerData*>> CollectCandidates(
	not_null<Dialogs::MainList*> list);

} // namespace AyuFeatures::DeadChats
