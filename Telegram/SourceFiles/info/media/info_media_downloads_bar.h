/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/widgets/buttons.h"

namespace Main {
class Session;
} // namespace Main

namespace Info::Media {

class BulkDownloadsBar final : public Ui::RippleButton {
public:
	BulkDownloadsBar(QWidget *parent, not_null<Main::Session*> session);

	[[nodiscard]] rpl::producer<bool> shownValue() const;
	[[nodiscard]] QString text() const;

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	void refresh();

	const not_null<Main::Session*> _session;
	QString _text;
	float64 _progress = 0.;
	rpl::variable<bool> _shown = false;

};

} // namespace Info::Media
