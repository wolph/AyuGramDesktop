// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"

#include <QtCore/QString>

#include <vector>

class HistoryItem;

namespace AyuFeatures::LinkHealth {

enum class Kind : uchar {
	Invite = 0,
	Name = 1,
	Other = 2,
	Share = 3,
};

struct Link {
	Kind kind = Kind::Other;
	QString identity;
	QString clickIdentity;
	int offset = -1;
	int length = 0;

	friend inline bool operator==(const Link &, const Link &) = default;
};

[[nodiscard]] Link ParseUrl(const QString &url);
[[nodiscard]] QString ClickIdentity(const QString &url);
[[nodiscard]] uint64 ClickHash(const QString &clickIdentity);
[[nodiscard]] std::vector<Link> ExtractLinks(not_null<HistoryItem*> item);

} // namespace AyuFeatures::LinkHealth
