/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "info/media/info_media_filter.h"
#include "info/media/info_media_scan.h"

namespace Ui {
class GenericBox;
} // namespace Ui

namespace Main {
class Session;
} // namespace Main

namespace Info::Media {

struct DownloadBoxArgs {
	not_null<Main::Session*> session;
	ScanKey key;
	MediaFilter filter;
	QString folder;
	Fn<void(std::vector<ScanEntry>)> confirmed;
};

void DownloadBox(not_null<Ui::GenericBox*> box, DownloadBoxArgs &&args);

} // namespace Info::Media
