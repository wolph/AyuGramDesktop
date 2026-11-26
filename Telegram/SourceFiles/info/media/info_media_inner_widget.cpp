/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_inner_widget.h"

#include <rpl/flatten_latest.h>
#include "boxes/abstract_box.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "info/media/info_media_bulk_download.h"
#include "info/media/info_media_download_box.h"
#include "info/media/info_media_list_widget.h"
#include "info/media/info_media_buttons.h"
#include "info/media/info_media_empty_widget.h"
#include "info/media/info_media_filter_bar.h"
#include "info/media/info_media_scan.h"
#include "info/media/info_media_scan_provider.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "ui/layers/generic_box.h"
#include "window/window_session_controller.h"
#include "info/profile/info_profile_icon.h"
#include "info/info_controller.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/shadow.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/search_field_controller.h"
#include "styles/style_info.h"
#include "lang/lang_keys.h"

namespace Info {
namespace Media {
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

} // namespace

InnerWidget::InnerWidget(
	QWidget *parent,
	not_null<Controller*> controller)
: RpWidget(parent)
, _controller(controller)
, _download(LookupBulkDownload(
	&controller->session(),
	BulkDownloadKeyFor(ScanKeyFor(controller))))
, _empty(this)
, _type(controller->section().mediaType()) {
	_empty->heightValue(
	) | rpl::on_next(
		[this] { refreshHeight(); },
		_empty->lifetime());
	setupFilterBar();
	_list = setupList();
	_controller->mediaSourceQueryValue(
	) | rpl::on_next([=](const QString &query) {
		const auto searching = !query.isEmpty();
		_filterBar->entity()->setFilterEnabled(!searching);
		if (searching && _filter.current().active()) {
			crl::on_main(this, [=] {
				applyFilter(MediaFilter());
			});
		}
	}, lifetime());
}

// Allows showing additional shared media links and tabs.
// Used for shared media in Saved Messages.
void InnerWidget::setupOtherTypes() {
	if (_controller->key().peer()->sharedMediaInfo() && _isStackBottom) {
		createOtherTypes();
	} else {
		_otherTypes.destroy();
		refreshHeight();
	}
}

void InnerWidget::createOtherTypes() {
	_otherTypes.create(this);
	_otherTypes->show();

	createTypeButtons();
	_otherTypes->add(object_ptr<Ui::BoxContentDivider>(_otherTypes));

	_otherTypes->resizeToWidth(width());
	_otherTypes->heightValue(
	) | rpl::on_next(
		[this] { refreshHeight(); },
		_otherTypes->lifetime());
}

void InnerWidget::createTypeButtons() {
	auto wrap = _otherTypes->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
		_otherTypes,
		object_ptr<Ui::VerticalLayout>(_otherTypes)));
	auto content = wrap->entity();
	content->add(object_ptr<Ui::FixedHeightWidget>(
		content,
		st::infoProfileSkip));

	auto tracker = Ui::MultiSlideTracker();
	const auto peer = _controller->key().peer();
	const auto topic = _controller->key().topic();
	const auto sublist = _controller->key().sublist();
	const auto topicRootId = topic ? topic->rootId() : MsgId();
	const auto monoforumPeerId = sublist
		? sublist->sublistPeer()->id
		: PeerId();
	const auto migrated = _controller->migrated();
	const auto addMediaButton = [&](
			Type buttonType,
			const style::icon &icon) {
		if (buttonType == type()) {
			return;
		}
		auto result = AddButton(
			content,
			_controller,
			peer,
			topicRootId,
			monoforumPeerId,
			migrated,
			buttonType,
			tracker);
		object_ptr<Profile::FloatingIcon>(
			result,
			icon,
			st::infoSharedMediaButtonIconPosition)->show();
	};

	addMediaButton(Type::Photo, st::infoIconMediaPhoto);
	addMediaButton(Type::Video, st::infoIconMediaVideo);
	addMediaButton(Type::File, st::infoIconMediaFile);
	addMediaButton(Type::MusicFile, st::infoIconMediaAudio);
	addMediaButton(Type::Link, st::infoIconMediaLink);
	addMediaButton(Type::RoundVoiceFile, st::infoIconMediaVoice);
	addMediaButton(Type::GIF, st::infoIconMediaGif);

	content->add(object_ptr<Ui::FixedHeightWidget>(
		content,
		st::infoProfileSkip));
	wrap->toggleOn(tracker.atLeastOneShownValue());
	wrap->finishAnimating();
}

