/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_download_box.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "info/media/info_media_bulk_download.h"
#include "info/media/info_media_scan_provider.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "storage/storage_account.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/toast/toast.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_ayu_styles.h"
#include "styles/style_layers.h"

#include <QtCore/QStorageInfo>

namespace Info::Media {
namespace {

[[nodiscard]] QString &LastDownloadFolder() {
	static auto result = QString();
	return result;
}

[[nodiscard]] QString DefaultDownloadFolder(
		not_null<Main::Session*> session) {
	const auto path = Core::App().settings().downloadPath();
	if (path.isEmpty()) {
		return File::DefaultDownloadPath(session);
	} else if (path == FileDialog::Tmp()) {
		return session->local().tempDirectory();
	}
	return path;
}

struct TypeRow {
	Type type = Type::Photo;
	not_null<MediaScan*> scan;
	not_null<Ui::Checkbox*> checkbox;
};

struct Selection {
	std::vector<ScanEntry> entries;
	int64 bytes = 0;
	bool ready = true;
};

[[nodiscard]] not_null<MediaScan*> StartScan(
		not_null<Main::Session*> session,
		ScanKey key,
		Type type) {
	key.type = type;
	const auto result = LookupScan(session, key);
	if (result->state() == MediaScan::State::Idle
		|| result->state() == MediaScan::State::Failed) {
		result->start();
	}
	return result;
}

[[nodiscard]] rpl::producer<> ScanChanges(not_null<MediaScan*> scan) {
	return rpl::single(rpl::empty) | rpl::then(scan->updates());
}

[[nodiscard]] rpl::producer<QString> TypeText(
		Type type,
		not_null<MediaScan*> scan) {
	auto name = (type == Type::Photo)
		? tr::ayu_MediaFilterDownloadPhotos()
		: tr::ayu_MediaFilterDownloadVideos();
	auto scanning = ScanChanges(scan) | rpl::map([=] {
		return scan->state() == MediaScan::State::Running
			|| scan->state() == MediaScan::State::Idle;
	}) | rpl::distinct_until_changed();
	return rpl::combine(
		std::move(name),
		std::move(scanning),
		tr::ayu_MediaFilterDownloadScanning()
	) | rpl::map([](
			const QString &text,
			bool running,
			const QString &suffix) {
		return running ? (text + u" · "_q + suffix) : text;
	});
}

[[nodiscard]] Selection Collect(
		const std::vector<TypeRow> &rows,
		const MediaFilter &filter) {
	auto result = Selection();
	for (const auto &row : rows) {
		if (!row.checkbox->checked()) {
			continue;
		}
		if (row.scan->state() != MediaScan::State::Done) {
			result.ready = false;
		}
		auto entries = FilterEntries(row.scan->entries(), filter, row.type);
		for (const auto &entry : entries) {
			result.bytes += entry.size;
		}
		result.entries.insert(
			end(result.entries),
			std::make_move_iterator(begin(entries)),
			std::make_move_iterator(end(entries)));
	}
	return result;
}

[[nodiscard]] not_null<Ui::SlideWrap<Ui::FlatLabel>*> AddHiddenLabel(
		not_null<Ui::GenericBox*> box,
		rpl::producer<QString> text,
		const style::FlatLabel &st,
		const QString &objectName) {
	const auto result = box->addRow(
		object_ptr<Ui::SlideWrap<Ui::FlatLabel>>(
			box,
			object_ptr<Ui::FlatLabel>(box, std::move(text), st),
			st::ayuMediaDownloadRowMargin),
		style::margins());
	result->entity()->setObjectName(objectName);
	result->hide(anim::type::instant);
	return result;
}

void StartScanned(
		not_null<MediaScan*> scan,
		not_null<BulkDownload*> download,
		std::shared_ptr<Ui::Show> show,
		const MediaFilter &filter,
		const QString &folder,
		Type type) {
	if (scan->state() != MediaScan::State::Done) {
		show->showToast(tr::ayu_MediaFilterFailed(tr::now));
		return;
	} else if (download->state().running) {
		return;
	}
	auto entries = FilterEntries(scan->entries(), filter, type);
	auto bytes = int64(0);
	for (const auto &entry : entries) {
		bytes += entry.size;
	}
	const auto available = QStorageInfo(folder).bytesAvailable();
	if (entries.empty()) {
		show->showToast(tr::ayu_MediaFilterDownloadNothing(tr::now));
		return;
	} else if (available <= bytes) {
		show->showToast(tr::ayu_MediaFilterDownloadNoSpace(
			tr::now,
			lt_free,
			Ui::FormatSizeText(std::max(available, int64(0)))));
		return;
	}
	ranges::stable_sort(entries, ranges::less(), &ScanEntry::date);
	download->start(std::move(entries), folder);
}

void StartDownloadOf(
		not_null<Window::SessionController*> controller,
		const ScanKey &key,
		const MediaFilter &filter,
		const QString &folder,
		Type type) {
	const auto session = &controller->session();
	const auto show = controller->uiShow();
	if (!BulkFolderWritable(folder)) {
		show->showToast(tr::ayu_MediaFilterDownloadNoWrite(tr::now));
		return;
	}
	const auto scan = StartScan(session, key, type);
	const auto download = LookupBulkDownload(
		session,
		BulkDownloadKeyFor(key));
	const auto finish = [=] {
		StartScanned(scan, download, show, filter, folder, type);
	};
	if (scan->state() != MediaScan::State::Running) {
		finish();
		return;
	}
	show->showToast(tr::ayu_MediaFilterDownloadWaitScan(tr::now));
	const auto lifetime = std::make_shared<rpl::lifetime>();
	scan->updates(
	) | rpl::on_next([=] {
		const auto state = scan->state();
		if (state == MediaScan::State::Running) {
			return;
		}
		const auto keep = lifetime;
		const auto done = finish;
		keep->destroy();
		if (state != MediaScan::State::Idle) {
			done();
		}
	}, *lifetime);
}

} // namespace

void DownloadBox(not_null<Ui::GenericBox*> box, DownloadBoxArgs &&args) {
	box->setTitle(tr::ayu_MediaFilterDownloadTitle());
	box->setObjectName(u"ayuMediaDownloadBox"_q);

	const auto filter = args.filter;
	const auto folder = args.folder;
	const auto confirmed = std::move(args.confirmed);
	const auto first = (args.key.type == Type::Video)
		? Type::Video
		: Type::Photo;
	const auto second = (first == Type::Video) ? Type::Photo : Type::Video;

	const auto download = LookupBulkDownload(
		args.session,
		BulkDownloadKeyFor(args.key));
	const auto rows = std::make_shared<std::vector<TypeRow>>();
	for (const auto type : { first, second }) {
		const auto scan = StartScan(args.session, args.key, type);
		const auto checkbox = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				TypeText(type, scan),
				true,
				st::defaultBoxCheckbox),
			st::ayuMediaDownloadCheckMargin);
		checkbox->setObjectName((type == Type::Photo)
			? u"ayuMediaDownloadPhotos"_q
			: u"ayuMediaDownloadVideos"_q);
		rows->push_back({ .type = type, .scan = scan, .checkbox = checkbox });
	}
	box->addSkip(st::ayuMediaDownloadSkip);

	const auto summary = box->addRow(
		object_ptr<Ui::FlatLabel>(box, QString(), st::ayuMediaDownloadSummary),
		st::ayuMediaDownloadRowMargin);
	summary->setObjectName(u"ayuMediaDownloadSummary"_q);
	const auto folderLabel = box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			tr::ayu_MediaFilterDownloadFolder(
				lt_folder,
				rpl::single(QDir::toNativeSeparators(folder))),
			st::ayuMediaDownloadFolder),
		st::ayuMediaDownloadRowMargin);
	folderLabel->setObjectName(u"ayuMediaDownloadFolder"_q);
	folderLabel->setBreakEverywhere(true);

	const auto note = AddHiddenLabel(
		box,
		tr::ayu_MediaFilterDownloadDurationNote(),
		st::ayuMediaDownloadNote,
		u"ayuMediaDownloadDurationNote"_q);
	const auto noWrite = AddHiddenLabel(
		box,
		tr::ayu_MediaFilterDownloadNoWrite(),
		st::ayuMediaDownloadError,
		u"ayuMediaDownloadNoWrite"_q);

	const auto writable = BulkFolderWritable(folder);
	const auto available = writable
		? QStorageInfo(folder).bytesAvailable()
		: int64(0);
	const auto noSpace = AddHiddenLabel(
		box,
		tr::ayu_MediaFilterDownloadNoSpace(
			lt_free,
			rpl::single(Ui::FormatSizeText(std::max(available, int64(0))))),
		st::ayuMediaDownloadError,
		u"ayuMediaDownloadNoSpace"_q);
	noWrite->toggle(!writable, anim::type::instant);

	const auto durationFilter = filter.minDuration || filter.maxDuration;
	const auto canStart = [=](const Selection &selection) {
		return writable
			&& !download->state().running
			&& selection.ready
			&& !selection.entries.empty()
			&& available > selection.bytes;
	};
	const auto start = box->addButton(
		tr::ayu_MediaFilterDownloadStart(),
		[=] {
			auto selection = Collect(*rows, filter);
			if (!canStart(selection)) {
				return;
			}
			ranges::stable_sort(
				selection.entries,
				ranges::less(),
				&ScanEntry::date);
			confirmed(std::move(selection.entries));
			box->closeBox();
		});
	start->setObjectName(u"ayuMediaDownloadStart"_q);
	box->addButton(tr::lng_cancel(), [=] {
		box->closeBox();
	});

	const auto refresh = [=] {
		const auto selection = Collect(*rows, filter);
		summary->setText(tr::ayu_MediaFilterDownloadSummary(
			tr::now,
			lt_count,
			int(selection.entries.size()),
			lt_size,
			Ui::FormatSizeText(selection.bytes)));
		const auto photosTicked = ranges::any_of(*rows, [](const TypeRow &row) {
			return (row.type == Type::Photo) && row.checkbox->checked();
		});
		note->toggle(durationFilter && photosTicked, anim::type::instant);
		noSpace->toggle(
			writable
				&& selection.ready
				&& !selection.entries.empty()
				&& available <= selection.bytes,
			anim::type::instant);
		start->setDisabled(!canStart(selection));
	};
	for (const auto &row : *rows) {
		row.checkbox->checkedChanges(
		) | rpl::on_next([=](bool) {
			refresh();
		}, row.checkbox->lifetime());
		row.scan->updates(
		) | rpl::on_next([=] {
			refresh();
		}, box->lifetime());
	}
	download->stateValue(
	) | rpl::on_next([=](const BulkDownloadState &) {
		refresh();
	}, box->lifetime());
}

