// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/ui/boxes/dead_chats_box.h"

#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/controls/userpic_button.h"
#include "ui/layers/generic_box.h"
#include "ui/layers/show.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/style_ayu_styles.h"
#include "styles/style_layers.h"

namespace AyuFeatures::DeadChats {
namespace {

using Peers = std::vector<not_null<PeerData*>>;
using Confirmed = Fn<void(Peers)>;
using HiddenLabel = Ui::SlideWrap<Ui::FlatLabel>;

struct Row {
	not_null<PeerData*> peer;
	not_null<Ui::Checkbox*> checkbox;
};

struct State {
	std::unique_ptr<Scan> scan;
	std::vector<Row> rows;
	rpl::variable<int> ticked = 0;
	bool finished = false;
};

struct Labels {
	not_null<HiddenLabel*> checking;
	not_null<HiddenLabel*> empty;
	not_null<HiddenLabel*> notChecked;
};

[[nodiscard]] QString CheckingText(const ScanState &state) {
	return tr::ayu_DeadChatsChecking(
		tr::now,
		lt_done,
		QString::number(state.checked),
		lt_total,
		QString::number(state.total));
}

[[nodiscard]] QString NotCheckedText(const ScanState &state) {
	return tr::ayu_DeadChatsNotChecked(
		tr::now,
		lt_count,
		state.notChecked);
}

[[nodiscard]] Peers TickedPeers(const std::vector<Row> &rows) {
	auto result = Peers();
	for (const auto &row : rows) {
		if (row.checkbox->checked()) {
			result.push_back(row.peer);
		}
	}
	return result;
}

[[nodiscard]] not_null<HiddenLabel*> AddHiddenLabel(
		not_null<Ui::GenericBox*> box,
		rpl::producer<QString> text,
		const QString &objectName) {
	const auto result = box->addRow(
		object_ptr<HiddenLabel>(
			box,
			object_ptr<Ui::FlatLabel>(
				box,
				std::move(text),
				st::ayuDeadChatsLabel),
			st::ayuDeadChatsLabelMargin),
		style::margins());
	result->entity()->setObjectName(objectName);
	result->hide(anim::type::instant);
	return result;
}

[[nodiscard]] Labels AddLabels(
		not_null<Ui::GenericBox*> box,
		not_null<Scan*> scan) {
	return {
		.checking = AddHiddenLabel(
			box,
			scan->stateValue() | rpl::map(CheckingText),
			u"ayuDeadChatsChecking"_q),
		.empty = AddHiddenLabel(
			box,
			tr::ayu_DeadChatsEmpty(),
			u"ayuDeadChatsEmpty"_q),
		.notChecked = AddHiddenLabel(
			box,
			scan->stateValue() | rpl::map(NotCheckedText),
			u"ayuDeadChatsNotChecked"_q),
	};
}

void LayoutPeerRow(
		not_null<Ui::RpWidget*> row,
		not_null<Ui::Checkbox*> checkbox,
		not_null<Ui::UserpicButton*> userpic,
		not_null<Ui::FlatLabel*> name,
		not_null<Ui::FlatLabel*> status) {
	const auto width = row->width();
	const auto height = row->height();
	checkbox->setGeometry(0, 0, width, height);
	userpic->moveToLeft(
		st::ayuDeadChatsUserpicLeft,
		(height - userpic->height()) / 2,
		width);
	const auto textWidth = std::max(
		width - st::ayuDeadChatsTextLeft - st::ayuDeadChatsTextRight,
		0);
	name->resizeToWidth(textWidth);
	name->moveToLeft(
		st::ayuDeadChatsTextLeft,
		st::ayuDeadChatsNameTop,
		width);
	status->resizeToWidth(textWidth);
	status->moveToLeft(
		st::ayuDeadChatsTextLeft,
		st::ayuDeadChatsStatusTop,
		width);
}

[[nodiscard]] not_null<Ui::Checkbox*> AddPeerRow(
		not_null<Ui::VerticalLayout*> list,
		const Entry &entry) {
	const auto row = list->add(object_ptr<Ui::FixedHeightWidget>(
		list,
		st::ayuDeadChatsRowHeight));
	row->setObjectName(
		u"ayuDeadChatsPeer"_q + QString::number(entry.peer->id.value));
	const auto checkbox = Ui::CreateChild<Ui::Checkbox>(
		row,
		QString(),
		true,
		st::ayuDeadChatsCheckbox);
	checkbox->setObjectName(u"ayuDeadChatsRowCheck"_q);
	checkbox->setCheckAlignment(style::al_left);
	const auto userpic = Ui::CreateChild<Ui::UserpicButton>(
		row,
		entry.peer,
		st::ayuDeadChatsUserpic);
	const auto name = Ui::CreateChild<Ui::FlatLabel>(
		row,
		entry.peer->name(),
		st::ayuDeadChatsRowName);
	const auto status = Ui::CreateChild<Ui::FlatLabel>(
		row,
		entry.text,
		st::ayuDeadChatsRowStatus);
	status->setObjectName(u"ayuDeadChatsRowStatus"_q);
	userpic->setAttribute(Qt::WA_TransparentForMouseEvents);
	name->setAttribute(Qt::WA_TransparentForMouseEvents);
	status->setAttribute(Qt::WA_TransparentForMouseEvents);
	row->widthValue() | rpl::on_next([=](int) {
		LayoutPeerRow(row, checkbox, userpic, name, status);
	}, row->lifetime());
	row->showChildren();
	return checkbox;
}

void FillRows(
		not_null<State*> state,
		not_null<Ui::VerticalLayout*> list,
		const std::vector<Entry> &entries) {
	for (const auto &entry : entries) {
		const auto checkbox = AddPeerRow(list, entry);
		state->rows.push_back({ .peer = entry.peer, .checkbox = checkbox });
		checkbox->checkedChanges() | rpl::on_next([=](bool) {
			state->ticked = int(TickedPeers(state->rows).size());
		}, checkbox->lifetime());
	}
	state->ticked = int(state->rows.size());
}

void AddCancelButton(not_null<Ui::GenericBox*> box) {
	const auto button = box->addButton(tr::lng_cancel(), [=] {
		box->closeBox();
	});
	button->setObjectName(u"ayuDeadChatsCancel"_q);
}

void AddCloseButton(not_null<Ui::GenericBox*> box) {
	const auto button = box->addButton(tr::lng_close(), [=] {
		box->closeBox();
	});
	button->setObjectName(u"ayuDeadChatsClose"_q);
}

void AddLeaveButtons(
		not_null<Ui::GenericBox*> box,
		not_null<State*> state,
		Confirmed confirmed) {
	const auto leave = box->addButton(
		tr::ayu_DeadChatsLeave(
			lt_count,
			state->ticked.value() | tr::to_count()),
		[=] {
			auto peers = TickedPeers(state->rows);
			if (peers.empty()) {
				return;
			}
			confirmed(std::move(peers));
			box->closeBox();
		},
		st::attentionBoxButton);
	leave->setObjectName(u"ayuDeadChatsLeave"_q);
	state->ticked.value() | rpl::on_next([=](int count) {
		leave->setDisabled(count == 0);
	}, leave->lifetime());
	AddCancelButton(box);
}

void ApplyState(
		not_null<Ui::GenericBox*> box,
		not_null<State*> state,
		const Labels &labels,
		not_null<Ui::VerticalLayout*> list,
		const ScanState &scan,
		const Confirmed &confirmed) {
	labels.checking->toggle(!scan.done, anim::type::instant);
	labels.notChecked->toggle(
		scan.done && scan.notChecked > 0,
		anim::type::instant);
	if (!scan.done || state->finished) {
		return;
	}
	state->finished = true;
	labels.empty->toggle(scan.dead.empty(), anim::type::instant);
	box->clearButtons();
	if (scan.dead.empty()) {
		AddCloseButton(box);
		return;
	}
	FillRows(state, list, scan.dead);
	AddLeaveButtons(box, state, confirmed);
}

void StartLeaving(
		not_null<Main::Session*> session,
		std::shared_ptr<Ui::Show> show,
		Peers peers) {
	const auto queue = LookupLeaveQueue(session);
	if (queue->running()) {
		show->showToast(tr::ayu_DeadChatsBusy(tr::now));
		return;
	}
	queue->finished() | rpl::take(1) | rpl::on_next([=](LeaveResult result) {
		if (show->valid()) {
			show->showToast(ResultToastText(result));
		}
	}, session->lifetime());
	queue->start(std::move(peers));
}

[[nodiscard]] Confirmed LeaveConfirmed(
		not_null<Main::Session*> session,
		std::shared_ptr<Ui::Show> show) {
	return [=](Peers peers) {
		StartLeaving(session, show, std::move(peers));
	};
}

} // namespace

void DeadChatsBox(not_null<Ui::GenericBox*> box, BoxArgs &&args) {
	box->setTitle(tr::ayu_DeadChatsTitle());
	box->setObjectName(u"ayuDeadChatsBox"_q);
	box->setWidth(st::boxWideWidth);
	box->setMaxHeight(st::boxMaxListHeight);

	const auto confirmed = args.confirmed
		? std::move(args.confirmed)
		: LeaveConfirmed(args.session, args.show);
	const auto state = box->lifetime().make_state<State>();
	state->scan = std::make_unique<Scan>(
		args.session,
		std::move(args.fetch),
		std::move(args.list));
	const auto labels = AddLabels(box, state->scan.get());
	const auto list = box->addRow(
		object_ptr<Ui::VerticalLayout>(box),
		style::margins());
	AddCancelButton(box);

	state->scan->stateValue(
	) | rpl::on_next([=](const ScanState &scan) {
		ApplyState(box, state, labels, list, scan, confirmed);
	}, box->lifetime());
	state->scan->start();
}

QString ResultToastText(LeaveResult result) {
	return (result.failed == 0)
		? tr::ayu_DeadChatsLeft(tr::now, lt_count, result.left)
		: tr::ayu_DeadChatsLeftFailed(
			tr::now,
			lt_left,
			QString::number(result.left),
			lt_failed,
			QString::number(result.failed));
}

} // namespace AyuFeatures::DeadChats