Type InnerWidget::type() const {
	return _type.current();
}

rpl::producer<Type> InnerWidget::typeValue() const {
	return _type.value();
}

MediaFilter InnerWidget::filter() const {
	return _filter.current();
}

void InnerWidget::visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) {
	_visibleTop = visibleTop;
	_visibleBottom = visibleBottom;
	setChildVisibleTopBottom(_list, visibleTop, visibleBottom);
}

bool InnerWidget::showInternal(not_null<Memento*> memento) {
	if (!_controller->validateMementoPeer(memento)) {
		return false;
	}
	auto mementoType = memento->section().mediaType();
	if (mementoType == type()) {
		restoreState(memento);
		return true;
	}
	return false;
}

object_ptr<ListWidget> InnerWidget::setupList() {
	auto provider = std::unique_ptr<ListProvider>();
	if (_filter.current().active()) {
		ensureScan();
		auto scanned = std::make_unique<ScanProvider>(
			_controller,
			_scan,
			_filter.current());
		_scanProvider = scanned.get();
		provider = std::move(scanned);
	}
	auto result = object_ptr<ListWidget>(
		this,
		_controller,
		std::move(provider));
	result->heightValue(
	) | rpl::on_next(
		[this] { refreshHeight(); },
		result->lifetime());
	using namespace rpl::mappers;
	result->scrollToRequests(
	) | rpl::map([widget = result.data()](int to) {
		return Ui::ScrollToRequest {
			widget->y() + to,
			-1
		};
	}) | rpl::start_to_stream(
		_scrollToRequests,
		result->lifetime());
	result->setDownloadSelectedEnabled(!_download->state().running);
	result->downloadSelectedRequests(
	) | rpl::on_next([=] {
		crl::on_main(this, [=] { requestDownloadSelected(); });
	}, result->lifetime());
	_selectedLists.fire(result->selectedListValue());
	_listTops.fire(result->topValue());
	_empty->setType(type());
	_controller->mediaSourceQueryValue(
	) | rpl::on_next([this](const QString &query) {
		_empty->setSearchQuery(query);
	}, result->lifetime());
	if (_scanProvider) {
		_scanProvider->refreshed(
		) | rpl::on_next([=] {
			refreshScanStatus();
		}, result->lifetime());
	}
	refreshScanStatus();
	return result;
}

void InnerWidget::setupFilterBar() {
	_filterBar.create(
		this,
		object_ptr<FilterBar>(this, _controller->parentController()));
	const auto bar = _filterBar->entity();
	auto statusNeeded = _download->stateValue(
	) | rpl::map([](const BulkDownloadState &state) {
		return state.running || (state.failed > 0);
	}) | rpl::distinct_until_changed();
	_filterBar->toggleOn(rpl::combine(
		FilterBarShownValue(),
		std::move(statusNeeded)
	) | rpl::map([](bool shown, bool statusNeeded) {
		return shown || statusNeeded;
	}));
	_filterBar->finishAnimating();
	FilterBarShownValue(
	) | rpl::on_next([=](bool shown) {
		bar->setStatusOnly(!shown);
	}, bar->lifetime());
	_filterBar->heightValue(
	) | rpl::on_next([this] { refreshHeight(); }, _filterBar->lifetime());

	_type.value(
	) | rpl::on_next([=](Type type) {
		bar->setType(type);
	}, bar->lifetime());
	_filter.value(
	) | rpl::on_next([=](const MediaFilter &filter) {
		bar->setFilter(filter);
	}, bar->lifetime());

	bar->typeRequests(
	) | rpl::on_next([=](Type type) {
		switchType(type);
	}, bar->lifetime());
	bar->filterRequests(
	) | rpl::on_next([=](MediaFilter filter) {
		applyFilter(filter);
	}, bar->lifetime());
	bar->retryRequests(
	) | rpl::on_next([=] {
		if (_scan) {
			_scan->start();
		}
	}, bar->lifetime());
	bar->selectAllRequests(
	) | rpl::on_next([=] {
		if (_scanProvider && _list) {
			_list->selectItems(_scanProvider->selectAllIds());
		}
	}, bar->lifetime());
	setupDownload();
}