void ChooseDownloadFolder(
		not_null<QWidget*> parent,
		not_null<Main::Session*> session,
		Fn<void(const QString &folder)> chosen) {
	auto &last = LastDownloadFolder();
	const auto initial = last.isEmpty()
		? DefaultDownloadFolder(session)
		: last;
	FileDialog::GetFolder(
		parent.get(),
		tr::ayu_MediaFilterDownloadTitle(tr::now),
		initial,
		crl::guard(parent.get(), [=](QString &&folder) {
			if (folder.isEmpty()) {
				return;
			}
			LastDownloadFolder() = folder;
			chosen(folder);
		}));
}

bool CanDownloadAll(
		not_null<Main::Session*> session,
		const ScanKey &key) {
	const auto download = LookupBulkDownload(
		session,
		BulkDownloadKeyFor(key));
	return !download->state().running;
}

void ShowDownloadBox(
		not_null<Window::SessionController*> controller,
		const ScanKey &key,
		const MediaFilter &filter,
		const QString &folder,
		std::optional<Type> only) {
	if (only) {
		StartDownloadOf(controller, key, filter, folder, *only);
		return;
	}
	const auto session = &controller->session();
	const auto download = LookupBulkDownload(
		session,
		BulkDownloadKeyFor(key));
	controller->uiShow()->show(Box(
		DownloadBox,
		DownloadBoxArgs{
			.session = session,
			.key = key,
			.filter = filter,
			.folder = folder,
			.confirmed = [=](std::vector<ScanEntry> entries) {
				download->start(std::move(entries), folder);
			},
		}));
}

void RequestDownloadAll(
		not_null<Window::SessionController*> controller,
		const ScanKey &key,
		const MediaFilter &filter,
		std::optional<Type> only) {
	const auto session = &controller->session();
	if (!CanDownloadAll(session, key)) {
		return;
	}
	const auto weak = base::make_weak(controller);
	const auto chosen = [=](const QString &folder) {
		if (const auto strong = weak.get()) {
			ShowDownloadBox(strong, key, filter, folder, only);
		}
	};
	ChooseDownloadFolder(controller->widget(), session, chosen);
}

} // namespace Info::Media
