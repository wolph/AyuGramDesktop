/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/rp_widget.h"
#include "base/object_ptr.h"
#include "base/unique_qptr.h"
#include "info/media/info_media_bulk_download.h"
#include "info/media/info_media_filter.h"
#include "info/media/info_media_scan.h"
#include "info/media/info_media_scan_provider.h"

namespace Ui {
class SettingsSlider;
class RoundButton;
class FlatLabel;
class LinkButton;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Info::Media {

struct ScanStatus {
	MediaScan::State state = MediaScan::State::Idle;
	int scanned = 0;
	std::optional<int> total;
	ScanSummary summary;

	friend inline bool operator==(
		const ScanStatus &,
		const ScanStatus &) = default;
};

class FilterBar final : public Ui::RpWidget {
public:
	FilterBar(QWidget *parent, not_null<Window::SessionController*> window);
	~FilterBar();

	void setType(Type type);
	void setFilter(const MediaFilter &filter);
	void setStatus(ScanStatus status);
	void setFilterEnabled(bool enabled);
	void setDownload(BulkDownloadState state);

	[[nodiscard]] rpl::producer<Type> typeRequests() const;
	[[nodiscard]] rpl::producer<MediaFilter> filterRequests() const;
	[[nodiscard]] rpl::producer<> retryRequests() const;
	[[nodiscard]] rpl::producer<> selectAllRequests() const;
	[[nodiscard]] rpl::producer<> downloadAllRequests() const;
	[[nodiscard]] rpl::producer<> cancelDownloadRequests() const;
	[[nodiscard]] rpl::producer<> retryDownloadRequests() const;

protected:
	int resizeGetHeight(int newWidth) override;

private:
	void openBox();
	void refreshChips();
	void refreshStatus();
	[[nodiscard]] QString scanStatusText() const;
	[[nodiscard]] QString downloadProgressText() const;
	[[nodiscard]] QString downloadResultText() const;
	[[nodiscard]] bool downloadableType() const;
	void addChip(
		rpl::producer<QString> text,
		Fn<void(MediaFilter&)> clear);
	[[nodiscard]] int layoutChips(int left, int top, int width);

	const not_null<Window::SessionController*> _window;
	object_ptr<Ui::SettingsSlider> _types;
	object_ptr<Ui::RoundButton> _filterButton;
	object_ptr<Ui::FlatLabel> _status;
	object_ptr<Ui::LinkButton> _cancel;
	object_ptr<Ui::LinkButton> _retry;
	object_ptr<Ui::LinkButton> _selectAll;
	object_ptr<Ui::LinkButton> _downloadAll;
	object_ptr<Ui::LinkButton> _downloadCancel;
	object_ptr<Ui::LinkButton> _downloadRetry;
	std::vector<base::unique_qptr<Ui::RoundButton>> _chips;

	Type _type = Type::Photo;
	MediaFilter _filter;
	ScanStatus _scanStatus;
	BulkDownloadState _download;
	bool _settingType = false;

	rpl::event_stream<Type> _typeRequests;
	rpl::event_stream<MediaFilter> _filterRequests;
	rpl::event_stream<> _retryRequests;
	rpl::event_stream<> _selectAllRequests;
	rpl::event_stream<> _downloadAllRequests;
	rpl::event_stream<> _cancelDownloadRequests;
	rpl::event_stream<> _retryDownloadRequests;

};

} // namespace Info::Media
