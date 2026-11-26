/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "info/media/info_media_scan.h"

class HistoryItem;

namespace Core {
class FileLocation;
} // namespace Core

namespace Main {
class Session;
} // namespace Main

namespace Info::Media {

struct BulkDownloadState {
	int total = 0;
	int done = 0;
	int failed = 0;
	int64 bytesTotal = 0;
	int64 bytesDone = 0;
	bool running = false;

	friend inline bool operator==(
		const BulkDownloadState &,
		const BulkDownloadState &) = default;
};

struct BulkDownloadKey {
	PeerId peerId;
	MsgId topicRootId;
	PeerId monoforumPeerId;
	PeerId migratedPeerId;

	friend inline auto operator<=>(
		const BulkDownloadKey &,
		const BulkDownloadKey &) = default;
};

class BulkDownload final : public base::has_weak_ptr {
public:
	explicit BulkDownload(not_null<Main::Session*> session);
	~BulkDownload();

	void start(std::vector<ScanEntry> entries, const QString &folder);
	void cancel();
	void retryFailed();
	void dismiss();

	[[nodiscard]] BulkDownloadState state() const;
	[[nodiscard]] rpl::producer<BulkDownloadState> stateValue() const;
	[[nodiscard]] QString folder() const;
	[[nodiscard]] uint64 startOrder() const;

private:
	struct Job;

	void run(std::vector<ScanEntry> entries);
	void publish();
	void showResultToast();
	void pump();
	void launch(const ScanEntry &entry);
	void resolveItem(uint64 id);
	void processItem(uint64 id, not_null<HistoryItem*> item);
	void processDocument(uint64 id);
	void processPhoto(uint64 id);
	void savePhoto(uint64 id);
	void startDocumentLoad(uint64 id);
	void copyLocal(uint64 id, const Core::FileLocation &source);
	void finishFile(uint64 id);
	void succeed(uint64 id);
	void fail(uint64 id);
	void stopJob(Job &job);
	void stopAll();
	[[nodiscard]] Job *findJob(uint64 id) const;

	const not_null<Main::Session*> _session;
	QString _folder;
	std::deque<ScanEntry> _queue;
	std::vector<ScanEntry> _failedEntries;
	base::flat_map<uint64, std::unique_ptr<Job>> _jobs;
	uint64 _nextJobId = 0;
	uint64 _startOrder = 0;
	bool _pumping = false;
	bool _announceResult = false;
	BulkDownloadState _current;
	rpl::variable<BulkDownloadState> _state;
	rpl::lifetime _lifetime;

};

struct BulkDownloadRun {
	BulkDownloadKey key;
	not_null<BulkDownload*> download;
};

[[nodiscard]] BulkDownloadKey BulkDownloadKeyFor(const ScanKey &key);
[[nodiscard]] not_null<BulkDownload*> LookupBulkDownload(
	not_null<Main::Session*> session,
	const BulkDownloadKey &key);
[[nodiscard]] std::vector<BulkDownloadRun> BulkDownloadRuns(
	not_null<Main::Session*> session);
[[nodiscard]] rpl::producer<> BulkDownloadsChanged(
	not_null<Main::Session*> session);

[[nodiscard]] QString BulkExtension(
	const QString &fileName,
	const QString &mime);
[[nodiscard]] bool BulkFolderWritable(const QString &folder);

[[nodiscard]] QString BulkFileName(
	TimeId date,
	MsgId id,
	const QString &originalName,
	const QString &extension);

enum class ExistingFile {
	Missing,
	SameSize,
	OtherSize,
};

[[nodiscard]] QString ResolveBulkPath(
	const QString &folder,
	const QString &name,
	int64 expectedSize);

} // namespace Info::Media
