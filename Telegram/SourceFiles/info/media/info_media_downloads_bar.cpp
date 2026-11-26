/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_downloads_bar.h"

#include "info/media/info_media_bulk_download.h"
#include "info/media/info_media_downloads_box.h"
#include "lang/lang_keys.h"
#include "ui/painter.h"
#include "styles/style_ayu_styles.h"
#include "styles/style_widgets.h"

namespace Info::Media {
namespace {

struct BarTotals {
	int running = 0;
	int done = 0;
	int total = 0;
	int failed = 0;
	int64 bytesDone = 0;
	int64 bytesTotal = 0;
	const BulkDownloadRun *single = nullptr;
};

[[nodiscard]] BarTotals CountTotals(const std::vector<BulkDownloadRun> &runs) {
	auto result = BarTotals();
	for (const auto &run : runs) {
		const auto state = run.download->state();
		result.failed += state.failed;
		if (!state.running) {
			continue;
		}
		++result.running;
		result.done += state.done + state.failed;
		result.total += state.total;
		result.bytesDone += state.bytesDone;
		result.bytesTotal += state.bytesTotal;
		result.single = &run;
	}
	return result;
}

[[nodiscard]] QString RunningText(
		not_null<Main::Session*> session,
		const BarTotals &totals) {
	const auto done = QString::number(totals.done);
	const auto total = QString::number(totals.total);
	if (totals.running == 1) {
		const auto title = BulkDownloadTitle(session, totals.single->key);
		if (!title.isEmpty()) {
			return tr::ayu_MediaFilterDownloadsBarChat(
				tr::now,
				lt_chat,
				title,
				lt_done,
				done,
				lt_total,
				total);
		}
	}
	return tr::ayu_MediaFilterDownloadsBarChats(
		tr::now,
		lt_count,
		totals.running,
		lt_done,
		done,
		lt_total,
		total);
}

} // namespace

BulkDownloadsBar::BulkDownloadsBar(
	QWidget *parent,
	not_null<Main::Session*> session)
: RippleButton(parent, st::ayuMediaDownloadsBarRipple)
, _session(session) {
	setObjectName(u"ayuMediaDownloadsBar"_q);
	resize(width(), st::ayuMediaDownloadsBarHeight);
	BulkDownloadsChanged(
		session
	) | rpl::on_next([=] {
		refresh();
	}, lifetime());
	refresh();
}

rpl::producer<bool> BulkDownloadsBar::shownValue() const {
	return _shown.value();
}

QString BulkDownloadsBar::text() const {
	return _text;
}

void BulkDownloadsBar::refresh() {
	const auto runs = BulkDownloadRuns(_session);
	const auto totals = CountTotals(runs);
	if (totals.running > 0) {
		_text = RunningText(_session, totals);
		_progress = (totals.bytesTotal > 0)
			? std::clamp(
				float64(totals.bytesDone) / float64(totals.bytesTotal),
				0.,
				1.)
			: 0.;
	} else if (totals.failed > 0) {
		_text = tr::ayu_MediaFilterDownloadsBarFailed(
			tr::now,
			lt_count,
			totals.failed);
		_progress = 0.;
	} else {
		_text = QString();
		_progress = 0.;
	}
	_shown = !_text.isEmpty();
	update();
}

void BulkDownloadsBar::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.fillRect(rect(), st::windowBg);
	paintRipple(p, 0, 0);

	p.fillRect(0, 0, width(), st::lineWidth, st::shadowFg);

	const auto progressHeight = st::ayuMediaDownloadsBarProgress;
	const auto filled = int(base::SafeRound(width() * _progress));
	if (filled > 0) {
		p.fillRect(
			0,
			height() - progressHeight,
			filled,
			progressHeight,
			st::windowBgActive);
	}

	const auto &padding = st::ayuMediaDownloadsBarPadding;
	const auto &font = st::ayuMediaDownloadsBarFont;
	const auto available = width() - padding.left() - padding.right();
	if (available <= 0) {
		return;
	}
	p.setFont(font);
	p.setPen(st::windowBoldFg);
	const auto top = (height() - font->height) / 2;
	p.drawText(
		padding.left(),
		top + font->ascent,
		font->elided(_text, available));
}

} // namespace Info::Media
