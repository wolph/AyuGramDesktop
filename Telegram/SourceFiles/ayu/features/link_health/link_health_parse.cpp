// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/link_health/link_health_parse.h"

#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/history_item_reply_markup.h"
#include "ui/text/text_entity.h"

#include <xxhash.h>

#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>
#include <QtCore/QUrlQuery>

namespace AyuFeatures::LinkHealth {
namespace {

constexpr auto kMaxUrlLength = 8192;

struct Split {
	QString scheme;
	QString host;
	QString path;
	QString query;
};

[[nodiscard]] bool IsTelegramHost(const QString &host) {
	return (host == u"t.me"_q)
		|| (host == u"telegram.me"_q)
		|| (host == u"telegram.dog"_q);
}

[[nodiscard]] Split SplitUrl(QString url) {
	url = url.trimmed();
	if (url.size() > kMaxUrlLength) {
		url.truncate(kMaxUrlLength);
	}
	auto result = Split();
	const auto schemeEnd = url.indexOf(u"://"_q);
	static const auto schemeExpression = QRegularExpression(
		u"^[a-zA-Z][a-zA-Z0-9+.-]*$"_q);
	if (schemeEnd > 0
		&& schemeExpression.match(url.left(schemeEnd)).hasMatch()) {
		result.scheme = url.left(schemeEnd).toLower();
		url = url.mid(schemeEnd + 3);
	}
	const auto queryAt = url.indexOf('?');
	if (queryAt >= 0) {
		result.query = url.mid(queryAt);
		url.truncate(queryAt);
	}
	const auto pathAt = url.indexOf('/');
	if (pathAt >= 0) {
		result.path = url.mid(pathAt);
		url.truncate(pathAt);
	}
	result.host = url.toLower();
	if (result.host.startsWith(u"www."_q)) {
		result.host = result.host.mid(4);
	}
	return result;
}

[[nodiscard]] bool IsInviteHash(const QString &hash) {
	static const auto expression = QRegularExpression(
		u"^[a-zA-Z0-9._-]+$"_q);
	return expression.match(hash).hasMatch();
}

[[nodiscard]] bool IsName(const QString &name) {
	static const auto expression = QRegularExpression(
		u"^[a-zA-Z][a-zA-Z0-9_]{3,31}$"_q);
	return expression.match(name).hasMatch();
}

[[nodiscard]] bool IsReserved(const QString &segment) {
	static const auto reserved = std::array{
		u"addlist"_q, u"c"_q, u"addstickers"_q, u"addemoji"_q, u"share"_q,
		u"proxy"_q, u"socks"_q, u"setlanguage"_q, u"bg"_q, u"addtheme"_q,
		u"addstyle"_q, u"invoice"_q, u"boost"_q, u"m"_q, u"nft"_q,
		u"giftcode"_q, u"contact"_q, u"confirmphone"_q, u"login"_q,
		u"$"_q, u"call"_q, u"auction"_q, u"newbot"_q, u"stars"_q,
		u"premium_offer"_q,
	};
	return std::find(reserved.begin(), reserved.end(), segment.toLower())
		!= reserved.end();
}

[[nodiscard]] Link Invite(const QString &hash) {
	return IsInviteHash(hash)
		? Link{ .kind = Kind::Invite, .identity = hash }
		: Link();
}

[[nodiscard]] Link Name(const QString &name) {
	return IsName(name)
		? Link{ .kind = Kind::Name, .identity = name.toLower() }
		: Link();
}

[[nodiscard]] Link ParseScheme(const Split &split) {
	const auto query = QUrlQuery(split.query.mid(1));
	if (split.host == u"msg_url"_q) {
		return Link{ .kind = Kind::Share };
	} else if (split.host == u"join"_q) {
		return Invite(query.queryItemValue(u"invite"_q));
	} else if (split.host == u"resolve"_q) {
		return Name(query.queryItemValue(u"domain"_q));
	}
	return Link();
}

[[nodiscard]] Link ParsePath(const QString &path) {
	auto segments = path.split('/', Qt::SkipEmptyParts);
	if (segments.isEmpty()) {
		return Link();
	}
	const auto first = segments.front();
	if (first.startsWith('+')) {
		const auto hash = first.mid(1);
		const auto phone = QRegularExpression(u"^[0-9]+$"_q);
		return phone.match(hash).hasMatch() ? Link() : Invite(hash);
	} else if (first.startsWith(u"%20"_q)) {
		return Invite(first.mid(3));
	} else if (first.toLower() == u"joinchat"_q) {
		return (segments.size() > 1) ? Invite(segments[1]) : Link();
	} else if (first.toLower() == u"share"_q) {
		return Link{ .kind = Kind::Share };
	} else if (IsReserved(first)) {
		return Link();
	} else if (first.toLower() == u"s"_q) {
		return (segments.size() > 1) ? Name(segments[1]) : Link();
	}
	return Name(first);
}

[[nodiscard]] Link ParseHttp(const Split &split) {
	if (IsTelegramHost(split.host)) {
		return ParsePath(split.path);
	}
	const auto suffix = u".t.me"_q;
	if (split.host.endsWith(suffix)) {
		const auto name = split.host.left(split.host.size() - suffix.size());
		return (name == u"www"_q) ? Link() : Name(name);
	}
	return Link();
}

[[nodiscard]] QString Trimmed(QString path) {
	while (path.endsWith('/')) {
		path.chop(1);
	}
	return path;
}

} // namespace

Link ParseUrl(const QString &url) {
	const auto split = SplitUrl(url);
	auto result = Link();
	if (split.scheme == u"tg"_q) {
		result = ParseScheme(split);
	} else if (split.scheme.isEmpty()
		|| split.scheme == u"http"_q
		|| split.scheme == u"https"_q) {
		result = ParseHttp(split);
	}
	result.clickIdentity = ClickIdentity(url);
	return result;
}

QString ClickIdentity(const QString &url) {
	const auto split = SplitUrl(url);
	if (split.scheme.isEmpty()
		|| split.scheme == u"http"_q
		|| split.scheme == u"https"_q
		|| split.scheme == u"tg"_q) {
		const auto parsed = (split.scheme == u"tg"_q)
			? ParseScheme(split)
			: ParseHttp(split);
		if (parsed.kind == Kind::Invite) {
			return u"t.me/+"_q + parsed.identity;
		}
	}
	const auto prefix = (split.scheme == u"tg"_q)
		? (split.scheme + u"://"_q)
		: QString();
	const auto host = IsTelegramHost(split.host)
		? u"t.me"_q
		: split.host;
	return prefix + host + Trimmed(split.path) + split.query;
}

uint64 ClickHash(const QString &clickIdentity) {
	return XXH64(
		clickIdentity.data(),
		clickIdentity.size() * sizeof(ushort),
		0);
}

std::vector<Link> ExtractLinks(not_null<HistoryItem*> item) {
	auto result = std::vector<Link>();
	const auto &text = item->originalText();
	for (const auto &entity : text.entities) {
		auto url = QString();
		if (entity.type() == EntityType::Url) {
			url = text.text.mid(entity.offset(), entity.length());
		} else if (entity.type() == EntityType::CustomUrl) {
			url = entity.data();
		} else {
			continue;
		}
		auto link = ParseUrl(url);
		link.offset = entity.offset();
		link.length = entity.length();
		result.push_back(std::move(link));
	}
	if (const auto markup = item->inlineReplyMarkup()) {
		for (const auto &row : markup->data.rows) {
			for (const auto &button : row) {
				if (button.type != HistoryMessageMarkupButton::Type::Url) {
					continue;
				}
				result.push_back(ParseUrl(QString::fromUtf8(button.data)));
			}
		}
	}
	return result;
}

} // namespace AyuFeatures::LinkHealth
