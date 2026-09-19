/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_filter_box.h"

#include "lang/lang_keys.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/fields/number_input.h"
#include "styles/style_widgets.h"

namespace Info::Media {
namespace {

constexpr auto kMegabyte = int64(1024 * 1024);
constexpr auto kMaxSizeMegabytes = 1000000;

[[nodiscard]] QString SizeText(std::optional<int64> value) {
	return value ? QString::number(*value / kMegabyte) : QString();
}

[[nodiscard]] QString DurationText(std::optional<crl::time> value) {
	return value ? FormatFilterDuration(*value) : QString();
}

[[nodiscard]] std::optional<int64> ParseSizeField(
		not_null<Ui::NumberInput*> field) {
	const auto text = field->getLastText().trimmed();
	if (text.isEmpty()) {
		return std::nullopt;
	}
	return text.toLongLong() * kMegabyte;
}

[[nodiscard]] not_null<Ui::NumberInput*> AddSizeField(
		not_null<Ui::GenericBox*> box,
		rpl::producer<QString> placeholder,
		std::optional<int64> value,
		const QString &objectName) {
	const auto wrap = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box,
		st::defaultInputField.heightMin));
	auto owned = object_ptr<Ui::NumberInput>(
		wrap,
		st::defaultInputField,
		std::move(placeholder),
		SizeText(value),
		kMaxSizeMegabytes);
	const auto result = owned.data();
	result->setObjectName(objectName);
	wrap->widthValue(
	) | rpl::on_next([=](int width) {
		result->move(0, 0);
		result->resize(width, result->height());
		wrap->resize(width, result->height());
	}, wrap->lifetime());
	return result;
}

[[nodiscard]] not_null<Ui::InputField*> AddDurationField(
		not_null<Ui::GenericBox*> box,
		rpl::producer<QString> placeholder,
		std::optional<crl::time> value,
		const QString &objectName) {
	const auto result = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::defaultInputField,
		std::move(placeholder),
		DurationText(value)));
	result->setObjectName(objectName);
	return result;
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

	const auto minSize = AddSizeField(
		box,
		tr::ayu_MediaFilterSizeMin(),
		current.minSize,
		u"ayuMediaFilterSizeMin"_q);
	const auto maxSize = AddSizeField(
		box,
		tr::ayu_MediaFilterSizeMax(),
		current.maxSize,
		u"ayuMediaFilterSizeMax"_q);
	const auto minDuration = AddDurationField(
		box,
		tr::ayu_MediaFilterDurationMin(),
		current.minDuration,
		u"ayuMediaFilterDurationMin"_q);
	const auto maxDuration = AddDurationField(
		box,
		tr::ayu_MediaFilterDurationMax(),
		current.maxDuration,
		u"ayuMediaFilterDurationMax"_q);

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

	const auto parseDuration = [](
			not_null<Ui::InputField*> field,
			bool &ok) -> std::optional<crl::time> {
		const auto text = field->getLastText().trimmed();
		if (text.isEmpty()) {
			return std::nullopt;
		}
		const auto parsed = ParseDurationText(text);
		if (!parsed) {
			ok = false;
			field->showError();
		}
		return parsed;
	};
	const auto save = [=] {
		auto result = MediaFilter();
		result.minSize = ParseSizeField(minSize);
		result.maxSize = ParseSizeField(maxSize);
		auto ok = true;
		result.minDuration = parseDuration(minDuration, ok);
		result.maxDuration = parseDuration(maxDuration, ok);
		if (!ok) {
			return;
		} else if (result.minSize
			&& result.maxSize
			&& *result.maxSize < *result.minSize) {
			maxSize->showError();
			return;
		} else if (result.minDuration
			&& result.maxDuration
			&& *result.maxDuration < *result.minDuration) {
			maxDuration->showError();
			return;
		}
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
