/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_filter.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "ui/text/format_values.h"

namespace Info::Media {
namespace {

constexpr auto kMaxDurationParts = 3;
constexpr auto kSecondsInMinute = 60;
constexpr auto kMillisecondsInSecond = 1000;

[[nodiscard]] rpl::event_stream<bool> &FilterBarShownChanges() {
	static auto result = rpl::event_stream<bool>();
	return result;
}

} // namespace

bool MediaFilter::active() const {
	return minSize.has_value()
		|| maxSize.has_value()
		|| minDuration.has_value()
		|| maxDuration.has_value()
		|| (sort != FilterSort::Date);
}

bool MediaFilter::sizeActive() const {
	return minSize.has_value()
		|| maxSize.has_value()
		|| (sort == FilterSort::Size);
}

bool MediaFilter::matches(int64 size, crl::time duration) const {
	if (minSize && size < *minSize) {
		return false;
	} else if (maxSize && size > *maxSize) {
		return false;
	} else if (minDuration && duration < *minDuration) {
		return false;
	} else if (maxDuration && duration > *maxDuration) {
		return false;
	}
	return true;
}

bool IsGridType(Type type) {
	return (type == Type::PhotoVideo)
		|| (type == Type::Photo)
		|| (type == Type::Video)
		|| (type == Type::GIF);
}

bool IsDownloadType(Type type) {
	return (type == Type::PhotoVideo)
		|| (type == Type::Photo)
		|| (type == Type::Video);
}

std::optional<crl::time> ParseDurationText(const QString &text) {
	const auto parts = text.trimmed().split(':');
	if (parts.isEmpty() || parts.size() > kMaxDurationParts) {
		return std::nullopt;
	}
	auto seconds = int64(0);
	for (auto i = 0; i != parts.size(); ++i) {
		auto ok = false;
		const auto value = parts[i].trimmed().toLongLong(&ok);
		if (!ok || value < 0 || (i > 0 && value >= kSecondsInMinute)) {
			return std::nullopt;
		}
		seconds = seconds * kSecondsInMinute + value;
	}
	return crl::time(seconds * kMillisecondsInSecond);
}

QString FormatFilterDuration(crl::time duration) {
	return Ui::FormatDurationText(duration / kMillisecondsInSecond);
}

bool FilterBarShown() {
	return Core::App().settings().readPref<bool>(kFilterBarPref, true);
}

void SetFilterBarShown(bool shown) {
	if (FilterBarShown() == shown) {
		return;
	}
	Core::App().settings().writePref<bool>(kFilterBarPref, shown);
	Core::App().saveSettingsDelayed();
	FilterBarShownChanges().fire_copy(shown);
}

rpl::producer<bool> FilterBarShownValue() {
	return FilterBarShownChanges().events_starting_with(FilterBarShown());
}

} // namespace Info::Media
