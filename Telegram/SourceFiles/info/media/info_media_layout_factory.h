/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "info/media/info_media_common.h"

class HistoryItem;

namespace Info::Media {

[[nodiscard]] std::unique_ptr<BaseLayout> CreateMediaLayout(
	not_null<HistoryItem*> item,
	not_null<Overview::Layout::Delegate*> delegate,
	Type type,
	bool showSize);

} // namespace Info::Media
