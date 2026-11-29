/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_downloads_box.h"

#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "info/media/info_media_bulk_download.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_ayu_styles.h"
#include "styles/style_layers.h"

namespace Info::Media {
namespace {

class RunRow final : public Ui::RpWidget {
public:
	RunRow(
		QWidget *parent,
		not_null<QWidget*> guard,
		not_null<BulkDownload*> download,
		const QString &title);

	void refresh();

protected:
	int resizeGetHeight(int newWidth) override;

private:
	[[nodiscard]] QString statusText(const BulkDownloadState &state) const;
	[[nodiscard]] int linksWidth() const;
	void placeLinks(int newWidth, int height);

	const not_null<BulkDownload*> _download;
	object_ptr<Ui::FlatLabel> _name;
	object_ptr<Ui::FlatLabel> _status;
	object_ptr<Ui::LinkButton> _cancel;
	object_ptr<Ui::LinkButton> _retry;
	object_ptr<Ui::LinkButton> _clear;

};

RunRow::RunRow(
	QWidget *parent,
	not_null<QWidget*> guard,
	not_null<BulkDownload*> download,
	const QString &title)
: RpWidget(parent)
, _download(download)
, _name(this, title, st::ayuMediaDownloadsName)
, _status(this, QString(), st::ayuMediaDownloadsStatus)
, _cancel(this, tr::ayu_MediaFilterCancel(tr::now))
, _retry(this, tr::ayu_MediaFilterDownloadRetry(tr::now))
, _clear(this, tr::ayu_MediaFilterDownloadsClear(tr::now)) {
	setObjectName(u"ayuMediaDownloadsRow"_q);
	_name->setObjectName(u"ayuMediaDownloadsName"_q);
	_status->setObjectName(u"ayuMediaDownloadsStatus"_q);
	_cancel->setObjectName(u"ayuMediaDownloadsCancel"_q);
	_retry->setObjectName(u"ayuMediaDownloadsRetry"_q);
	_clear->setObjectName(u"ayuMediaDownloadsClear"_q);

	const auto weak = guard.get();
	_cancel->setClickedCallback([=] {
		crl::on_main(weak, [=] { download->cancel(); });
	});
	_retry->setClickedCallback([=] {
		crl::on_main(weak, [=] { download->retryFailed(); });
	});
	_clear->setClickedCallback([=] {
		crl::on_main(weak, [=] { download->dismiss(); });
	});
	refresh();
}

QString RunRow::statusText(const BulkDownloadState &state) const {
	if (state.running) {
		return tr::ayu_MediaFilterDownloadsRunning(
			tr::now,
			lt_done,
			QString::number(state.done + state.failed),
			lt_total,
			QString::number(state.total),
			lt_bytes_done,
			Ui::FormatSizeText(state.bytesDone),
			lt_bytes_total,
			Ui::FormatSizeText(state.bytesTotal));
	} else if (state.failed > 0) {
		return tr::ayu_MediaFilterDownloadSavedFailed(
			tr::now,
			lt_saved,
			QString::number(state.done),
			lt_failed,
			QString::number(state.failed));
	}
	return tr::ayu_MediaFilterDownloadSaved(
		tr::now,
		lt_count,
		state.done);
}

void RunRow::refresh() {
	const auto state = _download->state();
	_status->setText(statusText(state));
	_cancel->setVisible(state.running);
	_retry->setVisible(!state.running && state.failed > 0);
	_clear->setVisible(!state.running);
	if (width() > 0) {
		resizeToWidth(width());
	}
}

int RunRow::linksWidth() const {
	auto result = 0;
	for (const auto link : { _clear.data(), _retry.data(), _cancel.data() }) {
		if (!link->isHidden()) {
			result += (result ? st::ayuMediaDownloadsLinkSkip : 0)
				+ link->width();
		}
	}
	return result;
}

void RunRow::placeLinks(int newWidth, int height) {
	auto right = newWidth - st::ayuMediaDownloadsRowMargin.right();
	for (const auto link : { _clear.data(), _retry.data(), _cancel.data() }) {
		if (link->isHidden()) {
			continue;
		}
		right -= link->width();
		link->moveToLeft(right, (height - link->height()) / 2, newWidth);
		right -= st::ayuMediaDownloadsLinkSkip;
	}
}

int RunRow::resizeGetHeight(int newWidth) {
	const auto &margin = st::ayuMediaDownloadsRowMargin;
	const auto links = linksWidth();
	const auto inner = newWidth - margin.left() - margin.right();
	const auto textWidth = std::max(
		inner - links - (links ? st::ayuMediaDownloadsLinkSkip : 0),
		1);
	_name->resizeToWidth(textWidth);
	_status->resizeToWidth(textWidth);
	_name->moveToLeft(margin.left(), margin.top(), newWidth);
	_status->moveToLeft(
		margin.left(),
		margin.top() + _name->height() + st::ayuMediaDownloadsRowSkip,
		newWidth);
	const auto height = margin.top()
		+ _name->height()
		+ st::ayuMediaDownloadsRowSkip
		+ _status->height()
		+ margin.bottom();
	placeLinks(newWidth, height);
	return height;
}

} // namespace

QString BulkDownloadTitle(
		not_null<Main::Session*> session,
		const BulkDownloadKey &key) {
	const auto peer = session->data().peerLoaded(key.peerId);
	if (!peer) {
		return QString();
	}
	const auto chat = peer->name();
	const auto withSub = [&](const QString &sub) {
		return tr::ayu_MediaFilterDownloadsTopic(
			tr::now,
			lt_chat,
			chat,
			lt_topic,
			sub);
	};
	if (key.topicRootId) {
		if (const auto topic = peer->forumTopicFor(key.topicRootId)) {
			return withSub(topic->title());
		}
	} else if (key.monoforumPeerId) {
		const auto sublist = session->data().peerLoaded(key.monoforumPeerId);
		if (sublist) {
			return withSub(sublist->name());
		}
	}
	return chat;
}

void BulkDownloadsBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	box->setTitle(tr::ayu_MediaFilterDownloadsTitle());
	box->setWidth(st::boxWideWidth);
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });

	const auto list = box->addRow(
		object_ptr<Ui::VerticalLayout>(box),
		style::margins(),
		style::al_justify);

	struct State {
		std::vector<BulkDownloadKey> keys;
		std::vector<not_null<RunRow*>> rows;
		bool built = false;
	};
	const auto state = box->lifetime().make_state<State>();
	const auto rebuild = [=] {
		const auto runs = BulkDownloadRuns(session);
		auto keys = runs | ranges::views::transform([](
				const BulkDownloadRun &run) {
			return run.key;
		}) | ranges::to_vector;
		if (state->built && keys == state->keys) {
			for (const auto row : state->rows) {
				row->refresh();
			}
			return;
		}
		state->built = true;
		state->keys = std::move(keys);
		state->rows.clear();
		list->clear();
		if (runs.empty()) {
			list->add(
				object_ptr<Ui::FlatLabel>(
					list,
					tr::ayu_MediaFilterDownloadsEmpty(tr::now),
					st::ayuMediaDownloadsEmpty),
				st::ayuMediaDownloadsEmptyMargin
			)->setObjectName(u"ayuMediaDownloadsEmpty"_q);
		}
		for (const auto &run : runs) {
			state->rows.push_back(list->add(object_ptr<RunRow>(
				list,
				box,
				run.download,
				BulkDownloadTitle(session, run.key))));
		}
	};
	BulkDownloadsChanged(
		session
	) | rpl::on_next(rebuild, box->lifetime());
	rebuild();
}

} // namespace Info::Media