void InnerWidget::setupDownload() {
	const auto bar = _filterBar->entity();
	const auto download = _download;
	download->stateValue(
	) | rpl::on_next([=](const BulkDownloadState &state) {
		bar->setDownload(state);
		if (_list) {
			_list->setDownloadSelectedEnabled(!state.running);
		}
	}, bar->lifetime());

	bar->cancelDownloadRequests(
	) | rpl::on_next([=] {
		crl::on_main(bar, [=] { download->cancel(); });
	}, bar->lifetime());
	bar->retryDownloadRequests(
	) | rpl::on_next([=] {
		crl::on_main(bar, [=] { download->retryFailed(); });
	}, bar->lifetime());
}

bool InnerWidget::canDownloadAll() const {
	return IsDownloadType(type()) && !_download->state().running;
}

void InnerWidget::requestDownloadAll() {
	if (!canDownloadAll()) {
		return;
	}
	chooseDownloadFolder([=](const QString &folder) {
		showDownloadBox(folder);
	});
}

void InnerWidget::chooseDownloadFolder(
		Fn<void(const QString &folder)> chosen) {
	auto &last = LastDownloadFolder();
	const auto initial = last.isEmpty()
		? DefaultDownloadFolder(&_controller->session())
		: last;
	FileDialog::GetFolder(
		this,
		tr::ayu_MediaFilterDownloadTitle(tr::now),
		initial,
		crl::guard(this, [=](QString &&folder) {
			if (folder.isEmpty()) {
				return;
			}
			LastDownloadFolder() = folder;
			chosen(folder);
		}));
}

void InnerWidget::ensureScan() {
	const auto scan = LookupScan(
		&_controller->session(),
		ScanKeyFor(_controller));
	if (_scan != scan) {
		_scanLifetime.destroy();
		_scan = scan;
		_scan->updates(
		) | rpl::on_next([=] {
			refreshScanStatus();
		}, _scanLifetime);
	}
	if (_scan->state() == MediaScan::State::Idle
		|| _scan->state() == MediaScan::State::Failed) {
		_scan->start();
	}
}

void InnerWidget::refreshScanStatus() {
	if (!_filterBar) {
		return;
	}
	_filterBar->entity()->setStatus({
		.state = _scan ? _scan->state() : MediaScan::State::Idle,
		.scanned = _scan ? _scan->scanned() + _scan->skipped() : 0,
		.total = _scan ? _scan->total() : std::nullopt,
		.summary = _scanProvider ? _scanProvider->summary() : ScanSummary(),
	});
}

void InnerWidget::rebuildList() {
	_scanProvider = nullptr;
	_list.destroy();
	_list = setupList();
	_list->resizeToWidth(width());
	_list->show();
	refreshHeight();
	setChildVisibleTopBottom(_list, _visibleTop, _visibleBottom);
}

void InnerWidget::applyFilter(MediaFilter filter) {
	const auto wasActive = _filter.current().active();
	if (_filter.current() == filter) {
		return;
	}
	_filter = filter;
	if (filter.active() && wasActive && _scanProvider) {
		_scanProvider->setFilter(filter);
		refreshScanStatus();
		return;
	}
	rebuildList();
	if (!filter.active()
		&& _scan
		&& _scan->state() == MediaScan::State::Running) {
		_scan->cancel();
	}
}

void InnerWidget::showDownloadBox(const QString &folder) {
	const auto session = &_controller->session();
	const auto key = ScanKeyFor(_controller);
	const auto download = _download;
	_controller->parentController()->uiShow()->show(Box(
		DownloadBox,
		DownloadBoxArgs{
			.session = session,
			.key = key,
			.filter = _filter.current(),
			.folder = folder,
			.confirmed = [=](std::vector<ScanEntry> entries) {
				download->start(std::move(entries), folder);
			},
		}));
}

void InnerWidget::requestDownloadSelected() {
	chooseDownloadFolder([=](const QString &folder) {
		downloadSelected(folder);
	});
}

void InnerWidget::downloadSelected(const QString &folder) {
	if (!_list || _download->state().running) {
		return;
	}
	const auto ids = _list->collectDownloadableIds();
	if (ids.empty()) {
		return;
	} else if (!BulkFolderWritable(folder)) {
		_controller->parentController()->showToast(
			tr::ayu_MediaFilterDownloadNoWrite(tr::now));
		return;
	}
	const auto owner = &_controller->session().data();
	auto entries = std::vector<ScanEntry>();
	entries.reserve(ids.size());
	for (const auto &id : ids) {
		if (const auto item = owner->message(id)) {
			if (const auto entry = ScanEntryFor(item)) {
				entries.push_back(*entry);
			}
		}
	}
	if (entries.empty()) {
		return;
	}
	ranges::sort(entries, [](const ScanEntry &a, const ScanEntry &b) {
		return std::pair(a.date, a.fullId.msg)
			< std::pair(b.date, b.fullId.msg);
	});
	_download->start(std::move(entries), folder);
	_list->selectionAction(SelectionAction::Clear);
}

