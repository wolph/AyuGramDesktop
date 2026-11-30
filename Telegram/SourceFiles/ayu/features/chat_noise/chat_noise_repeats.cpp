// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026

#include "ayu/features/chat_noise/chat_noise_repeats.h"

#include "ui/emoji_config.h"
#include "ui/text/text_entity.h"

#include <QtCore/QRegularExpression>

#include <xxhash.h>

namespace AyuFeatures::ChatNoise {
namespace {

constexpr auto kMinKeyLength = 20;

[[nodiscard]] bool IsStrippedEntity(EntityType type) {
	return (type == EntityType::Mention)
		|| (type == EntityType::MentionName)
		|| (type == EntityType::Url)
		|| (type == EntityType::CustomUrl)
		|| (type == EntityType::CustomEmoji);
}

[[nodiscard]] QString WithoutEntities(const TextWithEntities &text) {
	auto result = text.text;
	for (const auto &entity : text.entities) {
		if (!IsStrippedEntity(entity.type())) {
			continue;
		}
		const auto from = std::clamp(entity.offset(), 0, int(result.size()));
		const auto length = std::min(entity.length(), int(result.size()) - from);
		for (auto i = 0; i != length; ++i) {
			result[from + i] = QChar(' ');
		}
	}
	return result;
}

[[nodiscard]] QString WithoutEmoji(const QString &text) {
	auto result = QString();
	result.reserve(text.size());
	const auto end = text.constData() + text.size();
	for (auto i = text.constData(); i != end;) {
		auto length = 0;
		if (Ui::Emoji::Find(i, end, &length)) {
			result.append(QChar(' '));
			i += length;
		} else {
			result.append(*i);
			++i;
		}
	}
	return result;
}

} // namespace

std::optional<uint64> RepeatKey(const TextWithEntities &text) {
	static const auto words = QRegularExpression(
		u"@\\w+|(?:https?://|www\\.|t\\.me/)\\S+|\\d+"_q);
	auto stripped = WithoutEmoji(WithoutEntities(text));
	stripped.replace(words, u" "_q);
	auto letters = QString();
	letters.reserve(stripped.size());
	for (const auto ch : stripped.toLower()) {
		letters.append(ch.isLetter() ? ch : QChar(' '));
	}
	const auto normalised = letters.simplified();
	if (normalised.size() < kMinKeyLength) {
		return std::nullopt;
	}
	return XXH64(
		normalised.constData(),
		normalised.size() * sizeof(char16_t),
		0);
}

bool RepeatIndex::isRepeat(ThreadKey thread, uint64 key, FullMsgId unit) {
	const auto slot = Slot(thread, key);
	if (const auto owned = _slots.find(unit); owned != end(_slots)) {
		if (owned->second == slot) {
			return false;
		}
		_keepers.erase(owned->second);
		_slots.erase(owned);
	}
	const auto [i, inserted] = _keepers.try_emplace(slot, unit);
	if (inserted) {
		_slots.emplace(unit, slot);
		return false;
	}
	return (i->second != unit);
}

bool RepeatIndex::isKeeper(FullMsgId unit) const {
	return _slots.contains(unit);
}

void RepeatIndex::forget(FullMsgId unit) {
	const auto i = _slots.find(unit);
	if (i == end(_slots)) {
		return;
	}
	_keepers.erase(i->second);
	_slots.erase(i);
}

void RepeatIndex::forgetThread(ThreadKey thread) {
	for (auto i = _keepers.begin(); i != _keepers.end();) {
		if (i->first.first == thread) {
			_slots.erase(i->second);
			i = _keepers.erase(i);
		} else {
			++i;
		}
	}
}

} // namespace AyuFeatures::ChatNoise
