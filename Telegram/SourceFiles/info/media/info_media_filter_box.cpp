/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_filter_box.h"

#include "ayu/ui/components/range_slider.h"
#include "lang/lang_keys.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/qt_object_factory.h"

#include "styles/style_ayu_styles.h"
#include "styles/style_widgets.h"

namespace Info::Media {
namespace {

constexpr auto kMegabyte = int64(1024 * 1024);
constexpr auto kMillisecondsInSecond = crl::time(1000);

constexpr auto kSizeStops = std::array{
	0, 1, 5, 10, 25, 50, 100, 250, 500, 1000, 2000, 4000,
};
constexpr auto kDurationStops = std::array{
	0, 5, 15, 30, 60, 120, 300, 600, 1800, 3600, 10800,
};

[[nodiscard]] std::optional<int64> SizeAt(int position) {
	return (position <= 0 || position >= int(kSizeStops.size()))
		? std::optional<int64>()
		: std::make_optional(int64(kSizeStops[position]) * kMegabyte);
}

[[nodiscard]] std::optional<crl::time> DurationAt(int position) {
	return (position <= 0 || position >= int(kDurationStops.size()))
		? std::optional<crl::time>()
		: std::make_optional(
			crl::time(kDurationStops[position]) * kMillisecondsInSecond);
}

template <typename Stops>
[[nodiscard]] int LowPosition(
		const Stops &stops,
		std::optional<int64> value,
		int64 unit) {
	if (!value) {
		return 0;
	}
	auto result = 0;
	for (auto i = 0; i != int(stops.size()); ++i) {
		if (int64(stops[i]) * unit <= *value) {
			result = i;
		}
	}
	return result;
}

template <typename Stops>
[[nodiscard]] int HighPosition(
		const Stops &stops,
		std::optional<int64> value,
		int64 unit) {
	const auto unlimited = int(stops.size());
	if (!value) {
		return unlimited;
	}
	for (auto i = 0; i != unlimited; ++i) {
		if (int64(stops[i]) * unit >= *value) {
			return i;
		}
	}
	return unlimited;
}

[[nodiscard]] std::pair<int, int> SizeRange(const MediaFilter &filter) {
	return {
		LowPosition(kSizeStops, filter.minSize, kMegabyte),
		HighPosition(kSizeStops, filter.maxSize, kMegabyte),
	};
}

[[nodiscard]] std::pair<int, int> DurationRange(const MediaFilter &filter) {
	return {
		LowPosition(
			kDurationStops,
			filter.minDuration,
			kMillisecondsInSecond),
		HighPosition(
			kDurationStops,
			filter.maxDuration,
			kMillisecondsInSecond),
	};
}

[[nodiscard]] rpl::producer<QString> BoundsText(
		std::optional<QString> from,
		std::optional<QString> till,
		rpl::producer<QString> any) {
	if (!from && !till) {
		return std::move(any);
	} else if (!till) {
		return tr::ayu_MediaFilterChipMin(lt_value, rpl::single(*from));
	} else if (!from) {
		return tr::ayu_MediaFilterChipMax(lt_value, rpl::single(*till));
	}
	return tr::ayu_MediaFilterRange(
		lt_from,
		rpl::single(*from),
		lt_till,
		rpl::single(*till));
}

[[nodiscard]] std::optional<QString> SizeBoundText(int position) {
	const auto value = SizeAt(position);
	return value
		? std::make_optional(Ui::FormatSizeText(*value))
		: std::optional<QString>();
}

[[nodiscard]] std::optional<QString> DurationBoundText(int position) {
	const auto value = DurationAt(position);
	return value
		? std::make_optional(FormatFilterDuration(*value))
		: std::optional<QString>();
}

[[nodiscard]] rpl::producer<QString> SizeRangeText(int low, int high) {
	return BoundsText(
		SizeBoundText(low),
		SizeBoundText(high),
		tr::ayu_MediaFilterAnySize());
}

[[nodiscard]] rpl::producer<QString> DurationRangeText(int low, int high) {
	return BoundsText(
		DurationBoundText(low),
		DurationBoundText(high),
		tr::ayu_MediaFilterAnyDuration());
}

[[nodiscard]] not_null<Ui::RangeSlider*> AddRangeRow(
		not_null<Ui::GenericBox*> box,
		rpl::producer<QString> title,
		int stops,
		std::pair<int, int> initial,
		Fn<rpl::producer<QString>(int, int)> text,
		const QString &objectName) {
	const auto wrap = box->addRow(object_ptr<Ui::VerticalLayout>(box));
	const auto row = wrap->add(
		object_ptr<Ui::FixedHeightWidget>(
			wrap,
			st::ayuMediaFilterRangeTitle.style.font->height));
	const auto titleLabel = Ui::CreateChild<Ui::FlatLabel>(
		row,
		QString(),
		st::ayuMediaFilterRangeTitle);
	const auto valueLabel = Ui::CreateChild<Ui::FlatLabel>(
		row,
		QString(),
		st::ayuMediaFilterRangeValue);
	const auto slider = wrap->add(
		object_ptr<Ui::RangeSlider>(
			wrap,
			st::ayuMediaFilterRangeSlider,
			stops),
		st::ayuMediaFilterRangeMargin);
	slider->setObjectName(objectName);
	slider->setRange(initial.first, initial.second);

	const auto layout = [=] {
		const auto width = row->width();
		titleLabel->resizeToNaturalWidth(width);
		titleLabel->moveToLeft(0, 0, width);
		valueLabel->resizeToNaturalWidth(width);
		valueLabel->moveToRight(0, 0, width);
	};
	std::move(title) | rpl::on_next([=](const QString &value) {
		titleLabel->setText(value);
		layout();
	}, titleLabel->lifetime());
	rpl::single(
		slider->range()
	) | rpl::then(
		slider->rangeChanges()
	) | rpl::map([=](std::pair<int, int> value) {
		return text(value.first, value.second);
	}) | rpl::flatten_latest(
	) | rpl::on_next([=](const QString &value) {
		valueLabel->setText(value);
		layout();
	}, valueLabel->lifetime());
	row->widthValue(
	) | rpl::on_next([=](int) {
		layout();
	}, row->lifetime());

	return slider;
}

void AddSortOption(
		not_null<Ui::GenericBox*> box,
		const std::shared_ptr<Ui::RadiobuttonGroup> &group,
		FilterSort value,
		const QString &text,
		const QString &objectName) {
	const auto result = box->addRow(object_ptr<Ui::Radiobutton>(
		box,
		group,
		int(value),
		text));
	result->setObjectName(objectName);
}

} // namespace

void FilterBox(
		not_null<Ui::GenericBox*> box,
		MediaFilter current,
		Fn<void(MediaFilter)> done) {
	box->setTitle(tr::ayu_MediaFilterTitle());
	box->setObjectName(u"ayuMediaFilterBox"_q);

	const auto size = AddRangeRow(
		box,
		tr::ayu_MediaFilterSizeTitle(),
		int(kSizeStops.size()) + 1,
		SizeRange(current),
		SizeRangeText,
		u"ayuMediaFilterSizeRange"_q);
	const auto duration = AddRangeRow(
		box,
		tr::ayu_MediaFilterDurationTitle(),
		int(kDurationStops.size()) + 1,
		DurationRange(current),
		DurationRangeText,
		u"ayuMediaFilterDurationRange"_q);

	const auto group = std::make_shared<Ui::RadiobuttonGroup>(
		int(current.sort));
	AddSortOption(
		box,
		group,
		FilterSort::Date,
		tr::ayu_MediaFilterSortDate(tr::now),
		u"ayuMediaFilterSortDate"_q);
	AddSortOption(
		box,
		group,
		FilterSort::Size,
		tr::ayu_MediaFilterSortSize(tr::now),
		u"ayuMediaFilterSortSize"_q);
	AddSortOption(
		box,
		group,
		FilterSort::Duration,
		tr::ayu_MediaFilterSortDuration(tr::now),
		u"ayuMediaFilterSortDuration"_q);

	const auto save = [=] {
		const auto sizeRange = size->range();
		const auto durationRange = duration->range();
		auto result = MediaFilter();
		result.minSize = SizeAt(sizeRange.first);
		result.maxSize = SizeAt(sizeRange.second);
		result.minDuration = DurationAt(durationRange.first);
		result.maxDuration = DurationAt(durationRange.second);
		result.sort = FilterSort(group->current());
		done(result);
		box->closeBox();
	};
	const auto saveButton = box->addButton(tr::lng_settings_save(), save);
	saveButton->setObjectName(u"ayuMediaFilterSave"_q);
	box->addButton(tr::lng_cancel(), [=] {
		box->closeBox();
	});
}

} // namespace Info::Media
