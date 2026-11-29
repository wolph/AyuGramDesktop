/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "base/timer.h"
#include "info/media/info_media_common.h"
#include "info/media/info_media_filter.h"
#include "info/media/info_media_scan.h"

namespace Info {
class AbstractController;
} // namespace Info

namespace Info::Media {

struct ScanSummary {
	int count = 0;
	int shown = 0;
	int64 bytes = 0;

	friend inline bool operator==(
		const ScanSummary &,
		const ScanSummary &) = default;
};

[[nodiscard]] std::vector<ScanEntry> FilterEntries(
	const std::vector<ScanEntry> &entries,
	const MediaFilter &filter,
	Type type);

class ScanProvider final
	: public ListProvider
	, private ListSectionDelegate {
public:
	ScanProvider(
		not_null<AbstractController*> controller,
		not_null<MediaScan*> scan,
		MediaFilter filter);

	void setFilter(MediaFilter filter);
	[[nodiscard]] ScanSummary summary() const {
		return _summary;
	}
	[[nodiscard]] const std::vector<ScanEntry> &filtered() const {
		return _filtered;
	}
	[[nodiscard]] MessageIdsList selectAllIds() const;

	Type type() override;
	bool hasSelectRestriction() override;
	rpl::producer<bool> hasSelectRestrictionChanges() override;
	bool isPossiblyMyItem(not_null<const HistoryItem*> item) override;

	std::optional<int> fullCount() override;

	void restart() override;
	void checkPreload(
		QSize viewport,
		not_null<BaseLayout*> topLayout,
		not_null<BaseLayout*> bottomLayout,
		bool preloadTop,
		bool preloadBottom) override;
	void refreshViewer() override;
	rpl::producer<> refreshed() override;

	std::vector<ListSection> fillSections(
		not_null<Overview::Layout::Delegate*> delegate) override;
	rpl::producer<not_null<BaseLayout*>> layoutRemoved() override;
	BaseLayout *lookupLayout(const HistoryItem *item) override;
	bool isMyItem(not_null<const HistoryItem*> item) override;
	bool isAfter(
		not_null<const HistoryItem*> a,
		not_null<const HistoryItem*> b) override;

	void setSearchQuery(QString query) override;
	void jumpToMessage(MsgId, Fn<void(FullMsgId)> done) override;

	bool showSizeOnTiles() override;

	ListItemSelectionData computeSelectionData(
		not_null<const HistoryItem*> item,
		TextSelection selection) override;
	void applyDragSelection(
		ListSelectedMap &selected,
		not_null<const HistoryItem*> fromItem,
		bool skipFrom,
		not_null<const HistoryItem*> tillItem,
		bool skipTill) override;

	bool allowSaveFileAs(
		not_null<const HistoryItem*> item,
		not_null<DocumentData*> document) override;
	QString showInFolderPath(
		not_null<const HistoryItem*> item,
		not_null<DocumentData*> document) override;

	int64 scrollTopStatePosition(not_null<HistoryItem*> item) override;
	HistoryItem *scrollTopStateItem(ListScrollTopState state) override;
	void saveState(
		not_null<Memento*> memento,
		ListScrollTopState scrollState) override;
	void restoreState(
		not_null<Memento*> memento,
		Fn<void(ListScrollTopState)> restoreScrollState) override;

private:
	bool sectionHasFloatingHeader() override;
	QString sectionTitle(not_null<const BaseLayout*> item) override;
	bool sectionItemBelongsHere(
		not_null<const BaseLayout*> item,
		not_null<const BaseLayout*> previous) override;

	void rebuild();
	[[nodiscard]] int indexOf(not_null<const HistoryItem*> item) const;
	[[nodiscard]] BaseLayout *getLayout(
		const ScanEntry &entry,
		not_null<Overview::Layout::Delegate*> delegate);
	void markLayoutsStale();
	void clearStaleLayouts();
	void itemRemoved(not_null<const HistoryItem*> item);

	const not_null<AbstractController*> _controller;
	const not_null<MediaScan*> _scan;
	const not_null<PeerData*> _peer;
	PeerData * const _migrated = nullptr;
	const Type _type = Type::Photo;
	MediaFilter _filter;

	std::vector<ScanEntry> _filtered;
	base::flat_map<FullMsgId, int> _positions;
	ScanSummary _summary;
	std::unordered_map<UniversalMsgId, CachedItem> _layouts;
	rpl::event_stream<not_null<BaseLayout*>> _layoutRemoved;
	rpl::event_stream<> _refreshed;
	crl::time _lastRebuild = 0;
	base::Timer _rebuildTimer;

	rpl::lifetime _lifetime;

};

} // namespace Info::Media
