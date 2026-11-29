/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/rp_widget.h"
#include "ui/widgets/scroll_area.h"
#include "base/unique_qptr.h"
#include "info/media/info_media_widget.h"
#include "info/media/info_media_list_widget.h"
#include "info/media/info_media_filter.h"

namespace Ui {
class VerticalLayout;
class SearchFieldController;
template <typename Widget>
class SlideWrap;
} // namespace Ui

namespace Info {
class Controller;
} // namespace Info

namespace Info::Media {

class Memento;
class ListWidget;
class EmptyWidget;
class FilterBar;
class MediaScan;
class ScanProvider;
class BulkDownload;

class InnerWidget final : public Ui::RpWidget {
public:
	InnerWidget(
		QWidget *parent,
		not_null<Controller*> controller);

	bool showInternal(not_null<Memento*> memento);
	void setIsStackBottom(bool isStackBottom) {
		_isStackBottom = isStackBottom;
		setupOtherTypes();
	}

	void saveState(not_null<Memento*> memento);
	void restoreState(not_null<Memento*> memento);

	void setScrollHeightValue(rpl::producer<int> value);

	rpl::producer<Ui::ScrollToRequest> scrollToRequests() const;
	rpl::producer<SelectedItems> selectedListValue() const;
	void selectionAction(SelectionAction action);

	void jumpToMessage(MsgId msgId);

	bool processZoomWheel(not_null<QWheelEvent*> e);
	void zoomIn();
	void zoomOut();
	[[nodiscard]] bool canZoomIn() const;
	[[nodiscard]] bool canZoomOut() const;

	[[nodiscard]] Type type() const;
	[[nodiscard]] rpl::producer<Type> typeValue() const;
	void switchType(Type type);

	[[nodiscard]] MediaFilter filter() const;
	void applyFilter(MediaFilter filter);
	[[nodiscard]] bool canDownloadAll() const;
	[[nodiscard]] bool downloadRunning() const;
	void requestDownloadAll(std::optional<Type> only = std::nullopt);
	void showDownloadBox(
		const QString &folder,
		std::optional<Type> only = std::nullopt);
	void requestDownloadSelected();
	void downloadSelected(const QString &folder);

	~InnerWidget();

protected:
	int resizeGetHeight(int newWidth) override;
	void visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) override;

private:
	int recountHeight();
	void refreshHeight();
	// Allows showing additional shared media links and tabs.
	// Used for shared media in Saved Messages.
	void setupOtherTypes();
	void createOtherTypes();
	void createTypeButtons();
	void setupFilterBar();
	void setupDownload();
	void chooseDownloadFolder(Fn<void(const QString &folder)> chosen);
	void rebuildList();
	void ensureScan();
	void refreshScanStatus();
	[[nodiscard]] std::shared_ptr<Memento> makeMemento(Type type) const;

	object_ptr<ListWidget> setupList();

	const not_null<Controller*> _controller;
	const not_null<BulkDownload*> _download;

	object_ptr<Ui::VerticalLayout> _otherTypes = { nullptr };
	object_ptr<Ui::SlideWrap<FilterBar>> _filterBar = { nullptr };
	object_ptr<ListWidget> _list = { nullptr };
	object_ptr<EmptyWidget> _empty;

	rpl::variable<Type> _type;
	rpl::variable<MediaFilter> _filter;
	MediaScan *_scan = nullptr;
	ScanProvider *_scanProvider = nullptr;
	rpl::lifetime _scanLifetime;

	int _visibleTop = 0;
	int _visibleBottom = 0;
	bool _inResize = false;
	bool _isStackBottom = false;

	rpl::event_stream<Ui::ScrollToRequest> _scrollToRequests;
	rpl::event_stream<rpl::producer<SelectedItems>> _selectedLists;
	rpl::event_stream<rpl::producer<int>> _listTops;

	int _emptyHeightThreshold = 0;
	rpl::lifetime _emptyLoadingLifetime;

};

} // namespace Info::Media
