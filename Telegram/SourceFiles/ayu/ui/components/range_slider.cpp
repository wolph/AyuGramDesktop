// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/components/range_slider.h"

#include "ui/painter.h"

#include "styles/style_ayu_styles.h"
#include "styles/style_widgets.h"

namespace Ui {
namespace {

constexpr auto kMinimalStops = 2;
constexpr auto kTickOpacity = 0.4;

} // namespace

RangeSlider::RangeSlider(
	QWidget *parent,
	const style::MediaSlider &st,
	int stops)
: RpWidget(parent)
, _st(st)
, _stops(std::max(stops, kMinimalStops))
, _high(_stops - 1) {
	setCursor(style::cur_pointer);
	setFocusPolicy(Qt::StrongFocus);
	resize(
		_st.seekSize.width(),
		_st.seekSize.height() + st::ayuMediaFilterRangeTick);
}

void RangeSlider::setRange(int low, int high) {
	const auto first = std::clamp(low, 0, _stops - 1);
	const auto second = std::clamp(high, 0, _stops - 1);
	const auto updatedLow = std::min(first, second);
	const auto updatedHigh = std::max(first, second);
	if (_low == updatedLow && _high == updatedHigh) {
		return;
	}
	_low = updatedLow;
	_high = updatedHigh;
	update();
	_changes.fire(std::pair(_low, _high));
}

std::pair<int, int> RangeSlider::range() const {
	return { _low, _high };
}

rpl::producer<std::pair<int, int>> RangeSlider::rangeChanges() const {
	return _changes.events();
}

int RangeSlider::stops() const {
	return _stops;
}

float64 RangeSlider::valueAt(int x) const {
	const auto half = _st.seekSize.width() / 2;
	const auto length = std::max(width() - _st.seekSize.width(), 1);
	return ((x - half) * (_stops - 1)) / float64(length);
}

int RangeSlider::stopAt(int x) const {
	return std::clamp(
		int(base::SafeRound(valueAt(x))),
		0,
		_stops - 1);
}

int RangeSlider::coordAt(int stop) const {
	const auto half = _st.seekSize.width() / 2;
	const auto length = std::max(width() - _st.seekSize.width(), 0);
	return half + int(base::SafeRound((length * stop) / float64(_stops - 1)));
}

RangeSlider::Handle RangeSlider::handleAt(int x) const {
	const auto value = valueAt(x);
	const auto toLow = std::abs(value - _low);
	const auto toHigh = std::abs(value - _high);
	if (toLow < toHigh) {
		return Handle::Low;
	} else if (toHigh < toLow) {
		return Handle::High;
	}
	return (value < _low) ? Handle::Low : Handle::High;
}

void RangeSlider::moveHandle(Handle handle, int stop) {
	_active = handle;
	if (handle == Handle::Low) {
		setRange(std::min(stop, _high), _high);
	} else {
		setRange(_low, std::max(stop, _low));
	}
}

void RangeSlider::setOver(bool over) {
	if (_over == over) {
		return;
	}
	_over = over;
	_overAnimation.start(
		[=] { update(); },
		_over ? 0. : 1.,
		_over ? 1. : 0.,
		_st.duration);
}

void RangeSlider::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	PainterHighQualityEnabler hq(p);

	p.setPen(Qt::NoPen);

	const auto over = _overAnimation.value(_over ? 1. : 0.);
	const auto activeFg = anim::brush(_st.activeFg, _st.activeFgOver, over);
	const auto inactiveFg = anim::brush(
		_st.inactiveFg,
		_st.inactiveFgOver,
		over);
	const auto radius = _st.width / 2.;
	const auto trackTop = (_st.seekSize.height() - _st.width) / 2;
	const auto lowCoord = coordAt(_low);
	const auto highCoord = coordAt(_high);

	p.setBrush(inactiveFg);
	p.drawRoundedRect(
		QRect(0, trackTop, width(), _st.width),
		radius,
		radius);
	if (highCoord > lowCoord) {
		p.setBrush(activeFg);
		p.drawRoundedRect(
			QRect(lowCoord, trackTop, highCoord - lowCoord, _st.width),
			radius,
			radius);
	}

	p.setOpacity(kTickOpacity);
	p.setBrush(_st.inactiveFg);
	for (auto stop = 0; stop != _stops; ++stop) {
		p.drawRoundedRect(
			QRect(
				coordAt(stop) - (_st.width / 2),
				_st.seekSize.height(),
				_st.width,
				st::ayuMediaFilterRangeTick),
			radius,
			radius);
	}
	p.setOpacity(1.);

	p.setBrush(activeFg);
	for (const auto coord : { lowCoord, highCoord }) {
		p.drawEllipse(QRect(
			coord - (_st.seekSize.width() / 2),
			0,
			_st.seekSize.width(),
			_st.seekSize.height()));
	}
}

void RangeSlider::mousePressEvent(QMouseEvent *e) {
	const auto x = e->pos().x();
	_dragging = true;
	moveHandle(handleAt(x), stopAt(x));
}

void RangeSlider::mouseMoveEvent(QMouseEvent *e) {
	if (_dragging) {
		moveHandle(_active, stopAt(e->pos().x()));
	}
}

void RangeSlider::mouseReleaseEvent(QMouseEvent *e) {
	if (_dragging) {
		_dragging = false;
		moveHandle(_active, stopAt(e->pos().x()));
	}
}

void RangeSlider::keyPressEvent(QKeyEvent *e) {
	const auto shift = (e->key() == Qt::Key_Left)
		? -1
		: (e->key() == Qt::Key_Right)
		? 1
		: 0;
	if (!shift) {
		e->ignore();
		return;
	}
	const auto current = (_active == Handle::Low) ? _low : _high;
	moveHandle(_active, std::clamp(current + shift, 0, _stops - 1));
}

void RangeSlider::enterEventHook(QEnterEvent *e) {
	setOver(true);
}

void RangeSlider::leaveEventHook(QEvent *e) {
	setOver(false);
}

} // namespace Ui
