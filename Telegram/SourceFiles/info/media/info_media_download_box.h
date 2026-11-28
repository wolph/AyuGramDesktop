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

namespace Window {
class SessionController;
} // namespace Window

namespace Info::Media {

struct DownloadBoxArgs {
	not_null<Main::Session*> session;
	ScanKey key;
	MediaFilter filter;
	QString folder;
	std::optional<Type> only;
	Fn<void(std::vector<ScanEntry>)> confirmed;
};

void DownloadBox(not_null<Ui::GenericBox*> box, DownloadBoxArgs &&args);

void ChooseDownloadFolder(
	not_null<QWidget*> parent,
	not_null<Main::Session*> session,
	Fn<void(const QString &folder)> chosen);

[[nodiscard]] bool CanDownloadAll(
	not_null<Main::Session*> session,
	const ScanKey &key);
void ShowDownloadBox(
	not_null<Window::SessionController*> controller,
	const ScanKey &key,
	const MediaFilter &filter,
	const QString &folder,
	std::optional<Type> only = std::nullopt);
void RequestDownloadAll(
	not_null<Window::SessionController*> controller,
	const ScanKey &key,
	const MediaFilter &filter,
	std::optional<Type> only = std::nullopt);

} // namespace Info::Media
