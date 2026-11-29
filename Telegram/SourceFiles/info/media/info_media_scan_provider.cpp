/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_scan_provider.h"

#include "config.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_helpers.h"
#include "info/info_controller.h"
#include "info/media/info_media_layout_factory.h"
#include "info/media/info_media_list_section.h"
#include "info/media/info_media_widget.h"
#include "lang/lang_keys.h"
#include "layout/layout_selection.h"
#include "main/main_session.h"

namespace Info::Media {
namespace {

constexpr auto kScanRebuildDelay = crl::time(300);
constexpr auto kMaxShownEntries = 3000;

void SortEntries(std::vector<ScanEntry> &entries, FilterSort sort) {
	const auto byId = [](const ScanEntry &a, const ScanEntry &b) {
		return a.universalId > b.universalId;
	};
	switch (sort) {
	case FilterSort::Date:
		ranges::sort(entries, byId);
		break;
	case FilterSort::Size:
		ranges::stable_sort(entries, [&](
				const ScanEntry &a,
				const ScanEntry &b) {
			return (a.size != b.size) ? (a.size > b.size) : byId(a, b);
		});
		break;
	case FilterSort::Duration:
		ranges::stable_sort(entries, [&](
				const ScanEntry &a,
				const ScanEntry &b) {
			return (a.duration != b.duration)
				? (a.duration > b.duration)
				: byId(a, b);
		});
		break;
	}
}

} // namespace

std::vector<ScanEntry> FilterEntries(
		const std::vector<ScanEntry> &entries,
		const MediaFilter &filter,
		Type type) {
	auto effective = filter;
	if (type == Type::Photo) {
		effective.minDuration = std::nullopt;
		effective.maxDuration = std::nullopt;
	}
	auto result = std::vector<ScanEntry>();
	for (const auto &entry : entries) {
		if (effective.matches(entry.size, entry.duration)) {
			result.push_back(entry);
		}
	}
	SortEntries(result, effective.sort);
	return result;
}

ScanProvider::ScanProvider(
	not_null<AbstractController*> controller,
	not_null<MediaScan*> scan,
	MediaFilter filter)
: _controller(controller)
, _scan(scan)
, _peer(controller->key().peer())
, _migrated(controller->migrated())
, _type(controller->section().mediaType())
, _filter(filter)
, _rebuildTimer([=] { rebuild(); }) {
	_controller->session().data().itemRemoved(
	) | rpl::on_next([this](auto item) {
		itemRemoved(item);
	}, _lifetime);

	style::PaletteChanged(
	) | rpl::on_next([=] {
		for (auto &layout : _layouts) {
			layout.second.item->invalidateCache();
		}
	}, _lifetime);

	_scan->updates(
	) | rpl::on_next([=] {
		const auto elapsed = crl::now() - _lastRebuild;
		if (elapsed >= kScanRebuildDelay) {
			rebuild();
		} else if (!_rebuildTimer.isActive()) {
			_rebuildTimer.callOnce(kScanRebuildDelay - elapsed);
		}
	}, _lifetime);

	rebuild();
}

void ScanProvider::setFilter(MediaFilter filter) {
	if (_filter == filter) {
		return;
	}
	const auto sizeWas = _filter.sizeActive();
	_filter = filter;
	if (sizeWas != _filter.sizeActive()) {
		markLayoutsStale();
		clearStaleLayouts();
	}
	rebuild();
}

void ScanProvider::rebuild() {
	_filtered = FilterEntries(_scan->entries(), _filter, _type);
	auto summary = ScanSummary{ .count = int(_filtered.size()) };
	for (const auto &entry : _filtered) {
		summary.bytes += entry.size;
	}
	summary.shown = std::min(int(_filtered.size()), kMaxShownEntries);
	_positions.clear();
	_positions.reserve(_filtered.size());
	for (auto i = 0; i != int(_filtered.size()); ++i) {
		_positions.emplace(_filtered[i].fullId, i);
	}
	_summary = summary;
	_refreshed.fire({});
	_lastRebuild = crl::now();
}

MessageIdsList ScanProvider::selectAllIds() const {
	auto result = MessageIdsList();
	const auto limit = std::min(int(_filtered.size()), int(MaxSelectedItems));
	result.reserve(limit);
	for (auto i = 0; i != limit; ++i) {
		result.push_back(_filtered[i].fullId);
	}
	return result;
}

Type ScanProvider::type() {
	return _type;
}

bool ScanProvider::hasSelectRestriction() {
	return PeerHasSelectRestriction(_peer);
}

rpl::producer<bool> ScanProvider::hasSelectRestrictionChanges() {
	return PeerSelectRestrictionChanges(_peer);
}

bool ScanProvider::isPossiblyMyItem(not_null<const HistoryItem*> item) {
	return isMyItem(item);
}

std::optional<int> ScanProvider::fullCount() {
	return int(_filtered.size());
}

void ScanProvider::restart() {
	_layouts.clear();
	rebuild();
}

void ScanProvider::checkPreload(
		QSize viewport,
		not_null<BaseLayout*> topLayout,
		not_null<BaseLayout*> bottomLayout,
		bool preloadTop,
		bool preloadBottom) {
}

void ScanProvider::refreshViewer() {
	rebuild();
}

rpl::producer<> ScanProvider::refreshed() {
	return _refreshed.events();
}

bool ScanProvider::sectionHasFloatingHeader() {
	return false;
}

QString ScanProvider::sectionTitle(not_null<const BaseLayout*> item) {
	if (_filter.sort != FilterSort::Date) {
		return QString();
	}
	switch (_type) {
	case Type::Link:
		return langDayOfMonthFull(item->dateTime().date());
	case Type::MusicFile:
		return QString();
	default:
		return langMonthFull(item->dateTime().date());
	}
}

bool ScanProvider::sectionItemBelongsHere(
		not_null<const BaseLayout*> item,
		not_null<const BaseLayout*> previous) {
	if (_filter.sort != FilterSort::Date) {
		return true;
	}
	const auto date = item->dateTime().date();
	const auto sectionDate = previous->dateTime().date();
	switch (_type) {
	case Type::Link:
		return date == sectionDate;
	case Type::MusicFile:
		return true;
	default:
		return date.year() == sectionDate.year()
			&& date.month() == sectionDate.month();
	}
}

std::vector<ListSection> ScanProvider::fillSections(
		not_null<Overview::Layout::Delegate*> delegate) {
	markLayoutsStale();
	const auto guard = gsl::finally([&] { clearStaleLayouts(); });

	auto result = std::vector<ListSection>();
	auto section = ListSection(_type, sectionDelegate());
	for (auto i = 0; i != _summary.shown; ++i) {
		if (const auto layout = getLayout(_filtered[i], delegate)) {
			if (!section.addItem(layout)) {
				section.finishSection();
				result.push_back(std::move(section));
				section = ListSection(_type, sectionDelegate());
				section.addItem(layout);
			}
		}
	}
	if (!section.empty()) {
		section.finishSection();
		result.push_back(std::move(section));
	}
	return result;
}

BaseLayout *ScanProvider::getLayout(
		const ScanEntry &entry,
		not_null<Overview::Layout::Delegate*> delegate) {
	auto it = _layouts.find(entry.universalId);
	if (it == _layouts.end()) {
		const auto item = _controller->session().data().message(entry.fullId);
		if (!item) {
			return nullptr;
		}
		auto layout = CreateMediaLayout(
			item,
			delegate,
			_type,
			showSizeOnTiles());
		if (!layout) {
			return nullptr;
		}
		layout->initDimensions();
		it = _layouts.emplace(entry.universalId, std::move(layout)).first;
	}
	it->second.stale = false;
	return it->second.item.get();
}

void ScanProvider::markLayoutsStale() {
	for (auto &layout : _layouts) {
		layout.second.stale = true;
	}
}

void ScanProvider::clearStaleLayouts() {
	for (auto i = _layouts.begin(); i != _layouts.end();) {
		if (i->second.stale) {
			_layoutRemoved.fire(i->second.item.get());
			i = _layouts.erase(i);
		} else {
			++i;
		}
	}
}

rpl::producer<not_null<BaseLayout*>> ScanProvider::layoutRemoved() {
	return _layoutRemoved.events();
}

BaseLayout *ScanProvider::lookupLayout(const HistoryItem *item) {
	if (!item) {
		return nullptr;
	}
	const auto i = _layouts.find(GetUniversalId(item));
	return (i != _layouts.end()) ? i->second.item.get() : nullptr;
}

bool ScanProvider::isMyItem(not_null<const HistoryItem*> item) {
	const auto peer = item->history()->peer;
	return (_peer == peer) || (_migrated == peer);
}

int ScanProvider::indexOf(not_null<const HistoryItem*> item) const {
	const auto i = _positions.find(item->fullId());
	return (i != end(_positions)) ? i->second : -1;
}

bool ScanProvider::isAfter(
		not_null<const HistoryItem*> a,
		not_null<const HistoryItem*> b) {
	if (a == b) {
		return false;
	}
	const auto indexA = indexOf(a);
	const auto indexB = indexOf(b);
	return (indexA >= 0) && (indexB >= 0) && (indexA > indexB);
}

void ScanProvider::setSearchQuery(QString query) {
	Unexpected("Media::ScanProvider::setSearchQuery.");
}

void ScanProvider::jumpToMessage(MsgId, Fn<void(FullMsgId)> done) {
}

bool ScanProvider::showSizeOnTiles() {
	return _filter.sizeActive();
}

ListItemSelectionData ScanProvider::computeSelectionData(
		not_null<const HistoryItem*> item,
		TextSelection selection) {
	auto result = ListItemSelectionData(selection);
	result.canDelete = item->canDelete();
	result.canForward = item->allowsForward();
	result.canDownload = IsDownloadType(_type) && HasPhotoOrVideo(item);
	return result;
}

void ScanProvider::applyDragSelection(
		ListSelectedMap &selected,
		not_null<const HistoryItem*> fromItem,
		bool skipFrom,
		not_null<const HistoryItem*> tillItem,
		bool skipTill) {
	auto from = indexOf(fromItem);
	auto till = indexOf(tillItem);
	if (from < 0 || till < 0) {
		return;
	}
	if (skipFrom) {
		++from;
	}
	if (!skipTill) {
		++till;
	}
	if (from >= till) {
		selected.clear();
		return;
	}
	for (auto i = selected.begin(); i != selected.end();) {
		const auto index = indexOf(i->first);
		if (index < from || index >= till) {
			i = selected.erase(i);
		} else {
			++i;
		}
	}
	for (auto index = from; index != till; ++index) {
		const auto item = _controller->session().data().message(
			_filtered[index].fullId);
		if (item) {
			ChangeItemSelection(
				selected,
				item,
				computeSelectionData(item, FullSelection));
		}
	}
}

bool ScanProvider::allowSaveFileAs(
		not_null<const HistoryItem*> item,
		not_null<DocumentData*> document) {
	return item->allowsForward();
}

QString ScanProvider::showInFolderPath(
		not_null<const HistoryItem*> item,
		not_null<DocumentData*> document) {
	return document->filepath(true);
}

int64 ScanProvider::scrollTopStatePosition(not_null<HistoryItem*> item) {
	return std::max(indexOf(item), 0);
}

HistoryItem *ScanProvider::scrollTopStateItem(ListScrollTopState state) {
	if (state.item && indexOf(state.item) >= 0) {
		return state.item;
	} else if (_filtered.empty()) {
		return nullptr;
	}
	const auto index = std::clamp(
		int(state.position),
		0,
		int(_filtered.size()) - 1);
	return _controller->session().data().message(_filtered[index].fullId);
}

void ScanProvider::saveState(
		not_null<Memento*> memento,
		ListScrollTopState scrollState) {
	if (scrollState.item) {
		memento->setScrollTopItem(scrollState.item->globalId());
		memento->setScrollTopItemPosition(scrollState.position);
		memento->setScrollTopShift(scrollState.shift);
	}
}

void ScanProvider::restoreState(
		not_null<Memento*> memento,
		Fn<void(ListScrollTopState)> restoreScrollState) {
	const auto item = MessageByGlobalId(memento->scrollTopItem());
	if (item) {
		restoreScrollState({
			.position = memento->scrollTopItemPosition(),
			.item = item,
			.shift = memento->scrollTopShift(),
		});
	}
}

void ScanProvider::itemRemoved(not_null<const HistoryItem*> item) {
	const auto id = GetUniversalId(item);
	if (const auto i = _layouts.find(id); i != end(_layouts)) {
		_layoutRemoved.fire(i->second.item.get());
		_layouts.erase(i);
	}
}

} // namespace Info::Media