std::shared_ptr<Memento> InnerWidget::makeMemento(Type type) const {
	const auto key = _controller->key();
	auto result = key.topic()
		? std::make_shared<Memento>(key.topic(), type)
		: key.sublist()
		? std::make_shared<Memento>(key.sublist(), type)
		: std::make_shared<Memento>(
			key.peer(),
			_controller->migratedPeerId(),
			type);
	result->setFilter(_filter.current());
	return result;
}

void InnerWidget::switchType(Type type) {
	if (type == this->type()) {
		return;
	}
	const auto memento = makeMemento(type);
	_controller->setSection(memento.get());
	_type = type;
	_scanLifetime.destroy();
	_scan = nullptr;
	rebuildList();
}

void InnerWidget::saveState(not_null<Memento*> memento) {
	memento->setFilter(_filter.current());
	_list->saveState(memento);
}

void InnerWidget::restoreState(not_null<Memento*> memento) {
	if (memento->filter() != _filter.current()) {
		_filter = memento->filter();
		rebuildList();
	}
	_list->restoreState(memento);
}

rpl::producer<SelectedItems> InnerWidget::selectedListValue() const {
	return _selectedLists.events_starting_with(
		_list->selectedListValue()
	) | rpl::flatten_latest();
}

void InnerWidget::selectionAction(SelectionAction action) {
	_list->selectionAction(action);
}

InnerWidget::~InnerWidget() = default;

int InnerWidget::resizeGetHeight(int newWidth) {
	_inResize = true;
	auto guard = gsl::finally([this] { _inResize = false; });

	if (_otherTypes) {
		_otherTypes->resizeToWidth(newWidth);
	}
	if (_filterBar) {
		_filterBar->resizeToWidth(newWidth);
	}
	if (_list) {
		_list->resizeToWidth(newWidth);
	}
	_empty->resizeToWidth(newWidth);
	return recountHeight();
}

void InnerWidget::refreshHeight() {
	if (_inResize) {
		return;
	}
	resize(width(), recountHeight());
}

int InnerWidget::recountHeight() {
	auto top = 0;
	if (_otherTypes) {
		_otherTypes->moveToLeft(0, top);
		top += _otherTypes->heightNoMargins() - st::lineWidth;
	}
	if (_filterBar) {
		_filterBar->moveToLeft(0, top);
		top += _filterBar->heightNoMargins();
	}
	auto listHeight = 0;
	if (_list) {
		_list->moveToLeft(0, top);
		listHeight = _list->heightNoMargins();
		top += listHeight;
	}
	if (listHeight > _emptyHeightThreshold && !_empty->loading()) {
		_empty->hide();
	} else {
		_empty->show();
		_empty->moveToLeft(0, top);
		top += _empty->heightNoMargins();
	}
	return top;
}

void InnerWidget::setScrollHeightValue(rpl::producer<int> value) {
	using namespace rpl::mappers;
	_empty->setFullHeight(rpl::combine(
		std::move(value),
		_listTops.events_starting_with(
			_list->topValue()
		) | rpl::flatten_latest(),
		_1 - _2));
}

rpl::producer<Ui::ScrollToRequest> InnerWidget::scrollToRequests() const {
	return _scrollToRequests.events();
}

bool InnerWidget::processZoomWheel(not_null<QWheelEvent*> e) {
	return _list->processZoomWheel(e);
}

void InnerWidget::zoomIn() {
	_list->zoomIn();
}

void InnerWidget::zoomOut() {
	_list->zoomOut();
}

bool InnerWidget::canZoomIn() const {
	return _list->canZoomIn();
}

bool InnerWidget::canZoomOut() const {
	return _list->canZoomOut();
}

void InnerWidget::jumpToMessage(MsgId msgId) {
	_empty->setLoading(true);
	_emptyHeightThreshold = st::semiboldFont->height;
	_list->jumpToMessage(msgId);
	_emptyLoadingLifetime = _list->heightValue(
	) | rpl::skip(1) | rpl::filter(
		rpl::mappers::_1 > _emptyHeightThreshold
	) | rpl::take(1) | rpl::on_next([=](int height) {
		_empty->setLoading(false);
		_emptyHeightThreshold = 0;
		recountHeight();
	});
}

} // namespace Media
} // namespace Info
