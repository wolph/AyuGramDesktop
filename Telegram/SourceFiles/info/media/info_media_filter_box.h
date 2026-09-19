/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "info/media/info_media_filter.h"

namespace Ui {
class GenericBox;
} // namespace Ui

namespace Info::Media {

void FilterBox(
	not_null<Ui::GenericBox*> box,
	MediaFilter current,
	Fn<void(MediaFilter)> done);

} // namespace Info::Media
