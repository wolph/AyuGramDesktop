/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "storage/storage_shared_media.h"

namespace Info::Media {

using Type = Storage::SharedMediaType;

inline constexpr auto kFilterBarPref = std::string_view("ayu_media_filter_bar");

enum class FilterSort : uchar {
	Date,
	Size,
	Duration,
};

struct MediaFilter {
	std::optional<int64> minSize;
	std::optional<int64> maxSize;
	std::optional<crl::time> minDuration;
	std::optional<crl::time> maxDuration;
	FilterSort sort = FilterSort::Date;

	[[nodiscard]] bool active() const;
	[[nodiscard]] bool sizeActive() const;
	[[nodiscard]] bool matches(int64 size, crl::time duration) const;

	friend inline bool operator==(
		const MediaFilter &,
		const MediaFilter &) = default;
};

[[nodiscard]] bool IsGridType(Type type);
[[nodiscard]] bool IsDownloadType(Type type);

[[nodiscard]] std::optional<crl::time> ParseDurationText(
	const QString &text);
[[nodiscard]] QString FormatFilterDuration(crl::time duration);

[[nodiscard]] bool FilterBarShown();
void SetFilterBarShown(bool shown);
[[nodiscard]] rpl::producer<bool> FilterBarShownValue();

} // namespace Info::Media
