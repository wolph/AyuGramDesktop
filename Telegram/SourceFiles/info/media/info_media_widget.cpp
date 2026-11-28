/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/media/info_media_widget.h"

#include <rpl/flatten_latest.h>
#include "history/history.h"
#include "info/media/info_media_inner_widget.h"
#include "info/media/info_media_buttons.h"
#include "info/media/info_media_filter.h"
#include "info/media/info_media_downloads_box.h"
#include "info/info_controller.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/scroll_area.h"
#include "ui/search_field_controller.h"
#include "ui/delayed_activation.h"
#include "ui/ui_utility.h"
#include "data/data_peer.h"
#include "data/data_user.h"
#include "data/data_channel.h"
#include "data/data_forum_topic.h"
#include "data/data_saved_sublist.h"
#include "lang/lang_keys.h"
#include "window/window_session_controller.h"
#include "window/window_separate_id.h"
#include "styles/style_menu_icons.h"

namespace Info::Media {

std::optional<int> TypeToTabIndex(Type type) {
	switch (type) {
	case Type::Photo: return 0;
	case Type::Video: return 1;
	case Type::File: return 2;
	}
	return std::nullopt;
}

Type TabIndexToType(int index) {
	switch (index) {
	case 0: return Type::Photo;
	case 1: return Type::Video;
	case 2: return Type::File;
	}
	Unexpected("Index in Info::Media::TabIndexToType()");
}

tr::phrase<> SharedMediaTitle(Type type) {
	switch (type) {
	case Type::PhotoVideo:
		return tr::lng_media_type_media;
	case Type::Photo:
		return tr::lng_media_type_photos;
	case Type::GIF:
		return tr::lng_media_type_gifs;
	case Type::Video:
		return tr::lng_media_type_videos;
	case Type::MusicFile:
		return tr::lng_media_type_songs;
	case Type::File:
		return tr::lng_media_type_files;
	case Type::RoundVoiceFile:
		return tr::lng_media_type_audios;
	case Type::Link:
		return tr::lng_media_type_links;
	case Type::RoundFile:
		return tr::lng_media_type_rounds;
	case Type::Poll:
		return tr::lng_media_type_polls;
	}
	Unexpected("Bad media type in Info::TitleValue()");
}

Memento::Memento(not_null<Controller*> controller)
: Memento(
	(controller->peer()
		? controller->peer()
		: controller->storiesPeer()
		? controller->storiesPeer()
		: controller->musicPeer()
		? controller->musicPeer()
		: controller->parentController()->session().user()),
	controller->topic(),
	controller->sublist(),
	controller->migratedPeerId(),
	(controller->section().type() == Section::Type::Downloads
		? Type::File
		: controller->section().type() == Section::Type::Stories
		? Type::PhotoVideo
		: controller->section().type() == Section::Type::SavedMusic
		? Type::MusicFile
		: controller->section().mediaType())) {
}

Memento::Memento(not_null<PeerData*> peer, PeerId migratedPeerId, Type type)
: Memento(peer, nullptr, nullptr, migratedPeerId, type) {
}

Memento::Memento(not_null<Data::ForumTopic*> topic, Type type)
: Memento(topic->peer(), topic, nullptr, PeerId(), type) {
}

Memento::Memento(not_null<Data::SavedSublist*> sublist, Type type)
: Memento(sublist->owningHistory()->peer, nullptr, sublist, PeerId(), type) {
}

Memento::Memento(
	not_null<PeerData*> peer,
	Data::ForumTopic *topic,
	Data::SavedSublist *sublist,
	PeerId migratedPeerId,
	Type type)
: ContentMemento(peer, topic, sublist, migratedPeerId)
, _type(type) {
	_searchState.query.type = type;
	_searchState.query.peerId = peer->id;
	_searchState.query.topicRootId = topic ? topic->rootId() : MsgId();
	_searchState.query.monoforumPeerId = sublist
		? sublist->sublistPeer()->id
		: PeerId();
	_searchState.query.migratedPeerId = migratedPeerId;
	if (migratedPeerId) {
		_searchState.migratedList = Storage::SparseIdsList();
	}
}

Section Memento::section() const {
	return Section(_type);
}

object_ptr<ContentWidget> Memento::createWidget(
		QWidget *parent,
		not_null<Controller*> controller,
		const QRect &geometry) {
	auto result = object_ptr<Widget>(
		parent,
		controller);
	result->setInternalState(geometry, this);
	return result;
}

Widget::Widget(QWidget *parent, not_null<Controller*> controller)
: ContentWidget(parent, controller) {
	_inner = setInnerWidget(object_ptr<InnerWidget>(
		this,
		controller));
	_inner->setScrollHeightValue(scrollHeightValue());
	_inner->scrollToRequests(
	) | rpl::on_next([this](Ui::ScrollToRequest request) {
		scrollTo(request);
	}, _inner->lifetime());

	scroll()->setCustomWheelProcess([this](not_null<QWheelEvent*> e) {
		return (e->modifiers() & Qt::ControlModifier)
			&& _inner->processZoomWheel(e);
	});
}

rpl::producer<SelectedItems> Widget::selectedListValue() const {
	return _inner->selectedListValue();
}

void Widget::selectionAction(SelectionAction action) {
	_inner->selectionAction(action);
}

void Widget::fillTopBarMenu(const Ui::Menu::MenuCallback &addAction) {
	const auto type = controller()->section().mediaType();
	const auto grid = (type == Type::Photo)
		|| (type == Type::Video)
		|| (type == Type::PhotoVideo);
	if (grid) {
		if (_inner->canZoomIn()) {
			addAction(tr::lng_media_zoom_in(tr::now), [=] {
				_inner->zoomIn();
			}, &st::menuIconZoomIn);
		}
		if (_inner->canZoomOut()) {
			addAction(tr::lng_media_zoom_out(tr::now), [=] {
				_inner->zoomOut();
			}, &st::menuIconZoomOut);
		}
		if (!_inner->filter().active()) {
			addAction(tr::lng_calendar(tr::now), [=] {
				controller()->parentController()->showCalendar({
					.chat = Dialogs::Key(
						controller()->session().data().history(
							controller()->key().peer())),
					.date = QDate::currentDate(),
					.mediaPhoto = (type != Type::Video),
					.mediaVideo = (type != Type::Photo),
					.customJump = [=](FullMsgId id, Fn<void()> close) {
						_inner->jumpToMessage(id.msg);
						close();
					},
				});
			}, &st::menuIconSchedule);
		}
	}
	if (_inner->canDownloadAll()) {
		const auto addDownload = [&](
				const QString &text,
				std::optional<Type> only) {
			addAction(text, [=] {
				crl::on_main(this, [=] { _inner->requestDownloadAll(only); });
			}, &st::menuIconDownload);
		};
		addDownload(tr::ayu_MediaFilterDownloadAll(tr::now), std::nullopt);
		addDownload(
			tr::ayu_MediaFilterDownloadAllPhotos(tr::now),
			Type::Photo);
		addDownload(
			tr::ayu_MediaFilterDownloadAllVideos(tr::now),
			Type::Video);
	} else if (_inner->downloadRunning()) {
		const auto window = controller()->parentController();
		addAction(tr::ayu_MediaFilterDownloadsTitle(tr::now), [=] {
			window->show(Box(BulkDownloadsBox, window));
		}, &st::menuIconDownload);
	}
	const auto shown = FilterBarShown();
	addAction(
		(shown
			? tr::ayu_MediaFilterBarHide
			: tr::ayu_MediaFilterBarShow)(tr::now),
		[=] { SetFilterBarShown(!shown); },
		&st::menuIconSettings);

	const auto window = controller()->parentController();
	const auto separated = (window->windowId().type
		== Window::SeparateType::SharedMedia);
	const auto key = controller()->key();
	if (!separated && !key.sublist()) {
		const auto topic = key.topic();
		const auto id = SeparateId(
			key.peer(),
			topic ? topic->rootId() : MsgId(),
			type);
		if (id) {
			addAction(tr::lng_context_new_window(tr::now), [=] {
				Ui::PreventDelayedActivation();
				window->showInNewWindow(id);
			}, &st::menuIconNewWindow);
		}
	}
}

bool Widget::processZoomKey(not_null<QKeyEvent*> e) {
	if (!(e->modifiers() & Qt::ControlModifier)) {
		return false;
	}
	const auto key = e->key();
	if (key == Qt::Key_Plus || key == Qt::Key_Equal) {
		_inner->zoomIn();
		return true;
	} else if (key == Qt::Key_Minus || key == Qt::Key_Underscore) {
		_inner->zoomOut();
		return true;
	}
	return false;
}

rpl::producer<QString> Widget::title() {
	if (controller()->key().peer()->sharedMediaInfo() && isStackBottom()) {
		return tr::lng_profile_shared_media();
	}
	return _inner->typeValue(
	) | rpl::map([](Type type) {
		return SharedMediaTitle(type)();
	}) | rpl::flatten_latest();
}

void Widget::setIsStackBottom(bool isStackBottom) {
	ContentWidget::setIsStackBottom(isStackBottom);
	_inner->setIsStackBottom(isStackBottom);
}

bool Widget::showInternal(not_null<ContentMemento*> memento) {
	if (!controller()->validateMementoPeer(memento)) {
		return false;
	}
	if (const auto mediaMemento = dynamic_cast<Memento*>(memento.get())) {
		if (_inner->showInternal(mediaMemento)) {
			return true;
		}
	}
	return false;
}

void Widget::setInternalState(
		const QRect &geometry,
		not_null<Memento*> memento) {
	setGeometry(geometry);
	Ui::SendPendingMoveResizeEvents(this);
	restoreState(memento);
}

std::shared_ptr<ContentMemento> Widget::doCreateMemento() {
	auto result = std::make_shared<Memento>(controller());
	saveState(result.get());
	return result;
}

void Widget::saveState(not_null<Memento*> memento) {
	_inner->saveState(memento);
}

void Widget::restoreState(not_null<Memento*> memento) {
	_inner->restoreState(memento);
}

} // namespace Info::Media
