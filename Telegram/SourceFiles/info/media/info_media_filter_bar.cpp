/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_filter_bar.h"

#include "info/media/info_media_filter_box.h"
#include "lang/lang_keys.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"
#include "styles/style_ayu_styles.h"

namespace Info::Media {
namespace {

constexpr auto kSegmentMedia = 0;
constexpr auto kSegmentPhotos = 1;
constexpr auto kSegmentVideos = 2;
constexpr auto kSegmentGifs = 3;

[[nodiscard]] std::optional<int> SegmentForType(Type type) {
	switch (type) {
	case Type::PhotoVideo: return kSegmentMedia;
	case Type::Photo: return kSegmentPhotos;
	case Type::Video: return kSegmentVideos;
	case Type::GIF: return kSegmentGifs;
	}
	return std::nullopt;
}

[[nodiscard]] Type TypeForSegment(int segment) {
	switch (segment) {
	case kSegmentMedia: return Type::PhotoVideo;
	case kSegmentPhotos: return Type::Photo;
	case kSegmentVideos: return Type::Video;
	case kSegmentGifs: return Type::GIF;
	}
	Unexpected("Segment in Info::Media::TypeForSegment.");
}

} // namespace

FilterBar::FilterBar(
	QWidget *parent,
	not_null<Window::SessionController*> window)
: RpWidget(parent)
, _window(window)
, _types(this, st::ayuMediaFilterTypes)
, _filterButton(this, tr::ayu_MediaFilterButton(), st::ayuMediaFilterButton)
, _status(this, QString(), st::ayuMediaFilterStatus)
, _cancel(this, tr::ayu_MediaFilterCancel(tr::now))
, _retry(this, tr::ayu_MediaFilterRetry(tr::now))
, _selectAll(this, tr::ayu_MediaFilterSelectAll(tr::now))
, _downloadAll(this, tr::ayu_MediaFilterDownloadAll(tr::now))
, _downloadCancel(this, tr::ayu_MediaFilterCancel(tr::now))
, _downloadRetry(this, tr::ayu_MediaFilterDownloadRetry(tr::now)) {
	_types->setObjectName(u"ayuMediaFilterTypes"_q);
	_filterButton->setObjectName(u"ayuMediaFilterButton"_q);
	_status->setObjectName(u"ayuMediaFilterStatus"_q);
	_cancel->setObjectName(u"ayuMediaFilterCancel"_q);
	_retry->setObjectName(u"ayuMediaFilterRetry"_q);
	_selectAll->setObjectName(u"ayuMediaFilterSelectAll"_q);
	_downloadAll->setObjectName(u"ayuMediaFilterDownloadAll"_q);
	_downloadCancel->setObjectName(u"ayuMediaFilterDownloadCancel"_q);
	_downloadRetry->setObjectName(u"ayuMediaFilterDownloadRetry"_q);

	_types->setSections(std::vector<QString>{
		tr::lng_media_type_media(tr::now),
		tr::lng_media_type_photos(tr::now),
		tr::lng_media_type_videos(tr::now),
		tr::lng_media_type_gifs(tr::now),
	});
	_types->sectionActivated(
	) | rpl::on_next([=](int segment) {
		if (_settingType) {
			return;
		}
		const auto type = TypeForSegment(segment);
		if (type != _type) {
			_typeRequests.fire_copy(type);
		}
	}, lifetime());

	tr::ayu_MediaFilterCancel(
	) | rpl::on_next([=](const QString &text) {
		_cancel->setText(text);
	}, lifetime());
	tr::ayu_MediaFilterRetry(
	) | rpl::on_next([=](const QString &text) {
		_retry->setText(text);
	}, lifetime());
	tr::ayu_MediaFilterSelectAll(
	) | rpl::on_next([=](const QString &text) {
		_selectAll->setText(text);
	}, lifetime());
	tr::ayu_MediaFilterDownloadAll(
	) | rpl::on_next([=](const QString &text) {
		_downloadAll->setText(text);
	}, lifetime());
	tr::ayu_MediaFilterCancel(
	) | rpl::on_next([=](const QString &text) {
		_downloadCancel->setText(text);
	}, lifetime());
	tr::ayu_MediaFilterDownloadRetry(
	) | rpl::on_next([=](const QString &text) {
		_downloadRetry->setText(text);
	}, lifetime());

	_filterButton->setClickedCallback([=] { openBox(); });
	_cancel->setClickedCallback([=] {
		_filterRequests.fire(MediaFilter());
	});
	_retry->setClickedCallback([=] { _retryRequests.fire({}); });
	_selectAll->setClickedCallback([=] { _selectAllRequests.fire({}); });
	_downloadAll->setClickedCallback([=] { _downloadAllRequests.fire({}); });
	_downloadCancel->setClickedCallback([=] {
		_cancelDownloadRequests.fire({});
	});
	_downloadRetry->setClickedCallback([=] {
		_retryDownloadRequests.fire({});
	});

	refreshChips();
	refreshStatus();
}

FilterBar::~FilterBar() = default;

void FilterBar::setType(Type type) {
	_type = type;
	if (const auto segment = SegmentForType(type)) {
		_settingType = true;
		_types->setActiveSectionFast(*segment);
		_settingType = false;
	}
	refreshStatus();
	resizeToWidth(width());
}

void FilterBar::setFilter(const MediaFilter &filter) {
	if (_filter == filter) {
		return;
	}
	_filter = filter;
	refreshChips();
	refreshStatus();
	resizeToWidth(width());
}

void FilterBar::setStatus(ScanStatus status) {
	if (_scanStatus == status) {
		return;
	}
	_scanStatus = status;
	refreshStatus();
	resizeToWidth(width());
}

void FilterBar::setFilterEnabled(bool enabled) {
	_filterButton->setDisabled(!enabled);
}

void FilterBar::setDownload(BulkDownloadState state) {
	if (_download == state) {
		return;
	}
	_download = state;
	refreshStatus();
	resizeToWidth(width());
}

rpl::producer<Type> FilterBar::typeRequests() const {
	return _typeRequests.events();
}

rpl::producer<MediaFilter> FilterBar::filterRequests() const {
	return _filterRequests.events();
}

rpl::producer<> FilterBar::retryRequests() const {
	return _retryRequests.events();
}

rpl::producer<> FilterBar::selectAllRequests() const {
	return _selectAllRequests.events();
}

rpl::producer<> FilterBar::downloadAllRequests() const {
	return _downloadAllRequests.events();
}

rpl::producer<> FilterBar::cancelDownloadRequests() const {
	return _cancelDownloadRequests.events();
}

rpl::producer<> FilterBar::retryDownloadRequests() const {
	return _retryDownloadRequests.events();
}

void FilterBar::openBox() {
	_window->uiShow()->show(Box(
		FilterBox,
		_filter,
		crl::guard(this, [=](MediaFilter filter) {
			_filterRequests.fire_copy(filter);
		})));
}

void FilterBar::addChip(
		rpl::producer<QString> text,
		Fn<void(MediaFilter&)> clear) {
	auto chip = base::make_unique_q<Ui::RoundButton>(
		this,
		std::move(text) | rpl::map([](const QString &value) {
			return value + u" ×"_q;
		}),
		st::ayuMediaFilterChip);
	chip->setTextTransform(Ui::RoundButtonTextTransform::NoTransform);
	chip->setClickedCallback([=] {
		auto filter = _filter;
		clear(filter);
		_filterRequests.fire_copy(filter);
	});
	chip->show();
	_chips.push_back(std::move(chip));
}

void FilterBar::refreshChips() {
	_chips.clear();
	if (const auto value = _filter.minSize) {
		addChip(
			tr::ayu_MediaFilterChipMin(
				lt_value,
				rpl::single(Ui::FormatSizeText(*value))),
			[](MediaFilter &filter) { filter.minSize = std::nullopt; });
	}
	if (const auto value = _filter.maxSize) {
		addChip(
			tr::ayu_MediaFilterChipMax(
				lt_value,
				rpl::single(Ui::FormatSizeText(*value))),
			[](MediaFilter &filter) { filter.maxSize = std::nullopt; });
	}
	if (const auto value = _filter.minDuration) {
		addChip(
			tr::ayu_MediaFilterChipMin(
				lt_value,
				rpl::single(FormatFilterDuration(*value))),
			[](MediaFilter &filter) { filter.minDuration = std::nullopt; });
	}
	if (const auto value = _filter.maxDuration) {
		addChip(
			tr::ayu_MediaFilterChipMax(
				lt_value,
				rpl::single(FormatFilterDuration(*value))),
			[](MediaFilter &filter) { filter.maxDuration = std::nullopt; });
	}
	if (_filter.sort == FilterSort::Size) {
		addChip(
			tr::ayu_MediaFilterSortSize(),
			[](MediaFilter &filter) { filter.sort = FilterSort::Date; });
	} else if (_filter.sort == FilterSort::Duration) {
		addChip(
			tr::ayu_MediaFilterSortDuration(),
			[](MediaFilter &filter) { filter.sort = FilterSort::Date; });
	}
}

QString FilterBar::scanStatusText() const {
	using State = MediaScan::State;
	switch (_filter.active() ? _scanStatus.state : State::Idle) {
	case State::Idle:
		return QString();
	case State::Running:
		return _scanStatus.total
			? tr::ayu_MediaFilterScanning(
				tr::now,
				lt_scanned,
				QString::number(_scanStatus.scanned),
				lt_total,
				QString::number(*_scanStatus.total))
			: tr::ayu_MediaFilterScanningUnknown(
				tr::now,
				lt_scanned,
				QString::number(_scanStatus.scanned));
	case State::Done: {
		auto summary = tr::ayu_MediaFilterSummary(
			tr::now,
			lt_count,
			_scanStatus.summary.count,
			lt_size,
			Ui::FormatSizeText(_scanStatus.summary.bytes));
		if (_scanStatus.summary.shown < _scanStatus.summary.count) {
			summary += u" · "_q
				+ tr::ayu_MediaFilterShownFirst(
					tr::now,
					lt_count,
					_scanStatus.summary.shown);
		}
		return summary;
	}
	case State::Failed:
		return tr::ayu_MediaFilterFailed(tr::now);
	}
	Unexpected("State in Info::Media::FilterBar::scanStatusText.");
}

QString FilterBar::downloadProgressText() const {
	return tr::ayu_MediaFilterDownloadProgress(
		tr::now,
		lt_done,
		QString::number(_download.done + _download.failed),
		lt_total,
		QString::number(_download.total),
		lt_bytes_done,
		Ui::FormatSizeText(_download.bytesDone),
		lt_bytes_total,
		Ui::FormatSizeText(_download.bytesTotal));
}

QString FilterBar::downloadResultText() const {
	return tr::ayu_MediaFilterDownloadSavedFailed(
		tr::now,
		lt_saved,
		QString::number(_download.done),
		lt_failed,
		QString::number(_download.failed));
}

bool FilterBar::downloadableType() const {
	return (_type == Type::Photo)
		|| (_type == Type::Video)
		|| (_type == Type::PhotoVideo);
}

void FilterBar::refreshStatus() {
	using State = MediaScan::State;
	const auto active = _filter.active();
	const auto state = active ? _scanStatus.state : State::Idle;
	const auto running = _download.running;
	const auto failed = !running && (_download.failed > 0);
	const auto text = [&] {
		if (running) {
			return downloadProgressText();
		}
		const auto scan = scanStatusText();
		if (!failed) {
			return scan;
		}
		return scan.isEmpty()
			? downloadResultText()
			: (scan + u" · "_q + downloadResultText());
	}();
	const auto matched = active
		&& state == State::Done
		&& _scanStatus.summary.count > 0;
	_status->setText(text);
	_status->setVisible(!text.isEmpty());
	_cancel->setVisible(!running && active && state == State::Running);
	_retry->setVisible(!running && active && state == State::Failed);
	_selectAll->setVisible(matched);
	_downloadAll->setVisible(!running
		&& downloadableType()
		&& (!active || matched));
	_downloadCancel->setVisible(running);
	_downloadRetry->setVisible(failed);
}

int FilterBar::layoutChips(int left, int top, int width) {
	auto x = left;
	auto y = top;
	auto rowHeight = 0;
	const auto skip = st::ayuMediaFilterChipSkip;
	for (const auto &chip : _chips) {
		const auto w = chip->width();
		const auto h = chip->height();
		if (x > left && x + w > left + width) {
			x = left;
			y += rowHeight + skip;
			rowHeight = 0;
		}
		chip->moveToLeft(x, y);
		x += w + skip;
		rowHeight = std::max(rowHeight, h);
	}
	return _chips.empty() ? top : (y + rowHeight);
}

int FilterBar::resizeGetHeight(int newWidth) {
	const auto padding = st::ayuMediaFilterBarPadding;
	const auto rowSkip = st::ayuMediaFilterRowSkip;
	const auto linkSkip = st::ayuMediaFilterLinkSkip;
	const auto innerWidth = newWidth - padding.left() - padding.right();
	auto top = padding.top();

	const auto typesShown = IsGridType(_type);
	_types->setVisible(typesShown);
	auto rowHeight = _filterButton->height();
	if (typesShown) {
		_types->fitWidthToSections();
		_types->moveToLeft(padding.left(), top);
		rowHeight = std::max(rowHeight, _types->height());
	}
	_filterButton->moveToRight(
		padding.right(),
		top + (rowHeight - _filterButton->height()) / 2,
		newWidth);
	top += rowHeight;

	const auto active = _filter.active();
	for (const auto &chip : _chips) {
		chip->setVisible(active);
	}
	if (active && !_chips.empty()) {
		top += rowSkip;
		top = layoutChips(padding.left(), top, innerWidth);
	}
	const auto links = {
		_cancel.data(),
		_retry.data(),
		_selectAll.data(),
		_downloadAll.data(),
		_downloadCancel.data(),
		_downloadRetry.data(),
	};
	const auto rowShown = !_status->isHidden()
		|| ranges::any_of(links, [](not_null<Ui::LinkButton*> link) {
			return !link->isHidden();
		});
	if (!rowShown) {
		return top + padding.bottom();
	}
	top += rowSkip;
	auto x = padding.left();
	auto lineHeight = 0;
	if (!_status->isHidden()) {
		_status->resizeToNaturalWidth(innerWidth);
		_status->moveToLeft(x, top);
		x += _status->width() + linkSkip;
		lineHeight = std::max(lineHeight, _status->height());
	}
	const auto placeLink = [&](not_null<Ui::LinkButton*> link) {
		if (link->isHidden()) {
			return;
		}
		link->moveToLeft(x, top);
		x += link->width() + linkSkip;
		lineHeight = std::max(lineHeight, link->height());
	};
	for (const auto link : links) {
		placeLink(link);
	}
	top += lineHeight;
	return top + padding.bottom();
}

} // namespace Info::Media
