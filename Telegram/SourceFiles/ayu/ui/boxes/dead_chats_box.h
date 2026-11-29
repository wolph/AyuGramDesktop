// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/dead_chats/dead_chats_leave.h"
#include "ayu/features/dead_chats/dead_chats_scan.h"

namespace Ui {
class GenericBox;
class Show;
} // namespace Ui

namespace Main {
class Session;
} // namespace Main

namespace AyuFeatures::DeadChats {

struct BoxArgs {
	not_null<Main::Session*> session;
	std::shared_ptr<Ui::Show> show;
	Fetch fetch;
	ListSource list;
	Fn<void(std::vector<not_null<PeerData*>>)> confirmed;
};

void DeadChatsBox(not_null<Ui::GenericBox*> box, BoxArgs &&args);

[[nodiscard]] QString ResultToastText(LeaveResult result);

} // namespace AyuFeatures::DeadChats
