/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_bulk_download.h"

#include "apiwrap.h"
#include "base/unixtime.h"
#include "core/file_location.h"
#include "core/mime_type.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_media_types.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "storage/file_download_mtproto.h"
#include "ui/image/image.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QTemporaryFile>

#include <atomic>

namespace Info::Media {
namespace {

constexpr auto kMaxFileNameLength = 150;
constexpr auto kMaxNameAttempts = 1000;
constexpr auto kMaxExtensionLength = 16;
constexpr auto kMaxInFlight = 2;
constexpr auto kMessageFetchAttempts = 2;
const auto kPartSuffix = u".part"_q;
const auto kPhotoExtension = u".jpg"_q;

uint64 BulkStartCounter = 0;

struct BulkRegistry {
	rpl::event_stream<> changed;
	std::map<BulkDownloadKey, std::unique_ptr<BulkDownload>> map;
	rpl::lifetime lifetime;
};

[[nodiscard]] BulkRegistry &RegistryFor(not_null<Main::Session*> session) {
	static auto registries = std::map<not_null<Main::Session*>, BulkRegistry>();
	const auto i = registries.find(session);
	if (i != end(registries)) {
		return i->second;
	}
	session->lifetime().add([=] {
		registries.erase(session);
	});
	return registries[session];
}

[[nodiscard]] QString SanitizeFileName(QString name) {
	const auto reserved = u"<>:\"/\\|?*"_q;
	for (auto &ch : name) {
		if (ch.unicode() < 0x20 || reserved.contains(ch)) {
			ch = '_';
		}
	}
	return name;
}

[[nodiscard]] QString ChopTrailingDots(QString name) {
	while (name.endsWith('.') || name.endsWith(' ')) {
		name.chop(1);
	}
	return name;
}

[[nodiscard]] QString TruncateName(QString name, int limit) {
	if (name.size() <= limit) {
		return name;
	}
	name.truncate(limit);
	if (!name.isEmpty() && name.at(name.size() - 1).isHighSurrogate()) {
		name.chop(1);
	}
	return name;
}

[[nodiscard]] QString JoinPath(const QString &folder, const QString &name) {
	return folder.endsWith('/') ? (folder + name) : (folder + '/' + name);
}

[[nodiscard]] ExistingFile ExistingFileFor(
		const QString &path,
		int64 expectedSize) {
	const auto info = QFileInfo(path);
	if (!info.exists()) {
		return QFileInfo::exists(path + kPartSuffix)
			? ExistingFile::OtherSize
			: ExistingFile::Missing;
	}
	return (info.isFile() && info.size() == expectedSize)
		? ExistingFile::SameSize
		: ExistingFile::OtherSize;
}

[[nodiscard]] QString CleanExtension(const QString &extension) {
	const auto result = ChopTrailingDots(
		SanitizeFileName(extension.trimmed()));
	const auto valid = result.startsWith('.')
		&& (result.size() > 1)
		&& (result.size() <= kMaxExtensionLength + 1);
	return valid ? result : QString();
}

[[nodiscard]] bool WriteNewFile(const QString &path, const QByteArray &bytes) {
	auto file = QFile(path);
	return file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
		&& (file.write(bytes) == bytes.size());
}

} // namespace

QString BulkExtension(const QString &fileName, const QString &mime) {
	const auto dot = fileName.lastIndexOf('.');
	if (dot > 0) {
		if (const auto result = CleanExtension(fileName.mid(dot))
			; !result.isEmpty()) {
			return result;
		}
	}
	const auto patterns = Core::MimeTypeForName(mime).globPatterns();
	return patterns.isEmpty()
		? QString()
		: CleanExtension(patterns.front().mid(1));
}

bool BulkFolderWritable(const QString &folder) {
	if (!QDir().mkpath(folder)) {
		return false;
	}
	auto probe = QTemporaryFile(JoinPath(folder, u".bulk-probe-XXXXXX"_q));
	return probe.open() && (probe.write("1", 1) == 1);
}

QString BulkFileName(
		TimeId date,
		MsgId id,
		const QString &originalName,
		const QString &extension) {
	const auto prefix = base::unixtime::parse(date).toString(
		u"yyyy-MM-dd_HH-mm-ss"_q) + '_' + QString::number(id.bare);
	auto original = ChopTrailingDots(SanitizeFileName(originalName));
	if (original.endsWith(extension, Qt::CaseInsensitive)) {
		original.chop(extension.size());
	}
	const auto stem = original.isEmpty()
		? prefix
		: (prefix + '_' + original);
	const auto limit = kMaxFileNameLength - int(extension.size());
	return ChopTrailingDots(TruncateName(stem, limit)) + extension;
}

QString ResolveBulkPath(
		const QString &folder,
		const QString &name,
		int64 expectedSize) {
	const auto dot = name.lastIndexOf('.');
	const auto base = (dot > 0) ? name.left(dot) : name;
	const auto extension = (dot > 0) ? name.mid(dot) : QString();
	for (auto index = 0; index != kMaxNameAttempts; ++index) {
		const auto path = JoinPath(folder, index
			? (base + u" (%1)"_q.arg(index) + extension)
			: name);
		switch (ExistingFileFor(path, expectedSize)) {
		case ExistingFile::Missing: return path;
		case ExistingFile::SameSize: return QString();
		case ExistingFile::OtherSize: break;
		}
	}
	return QString();
}

struct BulkDownload::Job {
	ScanEntry entry;
	QString target;
	QString part;
	DocumentData *document = nullptr;
	PhotoData *photo = nullptr;
	std::shared_ptr<Data::PhotoMedia> photoMedia;
	std::shared_ptr<std::atomic<bool>> copyStopped;
	std::unique_ptr<FileLoader> loader;
	int fetches = 0;
	bool startedPhotoLoad = false;
	rpl::lifetime lifetime;
};

BulkDownload::BulkDownload(not_null<Main::Session*> session)
: _session(session) {
	_session->data().sessionDataAboutToBeCleared(
	) | rpl::on_next([=] {
		cancel();
	}, _lifetime);
}

BulkDownload::~BulkDownload() {
	stopAll();
}

void BulkDownload::start(
		std::vector<ScanEntry> entries,
		const QString &folder) {
	if (_current.running) {
		return;
	}
	_folder = folder;
	_startOrder = ++BulkStartCounter;
	_failedEntries.clear();
	_current = BulkDownloadState{ .total = int(entries.size()) };
	for (const auto &entry : entries) {
		_current.bytesTotal += entry.size;
	}
	run(std::move(entries));
}

void BulkDownload::retryFailed() {
	if (_current.running || _failedEntries.empty()) {
		return;
	}
	auto entries = base::take(_failedEntries);
	_current.failed -= int(entries.size());
	run(std::move(entries));
}

void BulkDownload::cancel() {
	if (!_current.running) {
		return;
	}
	_announceResult = false;
	stopAll();
	_current.running = false;
	publish();
}

void BulkDownload::dismiss() {
	if (_current.running) {
		return;
	}
	_failedEntries.clear();
	_announceResult = false;
	_current = BulkDownloadState();
	publish();
}

BulkDownloadState BulkDownload::state() const {
	return _state.current();
}

rpl::producer<BulkDownloadState> BulkDownload::stateValue() const {
	return _state.value();
}

QString BulkDownload::folder() const {
	return _folder;
}

uint64 BulkDownload::startOrder() const {
	return _startOrder;
}

void BulkDownload::run(std::vector<ScanEntry> entries) {
	_current.running = true;
	_announceResult = true;
	if (!BulkFolderWritable(_folder)) {
		_current.failed += int(entries.size());
		_failedEntries.insert(
			end(_failedEntries),
			begin(entries),
			end(entries));
		_current.running = false;
		publish();
		return;
	}
	_queue.assign(begin(entries), end(entries));
	pump();
	publish();
}

void BulkDownload::publish() {
	_state = _current;
	if (!_current.running && base::take(_announceResult)) {
		showResultToast();
	}
}

void BulkDownload::showResultToast() {
	const auto &windows = _session->windows();
	if (windows.empty()) {
		return;
	}
	const auto primary = ranges::find_if(windows, [](
			not_null<Window::SessionController*> window) {
		return window->window().isPrimary();
	});
	const auto window = (primary != end(windows))
		? *primary
		: windows.front();
	window->showToast((_current.failed == 0)
		? tr::ayu_MediaFilterDownloadSaved(tr::now, lt_count, _current.done)
		: tr::ayu_MediaFilterDownloadSavedFailed(
			tr::now,
			lt_saved,
			QString::number(_current.done),
			lt_failed,
			QString::number(_current.failed)));
}

void BulkDownload::pump() {
	if (_pumping) {
		return;
	}
	_pumping = true;
	while (_current.running
		&& !_queue.empty()
		&& int(_jobs.size()) < kMaxInFlight) {
		const auto entry = _queue.front();
		_queue.pop_front();
		launch(entry);
	}
	_pumping = false;
	if (_current.running && _queue.empty() && _jobs.empty()) {
		_current.running = false;
		publish();
	}
}

void BulkDownload::launch(const ScanEntry &entry) {
	const auto id = ++_nextJobId;
	auto job = std::make_unique<Job>();
	job->entry = entry;
	_jobs.emplace(id, std::move(job));
	resolveItem(id);
}

BulkDownload::Job *BulkDownload::findJob(uint64 id) const {
	const auto i = _jobs.find(id);
	return (i != end(_jobs)) ? i->second.get() : nullptr;
}

void BulkDownload::resolveItem(uint64 id) {
	const auto job = findJob(id);
	const auto fullId = job->entry.fullId;
	if (const auto item = _session->data().message(fullId)) {
		processItem(id, item);
		return;
	}
	const auto peer = _session->data().peerLoaded(fullId.peer);
	if (!peer || job->fetches >= kMessageFetchAttempts) {
		fail(id);
		return;
	}
	++job->fetches;
	_session->api().requestMessageData(
		peer,
		fullId.msg,
		crl::guard(this, [=] {
			if (findJob(id)) {
				resolveItem(id);
			}
		}));
}

void BulkDownload::processItem(uint64 id, not_null<HistoryItem*> item) {
	const auto job = findJob(id);
	const auto media = item->media();
	job->document = media ? media->document() : nullptr;
	job->photo = media ? media->photo() : nullptr;
	if (!job->document && !job->photo) {
		fail(id);
		return;
	}
	const auto name = job->document
		? BulkFileName(
			job->entry.date,
			job->entry.fullId.msg,
			job->document->filename(),
			BulkExtension(
				job->document->filename(),
				job->document->mimeString()))
		: BulkFileName(
			job->entry.date,
			job->entry.fullId.msg,
			QString(),
			kPhotoExtension);
	job->target = ResolveBulkPath(_folder, name, job->entry.size);
	if (job->target.isEmpty()) {
		succeed(id);
		return;
	}
	job->part = job->target + kPartSuffix;
	if (job->document) {
		processDocument(id);
	} else {
		processPhoto(id);
	}
}

void BulkDownload::processDocument(uint64 id) {
	const auto job = findJob(id);
	const auto document = job->document;
	if (const auto &location = document->location(true); location.check()) {
		copyLocal(id, location);
		return;
	}
	if (const auto media = document->activeMediaView()) {
		if (const auto bytes = media->bytes(); !bytes.isEmpty()) {
			if (WriteNewFile(job->part, bytes)) {
				finishFile(id);
			} else {
				fail(id);
			}
			return;
		}
	}
	startDocumentLoad(id);
}

void BulkDownload::startDocumentLoad(uint64 id) {
	const auto job = findJob(id);
	const auto document = job->document;
	const auto location = document->videoPreloadLocation();
	if (!location.valid()) {
		fail(id);
		return;
	}
	job->loader = std::make_unique<mtpFileLoader>(
		_session,
		location,
		Data::FileOrigin(job->entry.fullId),
		UnknownFileLocation,
		job->part,
		document->size,
		document->size,
		LoadToFileOnly,
		LoadFromCloudOrLocal,
		false,
		document->cacheTag());
	const auto finished = [=] {
		crl::on_main(this, [=] {
			if (findJob(id)) {
				finishFile(id);
			}
		});
	};
	job->loader->updates(
	) | rpl::on_error_done([=](const FileLoader::Error &) {
		finished();
	}, finished, job->lifetime);
	job->loader->start();
}

void BulkDownload::copyLocal(uint64 id, const Core::FileLocation &source) {
	const auto job = findJob(id);
	const auto stopped = std::make_shared<std::atomic<bool>>(false);
	const auto part = job->part;
	const auto done = crl::guard(this, [=](bool ok) {
		const auto job = findJob(id);
		if (!job) {
			return;
		} else if (!ok) {
			fail(id);
		} else if (QFileInfo(part).size() != job->entry.size) {
			QFile::remove(part);
			startDocumentLoad(id);
		} else {
			finishFile(id);
		}
	});
	job->copyStopped = stopped;
	crl::async([=] {
		auto ok = false;
		if (source.accessEnable()) {
			ok = !QFileInfo::exists(part) && QFile::copy(source.name(), part);
			source.accessDisable();
		}
		crl::on_main([=] {
			if (*stopped) {
				QFile::remove(part);
			} else {
				done(ok);
			}
		});
	});
}

void BulkDownload::processPhoto(uint64 id) {
	const auto job = findJob(id);
	const auto photo = job->photo;
	const auto media = job->photoMedia = photo->createMediaView();
	if (media->loaded()) {
		savePhoto(id);
		return;
	}
	job->startedPhotoLoad = !photo->loading(Data::PhotoSize::Large);
	photo->load(Data::PhotoSize::Large, Data::FileOrigin(job->entry.fullId));
	const auto finished = [=] {
		return media->loaded() || !photo->loading(Data::PhotoSize::Large);
	};
	if (finished()) {
		savePhoto(id);
		return;
	}
	rpl::merge(
		_session->downloaderTaskFinished(),
		_session->data().photoLoadProgress(
		) | rpl::filter([=](not_null<PhotoData*> loaded) {
			return (loaded == photo);
		}) | rpl::to_empty
	) | rpl::filter(
		finished
	) | rpl::take(1) | rpl::on_next([=] {
		crl::on_main(this, [=] {
			if (findJob(id)) {
				savePhoto(id);
			}
		});
	}, job->lifetime);
}

void BulkDownload::savePhoto(uint64 id) {
	const auto job = findJob(id);
	const auto media = job->photoMedia.get();
	const auto large = Data::PhotoSize::Large;
	auto saved = false;
	if (media->loaded() && !QFileInfo::exists(job->part)) {
		if (const auto bytes = media->imageBytes(large); !bytes.isEmpty()) {
			saved = WriteNewFile(job->part, bytes);
		} else if (const auto image = media->image(large)) {
			saved = image->original().save(job->part, "JPG");
		}
	}
	if (saved) {
		finishFile(id);
	} else {
		fail(id);
	}
}

void BulkDownload::finishFile(uint64 id) {
	const auto job = findJob(id);
	const auto info = QFileInfo(job->part);
	const auto complete = info.exists()
		&& (job->document
			? (info.size() == job->entry.size)
			: (info.size() > 0));
	if (!complete || !QFile::rename(job->part, job->target)) {
		fail(id);
		return;
	}
	succeed(id);
}

void BulkDownload::succeed(uint64 id) {
	const auto i = _jobs.find(id);
	const auto job = std::move(i->second);
	_jobs.erase(i);
	++_current.done;
	_current.bytesDone += job->entry.size;
	publish();
	pump();
}

void BulkDownload::fail(uint64 id) {
	const auto i = _jobs.find(id);
	const auto job = std::move(i->second);
	_jobs.erase(i);
	stopJob(*job);
	++_current.failed;
	_failedEntries.push_back(job->entry);
	publish();
	pump();
}

void BulkDownload::stopJob(Job &job) {
	job.lifetime.destroy();
	if (job.copyStopped) {
		*job.copyStopped = true;
	}
	job.loader = nullptr;
	if (job.startedPhotoLoad
		&& job.photo->loading(Data::PhotoSize::Large)) {
		job.photo->cancel();
	}
	if (!job.part.isEmpty()) {
		QFile::remove(job.part);
	}
}

void BulkDownload::stopAll() {
	_queue.clear();
	auto jobs = base::take(_jobs);
	for (const auto &entry : jobs) {
		stopJob(*entry.second);
	}
}

BulkDownloadKey BulkDownloadKeyFor(const ScanKey &key) {
	return BulkDownloadKey{
		.peerId = key.peerId,
		.topicRootId = key.topicRootId,
		.monoforumPeerId = key.monoforumPeerId,
		.migratedPeerId = key.migratedPeerId,
	};
}

not_null<BulkDownload*> LookupBulkDownload(
		not_null<Main::Session*> session,
		const BulkDownloadKey &key) {
	auto &registry = RegistryFor(session);
	auto &download = registry.map[key];
	if (!download) {
		download = std::make_unique<BulkDownload>(session);
		download->stateValue(
		) | rpl::skip(1) | rpl::to_empty | rpl::on_next([&registry] {
			registry.changed.fire({});
		}, registry.lifetime);
	}
	return download.get();
}

std::vector<BulkDownloadRun> BulkDownloadRuns(
		not_null<Main::Session*> session) {
	auto result = std::vector<BulkDownloadRun>();
	for (const auto &[key, download] : RegistryFor(session).map) {
		const auto state = download->state();
		if (state.running || state.total > 0) {
			result.push_back({ .key = key, .download = download.get() });
		}
	}
	ranges::stable_sort(result, ranges::less(), [](
			const BulkDownloadRun &run) {
		return run.download->startOrder();
	});
	return result;
}

rpl::producer<> BulkDownloadsChanged(not_null<Main::Session*> session) {
	return RegistryFor(session).changed.events();
}

} // namespace Info::Media
