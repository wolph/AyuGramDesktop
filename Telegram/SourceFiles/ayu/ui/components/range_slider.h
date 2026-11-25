// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ui/effects/animations.h"
#include "ui/rp_widget.h"

namespace style {
struct MediaSlider;
} // namespace style

namespace Ui {

class RangeSlider final : public RpWidget {
public:
	RangeSlider(QWidget *parent, const style::MediaSlider &st, int stops);

	void setRange(int low, int high);

	[[nodiscard]] std::pair<int, int> range() const;
	[[nodiscard]] rpl::producer<std::pair<int, int>> rangeChanges() const;
	[[nodiscard]] int stops() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void enterEventHook(QEnterEvent *e) override;
	void leaveEventHook(QEvent *e) override;

private:
	enum class Handle : uchar {
		Low,
		High,
	};

	[[nodiscard]] float64 valueAt(int x) const;
	[[nodiscard]] int stopAt(int x) const;
	[[nodiscard]] int coordAt(int stop) const;
	[[nodiscard]] Handle handleAt(int x) const;
	void moveHandle(Handle handle, int stop);
	void setOver(bool over);

	const style::MediaSlider &_st;
	const int _stops = 0;

	rpl::event_stream<std::pair<int, int>> _changes;
	Animations::Simple _overAnimation;

	int _low = 0;
	int _high = 0;
	Handle _active = Handle::Low;
	bool _dragging = false;
	bool _over = false;

};

} // namespace Ui
