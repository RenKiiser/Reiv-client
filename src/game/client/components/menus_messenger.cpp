#include "menus.h"

#include <base/io.h>
#include <base/secure.h>
#include <base/time.h>

#include <engine/client.h>
#include <engine/config.h>
#include <engine/external/json-parser/json.h>
#include <engine/http.h>
#include <engine/shared/jsonwriter.h>
#include <engine/storage.h>

#include <game/client/animstate.h>
#include <game/client/gameclient.h>
#include <game/client/reiv_bay.h>
#include <game/client/reiv_style.h>
#include <game/client/ui_animation.h>
#include <game/client/ui_visibility.h>
#include <game/localization.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <string_view>

namespace
{
	struct SEmojiEntry
	{
		const char *m_pEmoji;
		const char *m_pName;
		int m_Category; // 0: Smileys, 1: Gestures & Hearts, 2: People & Reactions, 3: Celebration & Symbols
		int m_Index;
	};

	constexpr SEmojiEntry aEmojiCatalog[] = {
#include "reiv_emoji_catalog.inc"
	};

	constexpr int EMOJI_PAGE_SIDE = 16;
	constexpr int EMOJI_PAGE_SIZE = EMOJI_PAGE_SIDE * EMOJI_PAGE_SIDE;
	constexpr int EMOJI_PAGE_COUNT = (std::size(aEmojiCatalog) + EMOJI_PAGE_SIZE - 1) / EMOJI_PAGE_SIZE;

	int EmojiIndex(std::string_view Emoji)
	{
		static const auto s_EmojiIndices = [] {
			std::unordered_map<std::string_view, int> Indices;
			Indices.reserve(std::size(aEmojiCatalog));
			for(const auto &Entry : aEmojiCatalog)
				Indices.emplace(Entry.m_pEmoji, Entry.m_Index);
			return Indices;
		}();
		const auto It = s_EmojiIndices.find(Emoji);
		return It != s_EmojiIndices.end() ? It->second : -1;
	}

	bool EmojiMatches(const SEmojiEntry &Entry, const char *pQuery)
	{
		if(!*pQuery || str_utf8_find_nocase(Entry.m_pName, pQuery) || str_find(Entry.m_pEmoji, pQuery))
			return true;
		static constexpr const char *aAliases[][2] = {
			{"\u0441\u043e\u0431\u0430\u043a", "dog puppy"},
			{"\u043a\u043e\u0448", "cat kitten"},
			{"\u043a\u043e\u0442", "cat kitten"},
			{"\u0441\u0435\u0440\u0434", "heart"},
			{"\u043b\u044e\u0431", "heart love kiss"},
			{"\u0441\u043c\u0435\u0445", "laugh joy"},
			{"\u0441\u043c\u0435", "laugh joy smile"},
			{"\u0443\u043b\u044b\u0431", "smile grin"},
			{"\u0440\u0430\u0434", "happy joy grin"},
			{"\u0433\u0440\u0443\u0441\u0442", "sad frown"},
			{"\u043f\u043b\u0430\u0447", "cry sob tears"},
			{"\u0441\u043b\u0435\u0437", "cry tears"},
			{"\u0437\u043b", "angry rage"},
			{"\u043e\u0433\u043e\u043d", "fire flame"},
			{"\u043e\u0433\u043d\u044f", "fire flame"},
			{"\u043f\u043e\u0436\u0430\u0440", "fire"},
			{"\u0433\u043e\u043b\u043e\u0432", "face head"},
			{"\u043f\u0430\u043b\u0435\u0446", "thumb finger"},
			{"\u043b\u0430\u0439\u043a", "thumb up"},
			{"\u0440\u0443\u043a", "hand hands"},
			{"\u043f\u0440\u0438\u0432\u0435\u0442", "wave hi"},
			{"\u043f\u043e\u043a\u0430", "wave goodbye"},
			{"\u043c\u0430\u0448\u0438\u043d", "car automobile"},
			{"\u0430\u0432\u0442\u043e", "car automobile"},
			{"\u0432\u0435\u043b\u043e\u0441\u0438\u043f\u0435\u0434", "bike bicycle"},
			{"\u0441\u0430\u043c\u043e\u043b\u0435\u0442", "airplane plane"},
			{"\u043f\u043e\u0435\u0437\u0434", "train"},
			{"\u043a\u043e\u0440\u0430\u0431", "ship boat"},
			{"\u0440\u0430\u043a\u0435\u0442", "rocket"},
			{"\u0437\u0432\u0435\u0437\u0434", "star sparkle"},
			{"\u0441\u043e\u043b\u043d", "sun"},
			{"\u043b\u0443\u043d", "moon"},
			{"\u0441\u043d\u0435\u0433", "snow snowflake"},
			{"\u0434\u043e\u0436\u0434", "rain"},
			{"\u043c\u043e\u043b\u043d\u0438", "lightning thunder"},
			{"\u0432\u043e\u0434\u0430", "water droplet"},
			{"\u0446\u0432\u0435\u0442", "flower blossom"},
			{"\u0440\u043e\u0437", "rose"},
			{"\u0434\u0435\u0440\u0435\u0432", "tree"},
			{"\u0433\u0440\u0438\u0431", "mushroom"},
			{"\u043f\u0442\u0438\u0446", "bird"},
			{"\u0440\u044b\u0431", "fish"},
			{"\u043c\u0435\u0434\u0432\u0435\u0434", "bear"},
			{"\u0437\u0430\u044f\u0446", "rabbit"},
			{"\u043a\u0440\u043e\u043b", "rabbit bunny"},
			{"\u043b\u0438\u0441", "fox"},
			{"\u0432\u043e\u043b\u043a", "wolf"},
			{"\u043c\u044b\u0448", "mouse rat"},
			{"\u043b\u043e\u0448\u0430\u0434", "horse"},
			{"\u043a\u043e\u0440\u043e\u0432", "cow"},
			{"\u0442\u0438\u0433\u0440", "tiger"},
			{"\u043b\u0435\u0432", "lion"},
			{"\u0441\u0432\u0438\u043d", "pig"},
			{"\u043e\u0431\u0435\u0437\u044c\u044f\u043d", "monkey"},
			{"\u0431\u0430\u043d\u0430\u043d", "banana"},
			{"\u044f\u0431\u043b\u043e\u043a", "apple"},
			{"\u043f\u0438\u0446\u0446", "pizza"},
			{"\u0442\u043e\u0440\u0442", "cake"},
			{"\u043a\u043e\u0444\u0435", "coffee"},
			{"\u043f\u0438\u0432", "beer"},
			{"\u0444\u043b\u0430\u0433", "flag"},
			{"\u0443\u043a\u0440\u0430\u0438\u043d", "ukraine"},
			{"\u043f\u043e\u0434\u0430\u0440", "gift present"},
			{"\u043f\u0440\u0430\u0437\u0434", "party celebration"},
			{"\u043a\u043e\u043c\u043f\u044c\u044e\u0442", "computer laptop"},
			{"\u0442\u0435\u043b\u0435\u0444\u043e\u043d", "phone"},
			{"\u043c\u043e\u043b\u043e\u0442", "hammer"},
			{"\u0447\u0435\u0440\u0435\u043f", "skull"},
			{"\u0433\u0430\u043b\u043e\u0447", "check mark"},
			{"\u0437\u0430\u043c\u043e\u043a", "lock"},
			{"\u043a\u043b\u044e\u0447", "key"},
			{"\u0441\u043c\u0430\u0439\u043b", "face smile"},
			{"\u0431\u0435\u0433", "run running"},
		};
		for(const auto &Alias : aAliases)
		{
			if(!str_utf8_find_nocase(pQuery, Alias[0]))
				continue;
			std::string_view Keywords(Alias[1]);
			while(!Keywords.empty())
			{
				const auto Split = Keywords.find(' ');
				const std::string Term(Keywords.substr(0, Split));
				if(str_utf8_find_nocase(Entry.m_pName, Term.c_str()))
					return true;
				if(Split == std::string_view::npos)
					break;
				Keywords.remove_prefix(Split + 1);
			}
		}
		return false;
	}

	constexpr const char *apQuickReactions[] = {"👍", "❤️", "😂", "🔥"};

	struct SSticker
	{
		const char *m_pId;
		const char *m_pLabel;
		const char *m_pEmoji;
		int m_Pack; // 0: Reiv, 1: Tee, 2: Pet
		bool m_Animated;
		int m_Emote = EMOTE_NORMAL;
		vec2 m_Look = vec2(1.0f, 0.0f);
	};

	constexpr SSticker aStickers[] = {
		{"rise:wave", "Wave", "👋", 0, false},
		{"rise:heart", "Heart", "❤️", 0, true},
		{"tee:happy", "Tee Happy", nullptr, 1, false, EMOTE_HAPPY, vec2(1.0f, -0.15f)},
		{"tee:surprise", "Tee Wow", nullptr, 1, true, EMOTE_SURPRISE, vec2(1.0f, -0.35f)},
		{"pet:cheer", "Pet Cheer", nullptr, 2, true, EMOTE_HAPPY, vec2(0.8f, -0.6f)},
		{"pet:sleep", "Pet Sleep", nullptr, 2, false, EMOTE_BLINK, vec2(0.4f, 0.6f)},
		{"tee:grin", "Tee Grin", nullptr, 1, false, EMOTE_HAPPY, vec2(1.0f, -0.49f)},
		{"tee:oops", "Tee Oops", nullptr, 1, true, EMOTE_SURPRISE, vec2(-1.0f, -0.17f)},
		{"tee:focus", "Tee Focus", nullptr, 1, false, EMOTE_ANGRY, vec2(1.0f, 0.17f)},
		{"tee:squint", "Tee Squint", nullptr, 1, true, EMOTE_BLINK, vec2(-1.0f, 0.49f)},
		{"tee:ouch", "Tee Ouch", nullptr, 1, false, EMOTE_PAIN, vec2(1.0f, -0.49f)},
		{"tee:look", "Tee Look", nullptr, 1, true, EMOTE_NORMAL, vec2(-1.0f, -0.17f)},
		{"tee:look_up", "Tee Look up", nullptr, 1, false, EMOTE_NORMAL, vec2(1.0f, 0.17f)},
		{"tee:side_eye", "Tee Side eye", nullptr, 1, true, EMOTE_ANGRY, vec2(-1.0f, 0.49f)},
		{"pet:grin", "Pet Grin", nullptr, 2, false, EMOTE_HAPPY, vec2(1.0f, -0.49f)},
		{"pet:oops", "Pet Oops", nullptr, 2, true, EMOTE_SURPRISE, vec2(-1.0f, -0.17f)},
		{"pet:focus", "Pet Focus", nullptr, 2, false, EMOTE_ANGRY, vec2(1.0f, 0.17f)},
		{"pet:squint", "Pet Squint", nullptr, 2, true, EMOTE_BLINK, vec2(-1.0f, 0.49f)},
		{"pet:ouch", "Pet Ouch", nullptr, 2, false, EMOTE_PAIN, vec2(1.0f, -0.49f)},
		{"pet:look", "Pet Look", nullptr, 2, true, EMOTE_NORMAL, vec2(-1.0f, -0.17f)},
		{"pet:look_up", "Pet Look up", nullptr, 2, false, EMOTE_NORMAL, vec2(1.0f, 0.17f)},
		{"pet:side_eye", "Pet Side eye", nullptr, 2, true, EMOTE_ANGRY, vec2(-1.0f, 0.49f)},
	};

	const SSticker *FindSticker(const std::string &Id)
	{
		for(const auto &Entry : aStickers)
			if(Id == Entry.m_pId)
				return &Entry;
		return nullptr;
	}

	std::string StickerPreviewText(const std::string &Id)
	{
		if(const auto *pSticker = FindSticker(Id))
			return std::string("[") + Localize("Sticker") + ": " + Localize(pSticker->m_pLabel) + "]";
		return std::string("[") + Localize("Sticker") + "]";
	}

	std::string Text(const json_value &Value)
	{
		return Value.type == json_string ? static_cast<const char *>(Value) : "";
	}

	int64_t Number(const json_value &Value)
	{
		return Value.type == json_integer ? std::max<int64_t>(0, Value.u.integer) : 0;
	}

	bool Yes(const json_value &Value)
	{
		return Value.type == json_boolean && Value.u.boolean;
	}

	void Attribute(CJsonWriter &Writer, const char *pKey, const char *pValue)
	{
		Writer.WriteAttribute(pKey);
		Writer.WriteStrValue(pValue);
	}

	void Boolean(CJsonWriter &Writer, const char *pKey, bool Value)
	{
		Writer.WriteAttribute(pKey);
		Writer.WriteBoolValue(Value);
	}

	std::string MessageNonce()
	{
		unsigned char aBytes[16];
		secure_random_fill(aBytes, sizeof(aBytes));
		aBytes[6] = (aBytes[6] & 15) | 64;
		aBytes[8] = (aBytes[8] & 63) | 128;
		char aId[37];
		str_format(aId, sizeof(aId), "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
			aBytes[0], aBytes[1], aBytes[2], aBytes[3], aBytes[4], aBytes[5], aBytes[6], aBytes[7],
			aBytes[8], aBytes[9], aBytes[10], aBytes[11], aBytes[12], aBytes[13], aBytes[14], aBytes[15]);
		return aId;
	}

	// Extract "HH:MM" and "YYYY-MM-DD" from ISO-8601 timestamp string.
	void FormatTimestamp(const std::string &Iso, char *pTime, size_t TimeSize, char *pDate, size_t DateSize)
	{
		if(Iso.size() >= 16 && Iso[10] == 'T')
		{
			std::tm Utc{};
			Utc.tm_year = str_toint(Iso.substr(0, 4).c_str()) - 1900;
			Utc.tm_mon = str_toint(Iso.substr(5, 2).c_str()) - 1;
			Utc.tm_mday = str_toint(Iso.substr(8, 2).c_str());
			Utc.tm_hour = str_toint(Iso.substr(11, 2).c_str());
			Utc.tm_min = str_toint(Iso.substr(14, 2).c_str());
			time_t Stamp;
#if defined(CONF_FAMILY_WINDOWS)
			Stamp = _mkgmtime(&Utc);
#else
			Stamp = timegm(&Utc);
#endif
			std::tm Local{};
#if defined(CONF_FAMILY_WINDOWS)
			localtime_s(&Local, &Stamp);
#else
			localtime_r(&Stamp, &Local);
#endif
			str_format(pDate, DateSize, "%04d-%02d-%02d", Local.tm_year + 1900, Local.tm_mon + 1, Local.tm_mday);
			str_format(pTime, TimeSize, "%02d:%02d", Local.tm_hour, Local.tm_min);
		}
		else
		{
			pTime[0] = '\0';
			pDate[0] = '\0';
		}
	}

	std::string RelativeTimestamp(const std::string &Iso)
	{
		if(Iso.size() < 16 || Iso[4] != '-' || Iso[7] != '-' || Iso[10] != 'T')
			return {};
		const int Year = str_toint(Iso.substr(0, 4).c_str());
		const unsigned Month = str_toint(Iso.substr(5, 2).c_str());
		const unsigned Day = str_toint(Iso.substr(8, 2).c_str());
		const int Hour = str_toint(Iso.substr(11, 2).c_str());
		const int Minute = str_toint(Iso.substr(14, 2).c_str());
		if(Month < 1 || Month > 12 || Day < 1 || Day > 31 || Hour > 23 || Minute > 59)
			return {};
		const int AdjustedYear = Year - (Month <= 2);
		const int Era = (AdjustedYear >= 0 ? AdjustedYear : AdjustedYear - 399) / 400;
		const unsigned YearOfEra = static_cast<unsigned>(AdjustedYear - Era * 400);
		const unsigned DayOfYear = static_cast<unsigned>((153 * (static_cast<int>(Month) + (Month > 2 ? -3 : 9)) + 2) / 5 + static_cast<int>(Day) - 1);
		const unsigned DayOfEra = YearOfEra * 365 + YearOfEra / 4 - YearOfEra / 100 + DayOfYear;
		const int64_t Stamp = (static_cast<int64_t>(Era) * 146097 + DayOfEra - 719468) * 86400 + Hour * 3600 + Minute * 60;
		const int64_t Diff = std::max<int64_t>(0, time_timestamp() - Stamp);
		char aBuf[64];
		if(Diff < 60)
			return Localize("just now");
		const int64_t Count = Diff < 3600 ? Diff / 60 : Diff < 86400 ? Diff / 3600 :
									       Diff / 86400;
		const bool One = Count % 10 == 1 && Count % 100 != 11;
		const bool Few = Count % 10 >= 2 && Count % 10 <= 4 && (Count % 100 < 12 || Count % 100 > 14);
		const char *pUnit = Diff < 3600  ? (One ? "minute ago" : Few ? "minutes ago (few)" :
									       "minutes ago") :
				    Diff < 86400 ? (One ? "hour ago" : Few ? "hours ago (few)" :
									     "hours ago") :
						   (One ? "day ago" : Few ? "days ago (few)" :
									    "days ago");
		str_format(aBuf, sizeof(aBuf), Localize(pUnit), static_cast<long long>(Count));
		return aBuf;
	}

	bool SameAuthorSeries(bool PreviousMine, const std::string &PreviousAuthor, const std::string &PreviousTime,
		bool CurrentMine, const std::string &CurrentAuthor, const std::string &CurrentTime, bool Global)
	{
		const auto ValidMinute = [](const std::string &Time) {
			if(Time.size() < 16 || Time[4] != '-' || Time[7] != '-' || (Time[10] != 'T' && Time[10] != ' ') || Time[13] != ':')
				return false;
			for(const int Pos : {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15})
				if(Time[Pos] < '0' || Time[Pos] > '9')
					return false;
			const int Month = str_toint(Time.substr(5, 2).c_str());
			const int Day = str_toint(Time.substr(8, 2).c_str());
			const int Hour = str_toint(Time.substr(11, 2).c_str());
			const int Minute = str_toint(Time.substr(14, 2).c_str());
			return Month >= 1 && Month <= 12 && Day >= 1 && Day <= 31 && Hour <= 23 && Minute <= 59;
		};
		if(PreviousMine != CurrentMine || (Global && PreviousAuthor != CurrentAuthor) ||
			!ValidMinute(PreviousTime) || !ValidMinute(CurrentTime) || PreviousTime.substr(0, 10) != CurrentTime.substr(0, 10))
			return false;
		const int PreviousMinute = str_toint(PreviousTime.substr(11, 2).c_str()) * 60 + str_toint(PreviousTime.substr(14, 2).c_str());
		const int CurrentMinute = str_toint(CurrentTime.substr(11, 2).c_str()) * 60 + str_toint(CurrentTime.substr(14, 2).c_str());
		return std::abs(PreviousMinute - CurrentMinute) <= 5;
	}

	std::string FormatLastSeen(int64_t LastSeen)
	{
		if(LastSeen <= 0)
			return Localize("Offline");
		const int64_t Diff = std::max<int64_t>(0, time_timestamp() - LastSeen);
		char aBuf[64];
		if(Diff < 60)
			str_format(aBuf, sizeof(aBuf), "%s", Localize("Last seen just now"));
		else
		{
			const int64_t Count = Diff < 3600 ? Diff / 60 : Diff < 86400 ? Diff / 3600 :
										       Diff / 86400;
			const bool One = Count % 10 == 1 && Count % 100 != 11;
			const bool Few = Count % 10 >= 2 && Count % 10 <= 4 && (Count % 100 < 12 || Count % 100 > 14);
			const char *pUnit = Diff < 3600  ? (One ? "Last seen %lld minute ago" : Few ? "Last seen %lld minutes ago (few)" :
												      "Last seen %lld minutes ago") :
					    Diff < 86400 ? (One ? "Last seen %lld hour ago" : Few ? "Last seen %lld hours ago (few)" :
												    "Last seen %lld hours ago") :
							   (One ? "Last seen %lld day ago" : Few ? "Last seen %lld days ago (few)" :
												   "Last seen %lld days ago");
			str_format(aBuf, sizeof(aBuf), Localize(pUnit), static_cast<long long>(Count));
		}
		return aBuf;
	}

	// Popup state for message context menu, reaction catalog, forward picker, sticker/emoji panel, user menu, and confirmations.
	struct SMessengerPopupState
	{
		CMenus *m_pMenus = nullptr;
		int64_t m_MessageId = 0;
		std::string m_PeerId;
		std::string m_PeerName;
		bool m_PeerBlocked = false;
		std::string m_ForwardKind;
		std::string m_ForwardBody;
		std::string m_ForwardAuthor;
		int m_ReactionCategory = 0;
		int m_StickerPanelTab = 1; // 0: Emojis, 1: Stickers
		int m_StickerPackTab = 0; // 0: All, 1: Tee, 2: Pet
		std::string m_HoverStickerId;
	} g_MessengerPopup;

	SPopupMenuId s_MsgContextPopupId;
	SPopupMenuId s_ReactionCatalogPopupId;
	SPopupMenuId s_ForwardPopupId;
	SPopupMenuId s_DeleteConfirmPopupId;
	SPopupMenuId s_UserContextPopupId;
	SPopupMenuId s_BlockConfirmPopupId;
	SPopupMenuId s_StickerPanelPopupId;
	SPopupMenuId s_HeaderActionsPopupId;
	CLineInputBuffered<48> s_ReactionSearchInput;
}

std::vector<const char *> CMenus::FindReivEmoji(const char *pQuery) const
{
	std::vector<const char *> vResults;
	for(const auto &Entry : aEmojiCatalog)
		if(EmojiMatches(Entry, pQuery))
			vResults.push_back(Entry.m_pEmoji);
	return vResults;
}

void CMenus::DrawEmojiIcon(const CUIRect &Rect, const char *pEmoji, float Alpha)
{
	static_assert(EMOJI_PAGE_COUNT == sizeof(m_aEmojiTextures) / sizeof(m_aEmojiTextures[0]));
	const int Index = EmojiIndex(pEmoji);
	if(Index >= 0)
	{
		const int Page = Index / EMOJI_PAGE_SIZE;
		if(!m_aEmojiTextureLoaded[Page])
		{
			m_aEmojiTextureLoaded[Page] = true;
			char aPath[40];
			str_format(aPath, sizeof(aPath), "reiv-emoji/%02d.png", Page);
			m_aEmojiTextures[Page] = Graphics()->LoadTexture(aPath, IStorage::TYPE_ALL);
		}
	}
	if(Index >= 0 && m_aEmojiTextures[Index / EMOJI_PAGE_SIZE].IsValid())
	{
		const int Cell = Index % EMOJI_PAGE_SIZE;
		const int Col = Cell % EMOJI_PAGE_SIDE;
		const int Row = Cell / EMOJI_PAGE_SIDE;
		const float U0 = (Col + 0.03f) / EMOJI_PAGE_SIDE;
		const float V0 = (Row + 0.03f) / EMOJI_PAGE_SIDE;
		const float U1 = (Col + 0.97f) / EMOJI_PAGE_SIDE;
		const float V1 = (Row + 0.97f) / EMOJI_PAGE_SIDE;
		const float Side = std::min(Rect.w, Rect.h);
		const vec2 C = Rect.Center();
		Graphics()->TextureSet(m_aEmojiTextures[Index / EMOJI_PAGE_SIZE]);
		Graphics()->QuadsBegin();
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);
		Graphics()->QuadsSetSubset(U0, V0, U1, V1);
		IGraphics::CQuadItem Quad(C.x - Side * 0.5f, C.y - Side * 0.5f, Side, Side);
		Graphics()->QuadsDrawTL(&Quad, 1);
		Graphics()->QuadsEnd();
	}
	else
	{
		SLabelProperties Props;
		Props.SetColor(ReivStyle::TEXT.WithAlpha(Alpha));
		Ui()->DoLabel(&Rect, pEmoji, std::min(Rect.w, Rect.h) * 0.78f, TEXTALIGN_MC, Props);
	}
}

void CMenus::LoadMessengerPersistence()
{
	m_MessengerUnreadCache.clear();
	m_MessengerUnreadCacheDirty = true;
	if(!Storage() || m_MessengerAccount.empty())
		return;
	const std::string UnreadPath = "rise-messenger-unread-" + m_MessengerAccount + ".txt";
	if(IOHANDLE File = Storage()->OpenFile(UnreadPath.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE))
	{
		const int64_t Size = io_length(File);
		if(Size > 0 && Size <= 65536)
		{
			std::string Data(Size, '\0');
			if(io_read(File, Data.data(), Data.size()) == Data.size())
			{
				size_t Pos = 0;
				while(Pos < Data.size())
				{
					size_t End = Data.find('\n', Pos);
					if(End == std::string::npos)
						End = Data.size();
					const std::string Line = Data.substr(Pos, End - Pos);
					const size_t Sep = Line.find('=');
					if(Sep != std::string::npos)
					{
						const std::string Peer = Line.substr(0, Sep);
						const int64_t Count = str_toint(Line.substr(Sep + 1).c_str());
						if(!Peer.empty() && Count > 0)
							m_MessengerUnreadCache[Peer] = Count;
					}
					Pos = End + 1;
				}
			}
		}
		io_close(File);
	}
	m_MessengerStickerUsage.clear();
	const std::string StickerPath = "rise-sticker-usage-" + m_MessengerAccount + ".txt";
	if(IOHANDLE File = Storage()->OpenFile(StickerPath.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE))
	{
		const int64_t Size = io_length(File);
		if(Size > 0 && Size <= 16384)
		{
			std::string Data(Size, '\0');
			if(io_read(File, Data.data(), Data.size()) == Data.size())
			{
				size_t Pos = 0;
				while(Pos < Data.size())
				{
					size_t End = Data.find('\n', Pos);
					if(End == std::string::npos)
						End = Data.size();
					const std::string Line = Data.substr(Pos, End - Pos);
					const size_t Sep = Line.find('=');
					if(Sep != std::string::npos)
					{
						const std::string Id = Line.substr(0, Sep);
						const int Count = str_toint(Line.substr(Sep + 1).c_str());
						if(!Id.empty() && Count > 0)
							m_MessengerStickerUsage[Id] = Count;
					}
					Pos = End + 1;
				}
			}
		}
		io_close(File);
	}
}

void CMenus::SaveMessengerUnreadCache()
{
	if(!Storage() || m_MessengerAccount.empty())
		return;
	std::unordered_map<std::string, int64_t> Unread;
	for(const auto &Conv : m_vMessengerConversations)
	{
		if(Conv.m_Unread > 0)
			Unread[Conv.m_Id] = Conv.m_Unread;
	}
	if(Unread != m_MessengerUnreadCache)
	{
		m_MessengerUnreadCache = std::move(Unread);
		m_MessengerUnreadCacheDirty = true;
	}
	if(!m_MessengerUnreadCacheDirty)
		return;
	std::string Out;
	for(const auto &[Peer, Count] : m_MessengerUnreadCache)
		Out += Peer + "=" + std::to_string(Count) + "\n";
	const std::string Path = "rise-messenger-unread-" + m_MessengerAccount + ".txt";
	if(IOHANDLE File = Storage()->OpenFile(Path.c_str(), IOFLAG_WRITE, IStorage::TYPE_SAVE))
	{
		const bool Written = io_write(File, Out.data(), Out.size()) == Out.size();
		const bool Closed = io_close(File) == 0;
		m_MessengerUnreadCacheDirty = !Written || !Closed;
	}
}

void CMenus::SaveStickerUsage() const
{
	if(!Storage() || m_MessengerAccount.empty())
		return;
	std::string Out;
	for(const auto &[Id, Count] : m_MessengerStickerUsage)
	{
		if(Count > 0)
			Out += Id + "=" + std::to_string(Count) + "\n";
	}
	const std::string Path = "rise-sticker-usage-" + m_MessengerAccount + ".txt";
	if(IOHANDLE File = Storage()->OpenFile(Path.c_str(), IOFLAG_WRITE, IStorage::TYPE_SAVE))
	{
		io_write(File, Out.data(), Out.size());
		io_close(File);
	}
}

int CMenus::MessengerUnreadCount() const
{
	int64_t Total = 0;
	if(!m_vMessengerConversations.empty())
	{
		for(const auto &Conv : m_vMessengerConversations)
			Total += std::max<int64_t>(0, Conv.m_Unread);
	}
	else
	{
		for(const auto &[Peer, Count] : m_MessengerUnreadCache)
			Total += std::max<int64_t>(0, Count);
	}
	return static_cast<int>(std::clamp<int64_t>(Total, 0, 9999));
}

int CMenus::FriendsNotificationCount() const
{
	return MessengerUnreadCount() + GameClient()->m_LocalProfile.Sync().IncomingFriendRequestCount();
}

void CMenus::RenderNotificationBadge(const CUIRect &Rect, int Count, float &Anim, float Scale, float Alpha)
{
	const float Frame = std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f);
	Anim = UiAnimation::Visibility(Anim, Count > 0, Frame);
	if(Anim < 0.02f && Count <= 0)
		return;
	const int DisplayCount = std::max(1, Count);
	char aText[12];
	if(DisplayCount > 99)
		str_copy(aText, "99+");
	else
		str_format(aText, sizeof(aText), "%d", DisplayCount);

	const float FontSize = 9.0f * Scale;
	const float Height = 15.0f * Scale;
	const float TextW = TextRender()->TextWidth(FontSize, aText);
	const float Width = std::max(Height, TextW + 8.0f * Scale);
	const float DrawScale = 0.65f + 0.35f * Anim;
	const float W = Width * DrawScale;
	const float H = Height * DrawScale;
	const float RightPad = 6.0f * Scale;
	const CUIRect Pill{Rect.x + Rect.w - RightPad - W, Rect.Center().y - H * 0.5f, W, H};
	const float EffectiveAlpha = Alpha * Anim;
	Pill.Draw(ReivStyle::SELECTION.WithAlpha(0.95f * EffectiveAlpha), IGraphics::CORNER_ALL, H * 0.5f);
	SLabelProperties Props;
	Props.SetColor(ReivStyle::TEXT.WithAlpha(EffectiveAlpha));
	Ui()->DoLabel(&Pill, aText, FontSize * DrawScale, TEXTALIGN_MC, Props);
}

bool CMenus::RequestMessenger(EMessengerRequest Kind, const std::string &Path, const std::string *pBody)
{
	auto &pSlot = pBody ? m_pMessengerWrite : m_pMessengerRead;
	if(pSlot || time_get() < m_MessengerPauseUntil)
		return false;
	pSlot = GameClient()->m_LocalProfile.Sync().MessengerRequest(Path, pBody);
	if(!pSlot)
		return false;
	(pBody ? m_MessengerWriteKind : m_MessengerReadKind) = Kind;
	if(pBody)
		m_MessengerWritePeer = m_MessengerPeer;
	Http()->Run(pSlot);
	return true;
}

std::string CMenus::MessengerClearPath() const
{
	const auto IsId = [](const std::string &Id) {
		return Id.size() == 8 && Id.find_first_not_of("0123456789") == std::string::npos;
	};
	if(!IsId(m_MessengerAccount) || !IsId(m_MessengerPeer))
		return {};
	return "reiv-messenger-clear-" + m_MessengerAccount + "-" + m_MessengerPeer + ".txt";
}

void CMenus::SelectMessengerPeer(const std::string &Id, const std::string &Name)
{
	if(m_MessengerPeer == Id)
		return;
	if(!m_MessengerPeer.empty())
	{
		if(m_MessengerEditId == 0)
			m_MessengerDrafts[m_MessengerPeer] = m_MessengerInput.GetString();
	}
	m_MessengerPeer = Id;
	m_MessengerPeerName = Name;
	m_MessengerClearedThrough = 0;
	const std::string ClearPath = MessengerClearPath();
	if(!ClearPath.empty())
	{
		if(IOHANDLE File = Storage()->OpenFile(ClearPath.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE))
		{
			char aId[32]{};
			io_read(File, aId, sizeof(aId) - 1);
			io_close(File);
			m_MessengerClearedThrough = std::max<int64_t>(0, std::strtoll(aId, nullptr, 10));
		}
	}
	m_MessengerEditId = 0;
	m_MessengerInput.Clear();
	if(!Id.empty())
	{
		const auto DraftIt = m_MessengerDrafts.find(Id);
		if(DraftIt != m_MessengerDrafts.end() && !DraftIt->second.empty())
			m_MessengerInput.Set(DraftIt->second.c_str());
	}
	m_MessengerSearchInput.Clear();
	m_MessengerSearch.clear();
	m_MessengerSearchOpen = false;
	m_MessengerSearchFocus = false;
	m_MessengerSearchMatchIndex = 0;
	m_MessengerNextHistory = m_MessengerBefore = m_MessengerReply = m_MessengerJump = 0;
	m_MessengerHighlightId = m_MessengerHighlightUntil = 0;
	m_MessengerReadThrough = m_MessengerVisibleThrough = 0;
	m_MessengerTyping = m_MessengerBlocked = m_MessengerPeerOnline = false;
	m_MessengerPeerLastSeen = 0;
	m_MessengerNewBelowCount = 0;
	m_MessengerAtBottom = true;
	m_MessengerScrollEnd = true;
	m_MessengerPreserveScroll = false;
	m_vMessengerMessages.clear();
	if(m_pMessengerTranslation)
		m_pMessengerTranslation->Abort();
	m_pMessengerTranslation.reset();
	m_MessengerTranslations.clear();
	m_MessengerScroll.Reset();
	m_pMessengerStatus = "";
}

std::string CMenus::MessengerConversationPath() const
{
	return MessengerIsGlobal() ? "/channels/global" : "/" + m_MessengerPeer;
}

void CMenus::SendMessenger(const char *pKind, const char *pBody, const char *pForwardedAuthor)
{
	if(m_MessengerPeer.empty() || m_MessengerBlocked || m_pMessengerWrite || !*str_utf8_skip_whitespaces(pBody))
		return;
	const std::string Fwd = pForwardedAuthor ? pForwardedAuthor : "";
	const std::string Attempt = m_MessengerPeer + "|" + pKind + "|" + std::to_string(m_MessengerReply) + "|" + Fwd + "|" + pBody;
	if(Attempt != m_MessengerAttempt)
	{
		m_MessengerAttempt = Attempt;
		m_MessengerNonce = MessageNonce();
	}
	CJsonStringWriter Writer;
	Writer.BeginObject();
	Attribute(Writer, "nonce", m_MessengerNonce.c_str());
	Attribute(Writer, "kind", pKind);
	Attribute(Writer, "body", pBody);
	if(m_MessengerReply && !pForwardedAuthor)
		Attribute(Writer, "reply_to", std::to_string(m_MessengerReply).c_str());
	if(pForwardedAuthor && pForwardedAuthor[0])
		Attribute(Writer, "forwarded_author", pForwardedAuthor);
	const auto &Forward = m_MessengerForwardPreview;
	if(str_comp(pKind, "sticker") == 0 && (!pForwardedAuthor || Forward.m_HasMeta))
	{
		const bool PreserveAppearance = pForwardedAuthor != nullptr;
		Writer.WriteAttribute("meta");
		Writer.BeginObject();
		Attribute(Writer, "tee_skin", PreserveAppearance ? Forward.m_TeeSkin.c_str() : g_Config.m_ClPlayerSkin[0] ? g_Config.m_ClPlayerSkin :
															    "default");
		Boolean(Writer, "tee_custom", PreserveAppearance ? Forward.m_TeeCustom : g_Config.m_ClPlayerUseCustomColor != 0);
		Writer.WriteAttribute("tee_body");
		Writer.WriteIntValue(PreserveAppearance ? Forward.m_TeeBody : g_Config.m_ClPlayerColorBody & 0xffffff);
		Writer.WriteAttribute("tee_feet");
		Writer.WriteIntValue(PreserveAppearance ? Forward.m_TeeFeet : g_Config.m_ClPlayerColorFeet & 0xffffff);
		Attribute(Writer, "pet_skin", PreserveAppearance ? Forward.m_PetSkin.c_str() : g_Config.m_ClReivPetSkin[0] ? g_Config.m_ClReivPetSkin :
															     "twinbop");
		Boolean(Writer, "pet_custom", PreserveAppearance ? Forward.m_PetCustom : g_Config.m_ClReivPetCustomColor != 0);
		Writer.WriteAttribute("pet_body");
		Writer.WriteIntValue(PreserveAppearance ? Forward.m_PetBody : g_Config.m_ClReivPetBodyColor & 0xffffff);
		Writer.WriteAttribute("pet_feet");
		Writer.WriteIntValue(PreserveAppearance ? Forward.m_PetFeet : g_Config.m_ClReivPetFeetColor & 0xffffff);
		Writer.EndObject();
	}
	Writer.EndObject();
	const auto Body = Writer.GetOutputString();
	const bool IsForward = pForwardedAuthor != nullptr;
	if(RequestMessenger(EMessengerRequest::SEND, MessengerConversationPath() + "/send", &Body))
	{
		m_MessengerSending = true;
		m_MessengerDraftAtSend = (!IsForward && str_comp(pKind, "text") == 0) ? pBody : "";
		if(str_comp(pKind, "sticker") == 0)
		{
			m_MessengerStickerUsage[pBody] += 1;
			SaveStickerUsage();
		}
		m_pMessengerStatus = Localize("Sending message…");
	}
}

void CMenus::EditMessengerMessage(int64_t MessageId, const char *pBody)
{
	if(m_MessengerPeer.empty() || m_pMessengerWrite || !*str_utf8_skip_whitespaces(pBody))
		return;
	CJsonStringWriter Writer;
	Writer.BeginObject();
	Attribute(Writer, "body", pBody);
	Writer.EndObject();
	const auto Body = Writer.GetOutputString();
	if(RequestMessenger(EMessengerRequest::EDIT, MessengerConversationPath() + "/edit/" + std::to_string(MessageId), &Body))
		m_pMessengerStatus = Localize("Saving changes…");
}

void CMenus::DeleteMessengerMessage(int64_t MessageId)
{
	if(m_MessengerPeer.empty() || m_pMessengerWrite)
		return;
	const std::string Body = "{}";
	if(RequestMessenger(EMessengerRequest::DELETE_MSG, MessengerConversationPath() + "/delete/" + std::to_string(MessageId), &Body))
		m_pMessengerStatus = Localize("Deleting message…");
}

void CMenus::ToggleMessengerReaction(int64_t MessageId, const char *pEmoji)
{
	if(m_MessengerPeer.empty() || m_pMessengerWrite)
		return;
	const auto &PublicId = GameClient()->m_LocalProfile.Sync().PublicId();
	bool Remove = false;
	for(const auto &Msg : m_vMessengerMessages)
	{
		if(Msg.m_Id == MessageId)
		{
			for(const auto &Reaction : Msg.m_vReactions)
			{
				if(Reaction.m_AccountId == PublicId && Reaction.m_Emoji == pEmoji)
				{
					Remove = true;
					break;
				}
			}
			break;
		}
	}
	CJsonStringWriter Writer;
	Writer.BeginObject();
	Attribute(Writer, "emoji", Remove ? "" : pEmoji);
	Writer.EndObject();
	const auto Body = Writer.GetOutputString();
	if(RequestMessenger(EMessengerRequest::REACTION, MessengerConversationPath() + "/reaction/" + std::to_string(MessageId), &Body))
	{
		m_MessengerReactionMessage = MessageId;
		m_MessengerReactionEmoji = Remove ? "" : pEmoji;
	}
}

void CMenus::TickReivMessenger()
{
	auto &Sync = GameClient()->m_LocalProfile.Sync();
	const char *pAccount = Sync.CloudGhostAccount();
	if(m_MessengerAccount != pAccount)
	{
		for(auto *pSlot : {&m_pMessengerRead, &m_pMessengerWrite, &m_pMessengerDelivery, &m_pMessengerTranslation})
		{
			if(*pSlot)
				(*pSlot)->Abort();
			pSlot->reset();
		}
		m_MessengerAccount = pAccount;
		SelectMessengerPeer("", "");
		m_vMessengerConversations.clear();
		m_MessengerDrafts.clear();
		m_MessengerNotice.clear();
		m_MessengerLastNotifiedPeer.clear();
		m_MessengerLastNotifiedId = 0;
		m_MessengerAttempt.clear();
		m_MessengerNonce.clear();
		m_MessengerDraftAtSend.clear();
		m_MessengerTranslations.clear();
		m_MessengerNextList = m_MessengerPauseUntil = 0;
		LoadMessengerPersistence();
	}
	if(m_MessengerAccount.empty())
		return;
	const int64_t Now = time_get();
	if(m_MessengerTranslationLanguage != g_Config.m_ClReivChatLanguage)
	{
		m_MessengerTranslationLanguage = g_Config.m_ClReivChatLanguage;
		if(m_pMessengerTranslation)
			m_pMessengerTranslation->Abort();
		m_pMessengerTranslation.reset();
		m_MessengerTranslations.clear();
	}
	if(m_pMessengerTranslation && m_pMessengerTranslation->Done())
	{
		auto pRequest = std::move(m_pMessengerTranslation);
		std::unique_ptr<json_value, decltype(&json_value_free)> pJson(
			pRequest->State() == EHttpState::DONE ? pRequest->ResultJson() : nullptr, json_value_free);
		if(m_MessengerTranslations.size() >= 256)
			m_MessengerTranslations.clear();
		m_MessengerTranslations[m_MessengerTranslationId] = pJson ? Text((*pJson)["text"]) : "";
	}
	const auto Check = [&](IHttpRequest &Request) {
		const int Code = Request.State() == EHttpState::DONE ? Request.StatusCode() : 0;
		if(Code == 429)
			m_MessengerPauseUntil = Now + std::clamp<int64_t>(Request.RetryAfterSeconds().value_or(10), 5, 120) * time_freq();
		return Code;
	};
	if(m_pMessengerDelivery && m_pMessengerDelivery->Done())
	{
		Check(*m_pMessengerDelivery);
		m_pMessengerDelivery.reset();
	}
	if(m_pMessengerWrite && m_pMessengerWrite->Done())
	{
		auto pRequest = std::move(m_pMessengerWrite);
		const int Code = Check(*pRequest);
		const bool Current = m_MessengerWritePeer == m_MessengerPeer;
		m_MessengerSending = false;
		if(Code == 200)
		{
			if(m_MessengerWriteKind == EMessengerRequest::SEND)
			{
				m_MessengerAttempt.clear();
				m_MessengerNonce.clear();
				if(Current)
				{
					if(!m_MessengerDraftAtSend.empty() && m_MessengerDraftAtSend == m_MessengerInput.GetString())
					{
						m_MessengerInput.Clear();
						m_MessengerDrafts.erase(m_MessengerPeer);
					}
					m_MessengerReply = m_MessengerBefore = m_MessengerJump = 0;
					m_MessengerScrollEnd = true;
				}
			}
			else if(m_MessengerWriteKind == EMessengerRequest::EDIT)
			{
				if(Current)
				{
					m_MessengerEditId = 0;
					m_MessengerInput.Clear();
				}
			}
			else if(m_MessengerWriteKind == EMessengerRequest::REACTION && Current)
			{
				const std::string OwnId = Sync.PublicId();
				for(auto &Message : m_vMessengerMessages)
				{
					if(Message.m_Id != m_MessengerReactionMessage)
						continue;
					std::erase_if(Message.m_vReactions, [&](const auto &Reaction) { return Reaction.m_AccountId == OwnId; });
					if(!m_MessengerReactionEmoji.empty())
						Message.m_vReactions.push_back({m_MessengerReactionEmoji, OwnId, Client()->PlayerName()});
					break;
				}
				if(m_pMessengerRead && m_MessengerReadKind == EMessengerRequest::HISTORY)
				{
					m_pMessengerRead->Abort();
					m_pMessengerRead.reset();
				}
			}
			else if(m_MessengerWriteKind == EMessengerRequest::RECEIPT && Current)
			{
				m_MessengerReadThrough = m_MessengerAcknowledging;
				for(auto &Conv : m_vMessengerConversations)
				{
					if(Conv.m_Id == m_MessengerPeer)
					{
						Conv.m_Unread = 0;
						SaveMessengerUnreadCache();
						break;
					}
				}
			}
			if(m_MessengerWriteKind != EMessengerRequest::TYPING)
			{
				m_pMessengerStatus = "";
				m_MessengerNextHistory = 0;
				m_MessengerNextList = 0;
			}
		}
		else if(m_MessengerWriteKind != EMessengerRequest::TYPING && Current)
			m_pMessengerStatus = Code == 403 ? Localize("Messaging unavailable for this player") : Localize("Message request failed");
	}
	if(m_pMessengerRead && m_pMessengerRead->Done())
	{
		auto pRequest = std::move(m_pMessengerRead);
		const int Code = Check(*pRequest);
		std::unique_ptr<json_value, decltype(&json_value_free)> pJson(Code == 200 ? pRequest->ResultJson() : nullptr, json_value_free);
		if(pJson)
		{
			const auto &Root = *pJson;
			const bool Valid = m_MessengerReadKind == EMessengerRequest::LIST    ? Root["conversations"].type == json_array :
					   m_MessengerReadKind == EMessengerRequest::HISTORY ? Root["messages"].type == json_array :
											       Root["allow_messages"].type == json_boolean && Root["share_activity"].type == json_boolean;
			if(!Valid)
				pJson.reset();
		}
		if(!pJson)
		{
			m_pMessengerStatus = Localize("Reiv Messenger is unavailable");
			m_MessengerPauseUntil = std::max(m_MessengerPauseUntil, Now + (Code == 404 ? 120 : 15) * time_freq());
		}
		else if(m_MessengerReadKind == EMessengerRequest::LIST)
		{
			if(str_comp(m_pMessengerStatus, Localize("Reiv Messenger is unavailable")) == 0)
				m_pMessengerStatus = "";
			const auto &List = (*pJson)["conversations"];
			std::vector<SMessengerConversation> vList;
			std::string DeliveryIds;
			if(List.type == json_array)
			{
				vList.reserve(std::min(100u, List.u.array.length));
				for(unsigned Index = 0; Index < std::min(100u, List.u.array.length); ++Index)
				{
					const auto &Row = List[Index];
					const auto Id = Number(Row["public_id"]);
					if(Id < 1 || Id > 99999999)
						continue;
					char aId[9];
					str_format(aId, sizeof(aId), "%08d", static_cast<int>(Id));
					SMessengerConversation Conv;
					Conv.m_Id = aId;
					Conv.m_Name = Text(Row["nickname"]);
					Conv.m_Body = Text(Row["body"]);
					Conv.m_Kind = Text(Row["kind"]);
					char aTime[16], aDate[16];
					FormatTimestamp(Text(Row["created_at"]), aTime, sizeof(aTime), aDate, sizeof(aDate));
					Conv.m_Time = aTime;
					Conv.m_Newest = Number(Row["newest"]);
					Conv.m_Unread = Number(Row["unread"]);
					Conv.m_Online = Yes(Row["online"]);
					Conv.m_Deleted = Yes(Row["deleted"]);
					Conv.m_LastSeen = Number(Row["last_seen"]);
					const auto &Appearance = Row["appearance"];
					if(Appearance.type == json_object)
					{
						Conv.m_Skin = Text(Appearance["skin"]);
						Conv.m_CustomSkinColors = Yes(Appearance["custom"]);
						Conv.m_SkinBody = static_cast<int>(Number(Appearance["body"]));
						Conv.m_SkinFeet = static_cast<int>(Number(Appearance["feet"]));
					}
					vList.push_back(std::move(Conv));
					if(const auto Pending = Number(Row["pending_delivery"]); Pending > 0)
					{
						if(!DeliveryIds.empty())
							DeliveryIds += ',';
						DeliveryIds += std::to_string(Pending);
					}
					const auto &Entry = vList.back();
					const auto It = std::find_if(m_vMessengerConversations.begin(), m_vMessengerConversations.end(), [&](const auto &Old) { return Old.m_Id == Entry.m_Id; });
					if(Entry.m_Unread && (It == m_vMessengerConversations.end() || Entry.m_Newest > It->m_Newest) &&
						(!m_MessengerVisible || m_MessengerPeer != Entry.m_Id) &&
						!(m_MessengerLastNotifiedPeer == Entry.m_Id && m_MessengerLastNotifiedId == Entry.m_Newest))
					{
						m_MessengerLastNotifiedPeer = Entry.m_Id;
						m_MessengerLastNotifiedId = Entry.m_Newest;
						m_MessengerNotice = Sync.FriendDisplayName(Entry.m_Id.c_str(), Entry.m_Name.c_str());
					}
				}
			}
			// Conversation order only changes when a new list arrives.
			std::sort(vList.begin(), vList.end(), [](const auto &A, const auto &B) { return A.m_Newest > B.m_Newest; });
			m_vMessengerConversations.swap(vList);
			SaveMessengerUnreadCache();
			if(!DeliveryIds.empty() && !m_pMessengerDelivery && Now >= m_MessengerPauseUntil)
			{
				const std::string Body = "{\"messages\":[" + DeliveryIds + "]}";
				m_pMessengerDelivery = Sync.MessengerRequest("/delivery", &Body);
				if(m_pMessengerDelivery)
					Http()->Run(m_pMessengerDelivery);
			}
		}
		else if(m_MessengerReadKind == EMessengerRequest::HISTORY && m_MessengerPeer == m_MessengerFetchPeer &&
			m_MessengerBefore == m_MessengerFetchBefore && m_MessengerSearch == m_MessengerFetchSearch)
		{
			const auto &Messages = (*pJson)["messages"];
			const int64_t PrevLast = m_vMessengerMessages.empty() ? 0 : m_vMessengerMessages.back().m_Id;
			m_vMessengerMessages.clear();
			if(Messages.type == json_array)
			{
				for(unsigned Index = 0; Index < std::min(50u, Messages.u.array.length); ++Index)
				{
					const auto &Row = Messages[Index];
					SMessengerMessage Entry;
					Entry.m_Id = Number(Row["id"]);
					if(Entry.m_Id <= m_MessengerClearedThrough)
						continue;
					Entry.m_Body = Text(Row["body"]);
					Entry.m_Kind = Text(Row["kind"]);
					Entry.m_Time = Text(Row["created_at"]);
					Entry.m_Author = Text(Row["author"]);
					Entry.m_AuthorId = Text(Row["author_id"]);
					const auto &Appearance = Row["appearance"];
					if(Appearance.type == json_object)
					{
						Entry.m_TeeSkin = Text(Appearance["skin"]);
						Entry.m_TeeCustom = Yes(Appearance["custom"]);
						Entry.m_TeeBody = Number(Appearance["body"]);
						Entry.m_TeeFeet = Number(Appearance["feet"]);
						Entry.m_HasAppearance = !Entry.m_TeeSkin.empty();
					}
					Entry.m_Quote = Text(Row["quote_body"]);
					Entry.m_QuoteAuthor = Text(Row["quote_author"]);
					Entry.m_ForwardedAuthor = Text(Row["forwarded_author"]);
					Entry.m_Reply = Number(Row["reply_to"]);
					Entry.m_Mine = Yes(Row["mine"]);
					Entry.m_Delivered = Row["delivered_at"].type == json_string;
					Entry.m_Read = Row["read_at"].type == json_string;
					Entry.m_Edited = Row["edited_at"].type == json_string;
					Entry.m_Deleted = Yes(Row["deleted"]);
					Entry.m_QuoteDeleted = Yes(Row["quote_deleted"]);
					const auto &Meta = Row["meta"];
					if(Meta.type == json_object)
					{
						Entry.m_HasMeta = true;
						Entry.m_TeeSkin = Text(Meta["tee_skin"]);
						Entry.m_TeeCustom = Yes(Meta["tee_custom"]);
						Entry.m_TeeBody = static_cast<int>(Number(Meta["tee_body"]));
						Entry.m_TeeFeet = static_cast<int>(Number(Meta["tee_feet"]));
						Entry.m_PetSkin = Text(Meta["pet_skin"]);
						Entry.m_PetCustom = Yes(Meta["pet_custom"]);
						Entry.m_PetBody = static_cast<int>(Number(Meta["pet_body"]));
						Entry.m_PetFeet = static_cast<int>(Number(Meta["pet_feet"]));
					}
					const auto &Reactions = Row["reactions"];
					if(Reactions.type == json_array)
					{
						for(unsigned R = 0; R < std::min(64u, Reactions.u.array.length); ++R)
						{
							const auto Player = Number(Reactions[R]["player"]);
							if(Player < 1 || Player > 99999999)
								continue;
							char aId[9];
							str_format(aId, sizeof(aId), "%08d", static_cast<int>(Player));
							Entry.m_vReactions.push_back({Text(Reactions[R]["emoji"]), aId, Text(Reactions[R]["name"])});
						}
					}
					m_vMessengerMessages.push_back(std::move(Entry));
				}
			}
			if(MessengerIsGlobal())
			{
				const int64_t RetainedFrom = Number((*pJson)["retained_from"]);
				if(RetainedFrom > 0)
					std::erase_if(m_vMessengerMessages, [RetainedFrom](const auto &Message) { return Message.m_Id < RetainedFrom; });
			}
			if(m_vMessengerMessages.size() > 200)
				m_vMessengerMessages.erase(m_vMessengerMessages.begin(), m_vMessengerMessages.end() - 200);
			m_MessengerTyping = Yes((*pJson)["typing"]);
			m_MessengerBlocked = Yes((*pJson)["blocked"]);
			m_MessengerPeerOnline = Yes((*pJson)["peer_online"]);
			m_MessengerPeerLastSeen = Number((*pJson)["peer_last_seen"]);
			if(m_MessengerJump && m_MessengerBefore == m_MessengerJump + 1 &&
				std::none_of(m_vMessengerMessages.begin(), m_vMessengerMessages.end(), [&](const auto &Message) { return Message.m_Id == m_MessengerJump; }))
			{
				m_MessengerJump = 0;
				m_pMessengerStatus = Localize("Original message is unavailable");
			}
			if(!m_MessengerJump && !m_MessengerBefore && m_MessengerSearch.empty() && !m_vMessengerMessages.empty() && m_vMessengerMessages.back().m_Id > PrevLast)
			{
				if(m_MessengerAtBottom || PrevLast == 0)
					m_MessengerScrollEnd = true;
				else
					m_MessengerNewBelowCount += 1;
			}
		}
	}
	const auto VisibleThrough = std::exchange(m_MessengerVisibleThrough, 0);
	if(Now < m_MessengerPauseUntil)
	{
		m_MessengerVisible = false;
		return;
	}
	if(Now >= m_MessengerNextList && RequestMessenger(EMessengerRequest::LIST, ""))
		m_MessengerNextList = Now + (m_MessengerVisible ? 6 : 15) * time_freq();
	if(m_MessengerVisible && !m_MessengerPeer.empty() && Now >= m_MessengerNextHistory)
	{
		char aEscaped[369];
		EscapeUrl(aEscaped, m_MessengerSearch.c_str());
		const std::string Path = MessengerConversationPath() + "/history?before=" + std::to_string(m_MessengerBefore) + "&search=" + aEscaped;
		if(RequestMessenger(EMessengerRequest::HISTORY, Path))
		{
			m_MessengerFetchPeer = m_MessengerPeer;
			m_MessengerFetchSearch = m_MessengerSearch;
			m_MessengerFetchBefore = m_MessengerBefore;
			m_MessengerNextHistory = Now + 3 * time_freq();
		}
	}
	if(m_MessengerVisible && !m_MessengerPeer.empty() && !MessengerIsGlobal() && !m_MessengerBefore && m_MessengerSearch.empty())
	{
		if(VisibleThrough > m_MessengerReadThrough)
		{
			const auto Body = "{\"through\":" + std::to_string(VisibleThrough) + ",\"read\":true}";
			if(RequestMessenger(EMessengerRequest::RECEIPT, "/" + m_MessengerPeer + "/receipt", &Body))
				m_MessengerAcknowledging = VisibleThrough;
		}
	}
	m_MessengerVisible = false;
}

CUi::EPopupMenuFunctionResult CMenus::PopupReactionCatalog(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	CUIRect Header, CloseBtn, SearchRow, CatRow;
	View.HSplitTop(22.0f, &Header, &View);
	Header.VSplitRight(22.0f, &Header, &CloseBtn);
	pMenus->Ui()->DoLabel(&Header, Localize("Reactions"), 12.5f, TEXTALIGN_ML);
	static CButtonContainer s_Close;
	if(pMenus->DoButton_Menu(&s_Close, "×", 0, &CloseBtn))
		return CUi::POPUP_CLOSE_CURRENT;

	View.HSplitTop(4.0f, nullptr, &View);
	View.HSplitTop(22.0f, &SearchRow, &View);
	s_ReactionSearchInput.SetEmptyText(Localize("Search emoji"));
	pMenus->Ui()->DoEditBox(&s_ReactionSearchInput, &SearchRow, 10.5f);
	View.HSplitTop(5.0f, nullptr, &View);

	const char *apCats[] = {Localize("All"), Localize("Smileys"), Localize("Hearts"), Localize("People"), Localize("Symbols")};
	View.HSplitTop(20.0f, &CatRow, &View);
	static CButtonContainer s_aCats[5];
	const float CatW = CatRow.w / 5.0f;
	for(int i = 0; i < 5; ++i)
	{
		CUIRect Tab;
		CatRow.VSplitLeft(CatW, &Tab, &CatRow);
		Tab.VMargin(1.0f, &Tab);
		if(pMenus->DoButton_Menu(&s_aCats[i], apCats[i], g_MessengerPopup.m_ReactionCategory == i, &Tab))
			g_MessengerPopup.m_ReactionCategory = i;
	}
	View.HSplitTop(6.0f, nullptr, &View);

	const char *pQuery = s_ReactionSearchInput.GetString();
	static std::string s_Query;
	static int s_Category = -1;
	static std::vector<const SEmojiEntry *> vItems;
	static CScrollRegion s_Scroll;
	if(s_Category != g_MessengerPopup.m_ReactionCategory || s_Query != pQuery)
	{
		s_Query = pQuery;
		s_Category = g_MessengerPopup.m_ReactionCategory;
		vItems.clear();
		for(const auto &Entry : aEmojiCatalog)
		{
			if(s_Category && Entry.m_Category != s_Category - 1)
				continue;
			if(!EmojiMatches(Entry, pQuery))
				continue;
			vItems.push_back(&Entry);
		}
		s_Scroll.Reset();
	}

	s_Scroll.Begin(&View);
	static CButtonContainer s_aEmojiButtons[std::size(aEmojiCatalog)];
	const int Cols = std::max(4, static_cast<int>(View.w / 32.0f));
	const float CellSize = View.w / Cols;
	CUIRect Row;
	for(size_t i = 0; i < vItems.size(); ++i)
	{
		if(i % Cols == 0)
			View.HSplitTop(CellSize, &Row, &View);
		CUIRect Cell;
		Row.VSplitLeft(CellSize, &Cell, &Row);
		Cell.Margin(2.0f, &Cell);
		if(!s_Scroll.AddRect(Cell))
			continue;
		const int Idx = vItems[i]->m_Index;
		const bool Hover = pMenus->Ui()->MouseInside(&Cell);
		ReivStyle::DrawProfileButton(Cell, false, Hover, 5.0f, Hover ? 0.65f : 0.0f);
		CUIRect IconRect;
		Cell.Margin(4.0f, &IconRect);
		pMenus->DrawEmojiIcon(IconRect, vItems[i]->m_pEmoji);
		if(pMenus->Ui()->DoButtonLogic(&s_aEmojiButtons[Idx], 0, &Cell, BUTTONFLAG_LEFT))
		{
			pMenus->ToggleMessengerReaction(g_MessengerPopup.m_MessageId, vItems[i]->m_pEmoji);
			s_Scroll.End();
			return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
		}
	}
	s_Scroll.End();
	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CMenus::PopupForwardTarget(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	CUIRect Header, CloseBtn;
	View.HSplitTop(24.0f, &Header, &View);
	Header.VSplitRight(24.0f, &Header, &CloseBtn);
	pMenus->Ui()->DoLabel(&Header, Localize("Forward to…"), 13.5f, TEXTALIGN_ML);
	static CButtonContainer s_Close;
	if(pMenus->DoButton_Menu(&s_Close, "×", 0, &CloseBtn))
		return CUi::POPUP_CLOSE_CURRENT;
	View.HSplitTop(6.0f, nullptr, &View);

	auto &Sync = pMenus->GameClient()->m_LocalProfile.Sync();
	static CScrollRegion s_Scroll;
	s_Scroll.Begin(&View);
	static CButtonContainer s_aTargets[128];
	unsigned BtnIdx = 0;
	for(const auto &Friend : Sync.SocialPlayers())
	{
		if(Friend.m_Relation != "friend" || BtnIdx >= std::size(s_aTargets))
			continue;
		CUIRect Row;
		View.HSplitTop(28.0f, &Row, &View);
		View.HSplitTop(3.0f, nullptr, &View);
		if(!s_Scroll.AddRect(Row))
		{
			++BtnIdx;
			continue;
		}
		const bool Hover = pMenus->Ui()->MouseInside(&Row);
		ReivStyle::DrawProfileButton(Row, false, Hover, 5.0f, 0.55f);
		CUIRect LabelRect;
		Row.VMargin(8.0f, &LabelRect);
		CUIRect Portrait;
		LabelRect.VSplitLeft(24.0f, &Portrait, &LabelRect);
		LabelRect.VSplitLeft(6.0f, nullptr, &LabelRect);
		CTeeRenderInfo Tee;
		Tee.Apply(pMenus->GameClient()->m_Skins.Find(Friend.m_Skin.empty() ? "default" : Friend.m_Skin.c_str()));
		Tee.ApplyColors(Friend.m_CustomSkinColors, Friend.m_SkinBody, Friend.m_SkinFeet);
		Tee.m_Size = 22.0f;
		pMenus->RenderTools()->RenderIdleTeeAtCenter(&Tee, Portrait.Center());
		const char *pName = Sync.FriendDisplayName(Friend.m_Id.c_str(), Friend.m_Name.c_str());
		pMenus->Ui()->DoLabel(&LabelRect, pName, 11.0f, TEXTALIGN_ML, {.m_MaxWidth = LabelRect.w, .m_EllipsisAtEnd = true});
		if(pMenus->Ui()->DoButtonLogic(&s_aTargets[BtnIdx++], 0, &Row, BUTTONFLAG_LEFT))
		{
			pMenus->SelectMessengerPeer(Friend.m_Id, pName);
			pMenus->SendMessenger(g_MessengerPopup.m_ForwardKind.c_str(), g_MessengerPopup.m_ForwardBody.c_str(), g_MessengerPopup.m_ForwardAuthor.c_str());
			s_Scroll.End();
			return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
		}
	}
	s_Scroll.End();
	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CMenus::PopupDeleteConfirm(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	CUIRect Prompt, Btns, CancelBtn, DeleteBtn;
	View.HSplitBottom(26.0f, &Prompt, &Btns);
	pMenus->Ui()->DoLabel(&Prompt, Localize("Delete this message?"), 12.0f, TEXTALIGN_MC);
	Btns.VSplitMid(&CancelBtn, &DeleteBtn, 6.0f);
	static CButtonContainer s_Cancel, s_Confirm;
	if(pMenus->DoButton_Menu(&s_Cancel, Localize("Cancel"), 0, &CancelBtn))
		return CUi::POPUP_CLOSE_CURRENT;
	if(pMenus->DoButton_Menu(&s_Confirm, Localize("Delete"), 0, &DeleteBtn, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_ALL, 5.0f, 0.0f, ColorRGBA(0.75f, 0.22f, 0.26f, 0.90f)))
	{
		pMenus->DeleteMessengerMessage(g_MessengerPopup.m_MessageId);
		return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
	}
	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CMenus::PopupBlockConfirm(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	CUIRect Prompt, Btns, CancelBtn, BlockBtn;
	View.HSplitBottom(26.0f, &Prompt, &Btns);
	char aMsg[128];
	str_format(aMsg, sizeof(aMsg), g_MessengerPopup.m_PeerBlocked ? Localize("Unblock %s?") : Localize("Block %s?"), g_MessengerPopup.m_PeerName.c_str());
	SLabelProperties PromptProps;
	PromptProps.m_MaxWidth = Prompt.w;
	PromptProps.m_EllipsisAtEnd = true;
	pMenus->Ui()->DoLabel(&Prompt, aMsg, 11.5f, TEXTALIGN_MC, PromptProps);
	Btns.VSplitMid(&CancelBtn, &BlockBtn, 6.0f);
	static CButtonContainer s_Cancel, s_Confirm;
	if(pMenus->DoButton_Menu(&s_Cancel, Localize("Cancel"), 0, &CancelBtn))
		return CUi::POPUP_CLOSE_CURRENT;
	const char *pActionLabel = g_MessengerPopup.m_PeerBlocked ? Localize("Unblock") : Localize("Block");
	if(pMenus->DoButton_Menu(&s_Confirm, pActionLabel, 0, &BlockBtn, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_ALL, 5.0f, 0.0f,
		   g_MessengerPopup.m_PeerBlocked ? ReivStyle::BLUE.WithAlpha(0.8f) : ColorRGBA(0.75f, 0.22f, 0.26f, 0.90f)))
	{
		const std::string Body = "{}";
		pMenus->RequestMessenger(CMenus::EMessengerRequest::BLOCK, "/" + g_MessengerPopup.m_PeerId + (g_MessengerPopup.m_PeerBlocked ? "/unblock" : "/block"), &Body);
		return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
	}
	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CMenus::PopupUserContext(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	const auto ActionRow = [&](CButtonContainer &Btn, const char *pIcon, const char *pLabel, ColorRGBA Color = ReivStyle::TEXT) {
		CUIRect Row, IconR, TextR;
		View.HSplitTop(25.0f, &Row, &View);
		View.HSplitTop(2.0f, nullptr, &View);
		const bool Hover = pMenus->Ui()->MouseInside(&Row);
		ReivStyle::DrawProfileButton(Row, false, Hover, 5.0f, Hover ? 0.65f : 0.0f);
		Row.VMargin(6.0f, &Row);
		Row.VSplitLeft(18.0f, &IconR, &TextR);
		SLabelProperties IconProps;
		IconProps.SetColor(Color);
		pMenus->TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		pMenus->Ui()->DoLabel(&IconR, pIcon, 10.5f, TEXTALIGN_ML, IconProps);
		pMenus->TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		pMenus->Ui()->DoLabel(&TextR, pLabel, 11.0f, TEXTALIGN_ML, IconProps);
		return pMenus->Ui()->DoButtonLogic(&Btn, 0, &Row, BUTTONFLAG_LEFT) != 0;
	};
	static CButtonContainer s_OpenChat, s_OpenProfile, s_Block;
	if(ActionRow(s_OpenChat, "\uF4AD", Localize("Open conversation")))
	{
		pMenus->SelectMessengerPeer(g_MessengerPopup.m_PeerId, g_MessengerPopup.m_PeerName);
		return CUi::POPUP_CLOSE_CURRENT;
	}
	if(ActionRow(s_OpenProfile, "\uF007", Localize("Open profile")))
	{
		pMenus->m_FriendProfileId = g_MessengerPopup.m_PeerId;
		return CUi::POPUP_CLOSE_CURRENT;
	}
	const bool Blocked = g_MessengerPopup.m_PeerBlocked;
	if(ActionRow(s_Block, Blocked ? "\uF09C" : "\uF05E", Blocked ? Localize("Unblock") : Localize("Block"), Blocked ? ReivStyle::MINT : ColorRGBA(1.0f, 0.45f, 0.48f, 1.0f)))
	{
		SPopupMenuProperties Props;
		Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
		Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
		const CUIRect Screen = *pMenus->Ui()->Screen();
		pMenus->Ui()->DoPopupMenu(&s_BlockConfirmPopupId, Screen.Center().x - 115.0f, Screen.Center().y - 42.0f, 230.0f, 84.0f, pMenus, PopupBlockConfirm, Props);
		return CUi::POPUP_KEEP_OPEN;
	}
	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CMenus::PopupMessageContext(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	const auto It = std::find_if(pMenus->m_vMessengerMessages.begin(), pMenus->m_vMessengerMessages.end(), [&](const auto &M) {
		return M.m_Id == g_MessengerPopup.m_MessageId;
	});
	if(It == pMenus->m_vMessengerMessages.end())
		return CUi::POPUP_CLOSE_CURRENT;
	const auto &Msg = *It;

	if(!Msg.m_Deleted)
	{
		CUIRect ReactBar;
		View.HSplitTop(30.0f, &ReactBar, &View);
		View.HSplitTop(4.0f, nullptr, &View);
		static CButtonContainer s_aQuick[4], s_More;
		const float CellW = ReactBar.w / 5.0f;
		for(int i = 0; i < 4; ++i)
		{
			CUIRect Cell;
			ReactBar.VSplitLeft(CellW, &Cell, &ReactBar);
			Cell.Margin(2.0f, &Cell);
			const bool Hover = pMenus->Ui()->MouseInside(&Cell);
			ReivStyle::DrawProfileButton(Cell, false, Hover, 5.0f, Hover ? 0.65f : 0.0f);
			CUIRect IconR;
			Cell.Margin(4.0f, &IconR);
			pMenus->DrawEmojiIcon(IconR, apQuickReactions[i]);
			if(pMenus->Ui()->DoButtonLogic(&s_aQuick[i], 0, &Cell, BUTTONFLAG_LEFT))
			{
				pMenus->ToggleMessengerReaction(Msg.m_Id, apQuickReactions[i]);
				return CUi::POPUP_CLOSE_CURRENT;
			}
		}
		if(pMenus->DoButton_Menu(&s_More, "···", 0, &ReactBar))
		{
			SPopupMenuProperties Props;
			Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
			Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
			s_ReactionSearchInput.Clear();
			g_MessengerPopup.m_ReactionCategory = 0;
			pMenus->Ui()->DoPopupMenu(&s_ReactionCatalogPopupId, View.x, View.y, 260.0f, 250.0f, pMenus, PopupReactionCatalog, Props);
		}
	}

	const auto ActionRow = [&](CButtonContainer &Btn, const char *pIcon, const char *pLabel, ColorRGBA Color = ReivStyle::TEXT) {
		CUIRect Row, IconR, TextR;
		View.HSplitTop(24.0f, &Row, &View);
		View.HSplitTop(2.0f, nullptr, &View);
		const bool Hover = pMenus->Ui()->MouseInside(&Row);
		ReivStyle::DrawProfileButton(Row, false, Hover, 5.0f, Hover ? 0.65f : 0.0f);
		Row.VMargin(6.0f, &Row);
		Row.VSplitLeft(18.0f, &IconR, &TextR);
		SLabelProperties IconProps;
		IconProps.SetColor(Color);
		pMenus->TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		pMenus->Ui()->DoLabel(&IconR, pIcon, 10.0f, TEXTALIGN_ML, IconProps);
		pMenus->TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		pMenus->Ui()->DoLabel(&TextR, pLabel, 10.5f, TEXTALIGN_ML, IconProps);
		return pMenus->Ui()->DoButtonLogic(&Btn, 0, &Row, BUTTONFLAG_LEFT) != 0;
	};
	static CButtonContainer s_Reply, s_Copy, s_Forward, s_Edit, s_Delete;
	if(!Msg.m_Deleted && ActionRow(s_Reply, "\uF3E5", Localize("Reply")))
	{
		pMenus->m_MessengerReply = Msg.m_Id;
		pMenus->m_MessengerEditId = 0;
		return CUi::POPUP_CLOSE_CURRENT;
	}
	if(!Msg.m_Deleted && Msg.m_Kind == "text" && ActionRow(s_Copy, "\uF0C5", Localize("Copy text")))
	{
		pMenus->Input()->SetClipboardText(Msg.m_Body.c_str());
		return CUi::POPUP_CLOSE_CURRENT;
	}
	if(!Msg.m_Deleted && ActionRow(s_Forward, "\uF064", Localize("Forward")))
	{
		pMenus->m_MessengerForwardPreview = Msg;
		g_MessengerPopup.m_ForwardKind = Msg.m_Kind;
		g_MessengerPopup.m_ForwardBody = Msg.m_Body;
		g_MessengerPopup.m_ForwardAuthor = !Msg.m_ForwardedAuthor.empty() ? Msg.m_ForwardedAuthor :
						   Msg.m_Mine                     ? pMenus->Client()->PlayerName() :
										    (Msg.m_Author.empty() ? pMenus->m_MessengerPeerName : Msg.m_Author);
		SPopupMenuProperties Props;
		Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
		Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
		const CUIRect Screen = *pMenus->Ui()->Screen();
		pMenus->Ui()->DoPopupMenu(&s_ForwardPopupId, Screen.Center().x - 130.0f, Screen.Center().y - 140.0f, 260.0f, 280.0f, pMenus, PopupForwardTarget, Props);
		return CUi::POPUP_KEEP_OPEN;
	}
	if(Msg.m_Mine && !Msg.m_Deleted && Msg.m_Kind == "text" && ActionRow(s_Edit, "\uF303", Localize("Edit")))
	{
		pMenus->m_MessengerEditId = Msg.m_Id;
		pMenus->m_MessengerReply = 0;
		pMenus->m_MessengerInput.Set(Msg.m_Body.c_str());
		pMenus->Ui()->SetActiveItem(&pMenus->m_MessengerInput);
		return CUi::POPUP_CLOSE_CURRENT;
	}
	if(Msg.m_Mine && !Msg.m_Deleted && ActionRow(s_Delete, "\uF2ED", Localize("Delete"), ColorRGBA(1.0f, 0.45f, 0.48f, 1.0f)))
	{
		SPopupMenuProperties Props;
		Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
		Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
		const CUIRect Screen = *pMenus->Ui()->Screen();
		pMenus->Ui()->DoPopupMenu(&s_DeleteConfirmPopupId, Screen.Center().x - 115.0f, Screen.Center().y - 42.0f, 230.0f, 84.0f, pMenus, PopupDeleteConfirm, Props);
		return CUi::POPUP_KEEP_OPEN;
	}
	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CMenus::PopupHeaderActions(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	const bool Global = pMenus->MessengerIsGlobal();
	const auto ActionRow = [&](CButtonContainer &Btn, const char *pIcon, const char *pLabel, ColorRGBA Color = ReivStyle::TEXT) {
		CUIRect Row, IconR, TextR;
		View.HSplitTop(25.0f, &Row, &View);
		View.HSplitTop(2.0f, nullptr, &View);
		const bool Hover = pMenus->Ui()->MouseInside(&Row);
		ReivStyle::DrawProfileButton(Row, false, Hover, 5.0f, Hover ? 0.65f : 0.0f);
		Row.VMargin(6.0f, &Row);
		Row.VSplitLeft(18.0f, &IconR, &TextR);
		SLabelProperties IconProps;
		IconProps.SetColor(Color);
		pMenus->TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		pMenus->Ui()->DoLabel(&IconR, pIcon, 10.5f, TEXTALIGN_ML, IconProps);
		pMenus->TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		pMenus->Ui()->DoLabel(&TextR, pLabel, 11.0f, TEXTALIGN_ML, IconProps);
		return pMenus->Ui()->DoButtonLogic(&Btn, 0, &Row, BUTTONFLAG_LEFT) != 0;
	};
	static CButtonContainer s_ClearHistory;
	if(!Global && ActionRow(s_ClearHistory, "\uF1F8", Localize("Clear history")))
	{
		static SPopupMenuId s_ClearPopup;
		const CUIRect Screen = *pMenus->Ui()->Screen();
		pMenus->Ui()->DoPopupMenu(&s_ClearPopup, Screen.Center().x - 135.0f, Screen.Center().y - 37.0f, 270.0f, 74.0f, pMenus,
			[](void *pContext, CUIRect Box, bool) {
				auto *pContextMenus = static_cast<CMenus *>(pContext);
				CUIRect Prompt, Actions, Cancel, Confirm;
				Box.HSplitBottom(25.0f, &Prompt, &Actions);
				pContextMenus->Ui()->DoLabel(&Prompt, Localize("Clear chat history on this device?"), 11.0f, TEXTALIGN_MC);
				Actions.VSplitMid(&Cancel, &Confirm, 6.0f);
				static CButtonContainer s_Cancel, s_Confirm;
				if(pContextMenus->DoButton_Menu(&s_Cancel, Localize("Cancel"), 0, &Cancel))
					return CUi::POPUP_CLOSE_CURRENT;
				if(!pContextMenus->DoButton_Menu(&s_Confirm, Localize("Clear"), 0, &Confirm))
					return CUi::POPUP_KEEP_OPEN;
				const std::string Path = pContextMenus->MessengerClearPath();
				int64_t Through = pContextMenus->m_MessengerClearedThrough;
				for(const auto &Message : pContextMenus->m_vMessengerMessages)
					Through = std::max(Through, Message.m_Id);
				for(const auto &Conversation : pContextMenus->m_vMessengerConversations)
					if(Conversation.m_Id == pContextMenus->m_MessengerPeer)
						Through = std::max(Through, Conversation.m_Newest);
				if(!Path.empty())
				{
					if(IOHANDLE File = pContextMenus->Storage()->OpenFile(Path.c_str(), IOFLAG_WRITE, IStorage::TYPE_SAVE))
					{
						const std::string Value = std::to_string(Through);
						const bool Saved = io_write(File, Value.data(), Value.size()) == Value.size();
						if(io_close(File) == 0 && Saved)
						{
							pContextMenus->m_MessengerClearedThrough = Through;
							pContextMenus->m_vMessengerMessages.clear();
							pContextMenus->m_MessengerBefore = pContextMenus->m_MessengerReply = pContextMenus->m_MessengerJump = 0;
							pContextMenus->m_MessengerNextHistory = 0;
							return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
						}
					}
				}
				return CUi::POPUP_KEEP_OPEN;
			});
		return CUi::POPUP_KEEP_OPEN;
	}
	static CButtonContainer s_Invite, s_Block, s_Profile;
	if(!Global && ActionRow(s_Profile, "\uF007", Localize("Open profile")))
	{
		pMenus->OpenMessengerProfile(pMenus->m_MessengerPeer.c_str(), pMenus->m_MessengerPeerName.c_str());
		return CUi::POPUP_CLOSE_CURRENT;
	}
	if(pMenus->Client()->State() == IClient::STATE_ONLINE && ActionRow(s_Invite, "\uF234", Localize("Invite to server")))
	{
		char aAddress[NETADDR_MAXSTRSIZE];
		const auto Address = pMenus->Client()->ServerAddress();
		net_addr_str(&Address, aAddress, sizeof(aAddress), true);
		pMenus->SendMessenger("invite", aAddress);
		return CUi::POPUP_CLOSE_CURRENT;
	}
	if(!Global && ActionRow(s_Block, pMenus->m_MessengerBlocked ? "\uF09C" : "\uF05E",
			      pMenus->m_MessengerBlocked ? Localize("Unblock") : Localize("Block"),
			      pMenus->m_MessengerBlocked ? ReivStyle::MINT : ColorRGBA(1.0f, 0.45f, 0.48f, 1.0f)))
	{
		g_MessengerPopup.m_PeerId = pMenus->m_MessengerPeer;
		g_MessengerPopup.m_PeerName = pMenus->m_MessengerPeerName;
		g_MessengerPopup.m_PeerBlocked = pMenus->m_MessengerBlocked;
		SPopupMenuProperties Props;
		Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
		Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
		const CUIRect Screen = *pMenus->Ui()->Screen();
		pMenus->Ui()->DoPopupMenu(&s_BlockConfirmPopupId, Screen.Center().x - 115.0f, Screen.Center().y - 42.0f, 230.0f, 84.0f, pMenus, PopupBlockConfirm, Props);
		return CUi::POPUP_KEEP_OPEN;
	}
	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CMenus::PopupStickerEmojiPanel(void *pContext, CUIRect View, bool Active)
{
	CMenus *pMenus = static_cast<CMenus *>(pContext);
	CUIRect TopTabs, CloseBtn;
	View.HSplitTop(24.0f, &TopTabs, &View);
	TopTabs.VSplitRight(24.0f, &TopTabs, &CloseBtn);
	TopTabs.VSplitRight(4.0f, &TopTabs, nullptr);
	static CButtonContainer s_Close, s_TabEmoji, s_TabSticker;
	if(pMenus->DoButton_Menu(&s_Close, "×", 0, &CloseBtn))
		return CUi::POPUP_CLOSE_CURRENT;
	CUIRect EmojiTab, StickerTab;
	TopTabs.VSplitMid(&EmojiTab, &StickerTab, 4.0f);
	if(pMenus->DoButton_Menu(&s_TabEmoji, Localize("Emojis"), g_MessengerPopup.m_StickerPanelTab == 0, &EmojiTab))
		g_MessengerPopup.m_StickerPanelTab = 0;
	if(pMenus->DoButton_Menu(&s_TabSticker, Localize("Stickers"), g_MessengerPopup.m_StickerPanelTab == 1, &StickerTab))
		g_MessengerPopup.m_StickerPanelTab = 1;
	View.HSplitTop(6.0f, nullptr, &View);

	if(g_MessengerPopup.m_StickerPanelTab == 0)
	{
		static CLineInputBuffered<48> s_EmojiSearch;
		static std::string s_EmojiQuery;
		static int s_Category = 0, s_LastCategory = -1;
		static CButtonContainer s_aCategories[5];
		static std::vector<int> s_vEmojiMatches;
		static CScrollRegion s_EmojiScroll;
		CUIRect Search;
		View.HSplitTop(23.0f, &Search, &View);
		s_EmojiSearch.SetEmptyText(Localize("Search emoji"));
		pMenus->Ui()->DoEditBox(&s_EmojiSearch, &Search, 10.5f);
		CUIRect Categories;
		View.HSplitTop(24.0f, &Categories, &View);
		const char *apCategories[] = {Localize("All"), Localize("Faces"), Localize("Gestures"), Localize("People"), Localize("Symbols")};
		const float CategoryWidth = Categories.w / std::size(apCategories);
		for(int i = 0; i < static_cast<int>(std::size(apCategories)); ++i)
		{
			CUIRect Tab;
			Categories.VSplitLeft(CategoryWidth, &Tab, &Categories);
			Tab.Margin(1.0f, &Tab);
			if(pMenus->DoButton_Menu(&s_aCategories[i], apCategories[i], s_Category == i, &Tab))
				s_Category = i;
		}
		const char *pQuery = s_EmojiSearch.GetString();
		static bool s_EmojiSearchInitialized = false;
		if(!s_EmojiSearchInitialized || s_EmojiQuery != pQuery || s_LastCategory != s_Category)
		{
			s_EmojiSearchInitialized = true;
			s_EmojiQuery = pQuery;
			s_LastCategory = s_Category;
			s_vEmojiMatches.clear();
			for(const auto &Entry : aEmojiCatalog)
				if((s_Category == 0 || Entry.m_Category == s_Category - 1) &&
					EmojiMatches(Entry, pQuery))
					s_vEmojiMatches.push_back(Entry.m_Index);
			s_EmojiScroll.Reset();
		}
		CScrollRegionParams EmojiScrollParams;
		EmojiScrollParams.m_ScrollUnit = 25.0f;
		EmojiScrollParams.m_ForceShowScrollbar = true;
		s_EmojiScroll.Begin(&View, &EmojiScrollParams);
		static CButtonContainer s_aEmojiPick[std::size(aEmojiCatalog)];
		const int Cols = std::max(5, static_cast<int>(View.w / 32.0f));
		const float CellSize = View.w / Cols;
		CUIRect Row;
		for(size_t i = 0; i < s_vEmojiMatches.size(); ++i)
		{
			if(i % Cols == 0)
				View.HSplitTop(CellSize, &Row, &View);
			CUIRect Cell;
			Row.VSplitLeft(CellSize, &Cell, &Row);
			Cell.Margin(2.0f, &Cell);
			if(!s_EmojiScroll.AddRect(Cell))
				continue;
			const bool Hover = pMenus->Ui()->MouseInside(&Cell);
			ReivStyle::DrawProfileButton(Cell, false, Hover, 5.0f, Hover ? 0.65f : 0.0f);
			CUIRect IconR;
			Cell.Margin(4.0f, &IconR);
			const int Index = s_vEmojiMatches[i];
			pMenus->DrawEmojiIcon(IconR, aEmojiCatalog[Index].m_pEmoji);
			if(pMenus->Ui()->DoButtonLogic(&s_aEmojiPick[Index], 0, &Cell, BUTTONFLAG_LEFT))
			{
				pMenus->m_MessengerInput.Insert(aEmojiCatalog[Index].m_pEmoji, pMenus->m_MessengerInput.GetCursorOffset());
				pMenus->Ui()->SetActiveItem(&pMenus->m_MessengerInput);
			}
		}
		s_EmojiScroll.End();
		return CUi::POPUP_KEEP_OPEN;
	}

	CUIRect PackTabs;
	View.HSplitTop(22.0f, &PackTabs, &View);
	static CButtonContainer s_aPackTabs[3];
	const char *apPackLabels[] = {Localize("All"), "Tee", Localize("Pet")};
	const float PackW = PackTabs.w / std::size(apPackLabels);
	g_MessengerPopup.m_StickerPackTab = std::clamp(g_MessengerPopup.m_StickerPackTab, 0, 2);
	for(int i = 0; i < static_cast<int>(std::size(apPackLabels)); ++i)
	{
		CUIRect Tab;
		PackTabs.VSplitLeft(PackW, &Tab, &PackTabs);
		Tab.Margin(1.5f, &Tab);
		const bool Selected = g_MessengerPopup.m_StickerPackTab == i;
		const bool Hover = pMenus->Ui()->MouseInside(&Tab);
		ReivStyle::DrawProfileButton(Tab, Selected, Hover, 6.0f, Selected || Hover ? 0.62f : 0.18f);
		pMenus->Ui()->DoLabel(&Tab, apPackLabels[i], 10.5f, TEXTALIGN_MC);
		if(pMenus->Ui()->DoButtonLogic(&s_aPackTabs[i], 0, &Tab, BUTTONFLAG_LEFT))
			g_MessengerPopup.m_StickerPackTab = i;
	}
	View.HSplitTop(6.0f, nullptr, &View);

	const auto DrawStickerItem = [&](const SSticker &Sticker, const CUIRect &Cell, float SizeScale) {
		const bool Hover = pMenus->Ui()->MouseInside(&Cell);
		if(Hover)
			ReivStyle::DrawProfileButton(Cell, false, true, 8.0f, 0.62f);
		const float RenderScale = SizeScale;
		if(Sticker.m_Pack == 1)
		{
			CTeeRenderInfo Info;
			Info.Apply(pMenus->GameClient()->m_Skins.Find(g_Config.m_ClPlayerSkin[0] ? g_Config.m_ClPlayerSkin : "default"));
			Info.ApplyColors(g_Config.m_ClPlayerUseCustomColor, g_Config.m_ClPlayerColorBody, g_Config.m_ClPlayerColorFeet);
			Info.m_Size = std::min(Cell.w, Cell.h) * 0.72f * RenderScale;
			pMenus->RenderTools()->RenderTee(CAnimState::GetIdle(), &Info, Sticker.m_Emote, Sticker.m_Look, Cell.Center());
		}
		else if(Sticker.m_Pack == 2)
		{
			CTeeRenderInfo Info;
			Info.Apply(pMenus->GameClient()->m_Skins.Find(g_Config.m_ClReivPetSkin[0] ? g_Config.m_ClReivPetSkin : "twinbop"));
			Info.ApplyColors(g_Config.m_ClReivPetCustomColor, g_Config.m_ClReivPetBodyColor, g_Config.m_ClReivPetFeetColor);
			Info.m_Size = std::min(Cell.w, Cell.h) * 0.68f * RenderScale;
			pMenus->RenderTools()->RenderTee(CAnimState::GetIdle(), &Info, Sticker.m_Emote, Sticker.m_Look, Cell.Center());
		}
		else
		{
			CUIRect IconR;
			Cell.Margin(8.0f, &IconR);
			pMenus->DrawEmojiIcon(IconR, Sticker.m_pEmoji);
		}
	};

	static CScrollRegion s_StickerScroll;
	static int s_PreviousPack = -1;
	if(s_PreviousPack != g_MessengerPopup.m_StickerPackTab)
	{
		s_PreviousPack = g_MessengerPopup.m_StickerPackTab;
		s_StickerScroll.Reset();
	}
	CScrollRegionParams StickerScrollParams;
	StickerScrollParams.m_ScrollUnit = 25.0f;
	StickerScrollParams.m_ForceShowScrollbar = true;
	s_StickerScroll.Begin(&View, &StickerScrollParams);
	static CButtonContainer s_aFreqBtns[6], s_aPackBtns[std::size(aStickers)];
	const int Cols = std::max(3, static_cast<int>(View.w / 62.0f));
	const float CellW = View.w / Cols;
	const float CellH = CellW;

	if(g_MessengerPopup.m_StickerPackTab == 0)
	{
		// Frequently used section (hidden when empty)
		std::vector<std::pair<const SSticker *, int>> vFreq;
		for(const auto &Entry : aStickers)
		{
			if(Entry.m_Pack == 0)
				continue;
			const auto It = pMenus->m_MessengerStickerUsage.find(Entry.m_pId);
			if(It != pMenus->m_MessengerStickerUsage.end() && It->second > 0)
				vFreq.emplace_back(&Entry, It->second);
		}
		std::sort(vFreq.begin(), vFreq.end(), [](const auto &A, const auto &B) { return A.second > B.second; });
		if(!vFreq.empty())
		{
			CUIRect SecHeader;
			View.HSplitTop(18.0f, &SecHeader, &View);
			if(s_StickerScroll.AddRect(SecHeader))
			{
				SLabelProperties SecProps;
				SecProps.SetColor(ReivStyle::MUTED);
				pMenus->Ui()->DoLabel(&SecHeader, Localize("Frequently used"), 10.0f, TEXTALIGN_ML, SecProps);
			}
			CUIRect Row;
			for(size_t i = 0; i < std::min<size_t>(vFreq.size(), 6); ++i)
			{
				if(i % Cols == 0)
					View.HSplitTop(CellH, &Row, &View);
				CUIRect Cell;
				Row.VSplitLeft(CellW, &Cell, &Row);
				Cell.Margin(2.0f, &Cell);
				if(!s_StickerScroll.AddRect(Cell))
					continue;
				DrawStickerItem(*vFreq[i].first, Cell, 1.0f);
				pMenus->Ui()->DoToolTip(&s_aFreqBtns[i], &Cell, Localize(vFreq[i].first->m_pLabel));
				if(pMenus->Ui()->DoButtonLogic(&s_aFreqBtns[i], 0, &Cell, BUTTONFLAG_LEFT))
				{
					pMenus->SendMessenger("sticker", vFreq[i].first->m_pId);
					s_StickerScroll.End();
					return CUi::POPUP_CLOSE_CURRENT;
				}
			}
			View.HSplitTop(6.0f, nullptr, &View);
		}

		// Packs: Reiv (0), Tee (1), Pet (2)
		const char *apNames[] = {"Reiv", "Tee", Localize("Pet")};
		for(int Pack = 1; Pack < 3; ++Pack)
		{
			CUIRect SecHeader;
			View.HSplitTop(18.0f, &SecHeader, &View);
			if(s_StickerScroll.AddRect(SecHeader))
			{
				SLabelProperties SecProps;
				SecProps.SetColor(ReivStyle::MUTED);
				pMenus->Ui()->DoLabel(&SecHeader, apNames[Pack], 10.0f, TEXTALIGN_ML, SecProps);
			}
			CUIRect Row;
			int PosInPack = 0;
			for(size_t i = 0; i < std::size(aStickers); ++i)
			{
				if(aStickers[i].m_Pack != Pack)
					continue;
				if(PosInPack % Cols == 0)
					View.HSplitTop(CellH, &Row, &View);
				++PosInPack;
				CUIRect Cell;
				Row.VSplitLeft(CellW, &Cell, &Row);
				Cell.Margin(2.0f, &Cell);
				if(!s_StickerScroll.AddRect(Cell))
					continue;
				DrawStickerItem(aStickers[i], Cell, 1.0f);
				pMenus->Ui()->DoToolTip(&s_aPackBtns[i], &Cell, Localize(aStickers[i].m_pLabel));
				if(pMenus->Ui()->DoButtonLogic(&s_aPackBtns[i], 0, &Cell, BUTTONFLAG_LEFT))
				{
					pMenus->SendMessenger("sticker", aStickers[i].m_pId);
					s_StickerScroll.End();
					return CUi::POPUP_CLOSE_CURRENT;
				}
			}
			View.HSplitTop(4.0f, nullptr, &View);
		}
	}
	else
	{
		const int TargetPack = g_MessengerPopup.m_StickerPackTab;
		CUIRect Row;
		int PosInPack = 0;
		for(size_t i = 0; i < std::size(aStickers); ++i)
		{
			if(aStickers[i].m_Pack != TargetPack)
				continue;
			if(PosInPack % Cols == 0)
				View.HSplitTop(CellH, &Row, &View);
			++PosInPack;
			CUIRect Cell;
			Row.VSplitLeft(CellW, &Cell, &Row);
			Cell.Margin(2.0f, &Cell);
			if(!s_StickerScroll.AddRect(Cell))
				continue;
			DrawStickerItem(aStickers[i], Cell, 1.0f);
			pMenus->Ui()->DoToolTip(&s_aPackBtns[i], &Cell, Localize(aStickers[i].m_pLabel));
			if(pMenus->Ui()->DoButtonLogic(&s_aPackBtns[i], 0, &Cell, BUTTONFLAG_LEFT))
			{
				pMenus->SendMessenger("sticker", aStickers[i].m_pId);
				s_StickerScroll.End();
				return CUi::POPUP_CLOSE_CURRENT;
			}
		}
	}
	s_StickerScroll.End();
	return CUi::POPUP_KEEP_OPEN;
}

void CMenus::RenderReivMessenger(CUIRect View)
{
	m_MessengerVisible = true;
	auto &Sync = GameClient()->m_LocalProfile.Sync();
	const int64_t Now = time_get();
	const float Frame = std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f);

	const auto Label = [&](const CUIRect &Rect, const char *pText, float Font, ColorRGBA Color = ReivStyle::TEXT, int Align = TEXTALIGN_ML) {
		SLabelProperties Props;
		Props.SetColor(Color);
		Props.m_MaxWidth = Rect.w;
		Props.m_EllipsisAtEnd = true;
		Ui()->DoLabel(&Rect, pText, Font, Align, Props);
	};

	CUIRect Sidebar, Main, Row;
	RenderReivCommunityLayout(View, true, Sidebar, Main);
	namespace Bay = ReivStyle::Bay;
	const bool Modern = g_Config.m_ClReivMenus;
	if(!Sync.CloudGhostAccount()[0])
	{
		if(Modern)
		{
			Main.HSplitTop(32, &Row, &Main);
			Label(Row, Localize("Chat"), 20, ReivStyle::TEXT, TEXTALIGN_ML);
		}
		Label(Main, Localize("Sign in to Reiv to use Messenger"), 15.0f, ReivStyle::MUTED, TEXTALIGN_MC);
		return;
	}

	CUIRect PrivacyBtn;
	Sidebar.HSplitBottom(Modern ? 34 : 24, &Sidebar, &PrivacyBtn);
	Sidebar.HSplitBottom(ReivStyle::GAP, &Sidebar, nullptr);
	static CButtonContainer s_Privacy;
	if(Modern ? Bay::Button(Ui(), Graphics(), &s_Privacy, PrivacyBtn, Localize("Settings"), m_MessengerPrivacyOpen ? Bay::ERole::Selected : Bay::ERole::Navigation, "\uF013") :
		    DoButton_Menu(&s_Privacy, Localize("Settings"), m_MessengerPrivacyOpen, &PrivacyBtn))
		m_MessengerPrivacyOpen = !m_MessengerPrivacyOpen;
	Sidebar.HSplitTop(Modern ? 30 : 24, &Row, &Sidebar);
	m_MessengerChatSearchInput.SetEmptyText(Localize("Search chats"));
	Ui()->DoEditBox(&m_MessengerChatSearchInput, &Row, 10.5f);
	Sidebar.HSplitTop(5.0f, nullptr, &Sidebar);

	// Build sorted dialog list: Global chat first, then active conversations sorted by newest, then remaining friends
	struct SDialogItem
	{
		std::string m_Id, m_Name, m_Preview, m_Time, m_Skin;
		int64_t m_Unread = 0, m_Newest = 0;
		int m_SkinBody = 0, m_SkinFeet = 0;
		bool m_Online = false, m_CustomColors = false, m_IsGlobal = false;
		std::string m_ActualName;
	};
	std::vector<SDialogItem> vDialogs;
	vDialogs.reserve(1 + m_vMessengerConversations.size());
	vDialogs.push_back({"global", Localize("Reiv global chat"), Localize("Public Reiv channel"), "", "", 0, 0, 0, 0, true, false, true});

	for(const auto &Conv : m_vMessengerConversations)
	{
		SDialogItem Item;
		Item.m_Id = Conv.m_Id;
		Item.m_ActualName = Conv.m_Name;
		Item.m_Name = Sync.FriendDisplayName(Conv.m_Id.c_str(), Conv.m_Name.c_str());
		if(Conv.m_Deleted)
			Item.m_Preview = Localize("Message deleted");
		else if(Conv.m_Kind == "sticker")
			Item.m_Preview = StickerPreviewText(Conv.m_Body);
		else if(Conv.m_Kind == "invite")
			Item.m_Preview = Localize("Server invite");
		else
			Item.m_Preview = Conv.m_Body;
		Item.m_Time = Conv.m_Time;
		Item.m_Unread = Conv.m_Unread;
		Item.m_Newest = Conv.m_Newest;
		Item.m_Online = Conv.m_Online;
		Item.m_Skin = Conv.m_Skin;
		Item.m_CustomColors = Conv.m_CustomSkinColors;
		Item.m_SkinBody = Conv.m_SkinBody;
		Item.m_SkinFeet = Conv.m_SkinFeet;
		const auto FriendIt = std::find_if(Sync.SocialPlayers().begin(), Sync.SocialPlayers().end(), [&](const auto &P) { return P.m_Id == Conv.m_Id; });
		if(FriendIt != Sync.SocialPlayers().end())
		{
			Item.m_Online = Item.m_Online || FriendIt->m_Online;
			if(Item.m_Skin.empty())
			{
				Item.m_Skin = FriendIt->m_Skin;
				Item.m_CustomColors = FriendIt->m_CustomSkinColors;
				Item.m_SkinBody = FriendIt->m_SkinBody;
				Item.m_SkinFeet = FriendIt->m_SkinFeet;
			}
		}
		vDialogs.push_back(std::move(Item));
	}
	for(const auto &Friend : Sync.SocialPlayers())
	{
		if(Friend.m_Relation == "friend" && std::none_of(m_vMessengerConversations.begin(), m_vMessengerConversations.end(), [&](const auto &C) { return C.m_Id == Friend.m_Id; }))
		{
			SDialogItem Item;
			Item.m_Id = Friend.m_Id;
			Item.m_ActualName = Friend.m_Name;
			Item.m_Name = Sync.FriendDisplayName(Friend.m_Id.c_str(), Friend.m_Name.c_str());
			Item.m_Preview = Friend.m_Online ? Localize("Online") : FormatLastSeen(Friend.m_LastSeen);
			Item.m_Online = Friend.m_Online;
			Item.m_Skin = Friend.m_Skin;
			Item.m_CustomColors = Friend.m_CustomSkinColors;
			Item.m_SkinBody = Friend.m_SkinBody;
			Item.m_SkinFeet = Friend.m_SkinFeet;
			vDialogs.push_back(std::move(Item));
		}
	}

	m_MessengerListScroll.Begin(&Sidebar);
	static CButtonContainer s_aConversationButtons[256];
	static float s_aDialogUnreadAnim[256]{};
	for(size_t Index = 0; Index < std::min(vDialogs.size(), std::size(s_aConversationButtons)); ++Index)
	{
		const auto &Dialog = vDialogs[Index];
		const char *pQuery = m_MessengerChatSearchInput.GetString();
		if(*pQuery && !Dialog.m_IsGlobal && !str_utf8_find_nocase(Dialog.m_Name.c_str(), pQuery) &&
			!str_utf8_find_nocase(Dialog.m_ActualName.c_str(), pQuery))
			continue;
		auto &Button = s_aConversationButtons[Index];
		Sidebar.HSplitTop(Modern ? 52 : 44, &Row, &Sidebar);
		Sidebar.HSplitTop(4.0f, nullptr, &Sidebar);
		if(!m_MessengerListScroll.AddRect(Row))
			continue;

		const bool Active = Dialog.m_Id == m_MessengerPeer;
		const bool Hover = Ui()->MouseInside(&Row);
		if(Modern)
			Row.Draw(Active ? ColorRGBA(0x29404F) : ColorRGBA(1, 1, 1, Hover ? 0.06f : 0.0f), IGraphics::CORNER_ALL, Bay::Small);
		else
			ReivStyle::DrawProfileButton(Row, Active, Hover, 6.0f);

		CUIRect Inner;
		Row.Margin(5.0f, &Inner);
		CUIRect AvatarRect, BodyRect, TopLine, BottomLine, TimeRect;
		Inner.VSplitLeft(34.0f, &AvatarRect, &BodyRect);
		BodyRect.VSplitLeft(6.0f, nullptr, &BodyRect);

		if(Dialog.m_IsGlobal)
		{
			AvatarRect.Draw(ReivStyle::SELECTION.WithAlpha(0.32f), IGraphics::CORNER_ALL, 17.0f);
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			Label(AvatarRect, "\uF0AC", 14.0f, ReivStyle::MINT, TEXTALIGN_MC);
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		}
		else
		{
			CTeeRenderInfo TeeInfo;
			TeeInfo.Apply(GameClient()->m_Skins.Find(Dialog.m_Skin.empty() ? "default" : Dialog.m_Skin.c_str()));
			TeeInfo.ApplyColors(Dialog.m_CustomColors, Dialog.m_SkinBody, Dialog.m_SkinFeet);
			TeeInfo.m_Size = 30.0f;
			RenderTools()->RenderTee(CAnimState::GetIdle(), &TeeInfo, EMOTE_NORMAL, vec2(1.0f, 0.0f), AvatarRect.Center() + vec2(0.0f, 2.0f));
			if(Dialog.m_Online)
			{
				const CUIRect Dot{AvatarRect.x + AvatarRect.w - 9.0f, AvatarRect.y + AvatarRect.h - 9.0f, 8.0f, 8.0f};
				Dot.Draw(ReivStyle::SURFACE, IGraphics::CORNER_ALL, 4.0f);
				CUIRect DotInner;
				Dot.Margin(1.5f, &DotInner);
				DotInner.Draw(ReivStyle::MINT, IGraphics::CORNER_ALL, 2.5f);
			}
		}

		BodyRect.HSplitTop(17.0f, &TopLine, &BottomLine);
		if(!Dialog.m_Time.empty())
		{
			TopLine.VSplitRight(36.0f, &TopLine, &TimeRect);
			Label(TimeRect, Dialog.m_Time.c_str(), 8.5f, ReivStyle::MUTED, TEXTALIGN_MR);
		}
		Label(TopLine, Dialog.m_Name.c_str(), 11.0f, Active ? ReivStyle::TEXT : ReivStyle::TEXT);

		CUIRect PreviewRect = BottomLine;
		if(Dialog.m_Unread > 0 || s_aDialogUnreadAnim[Index] >= 0.02f)
		{
			PreviewRect.VSplitRight(26.0f * std::max(0.0f, s_aDialogUnreadAnim[Index]), &PreviewRect, nullptr);
			RenderNotificationBadge(BottomLine, static_cast<int>(Dialog.m_Unread), s_aDialogUnreadAnim[Index], 0.82f, 1.0f);
		}
		Label(PreviewRect, Dialog.m_Preview.c_str(), 9.5f, ReivStyle::MUTED);

		const int Click = Ui()->DoButtonLogic(&Button, 0, &Row, BUTTONFLAG_LEFT | BUTTONFLAG_RIGHT);
		if(Click == 1)
		{
			m_MessengerPrivacyOpen = false;
			SelectMessengerPeer(Dialog.m_Id, Dialog.m_Name);
		}
		else if(Click == 2 && !Dialog.m_IsGlobal)
		{
			g_MessengerPopup.m_PeerId = Dialog.m_Id;
			g_MessengerPopup.m_PeerName = Dialog.m_Name;
			g_MessengerPopup.m_PeerBlocked = (Dialog.m_Id == m_MessengerPeer) ? m_MessengerBlocked : false;
			SPopupMenuProperties Props;
			Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
			Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
			Ui()->DoPopupMenu(&s_UserContextPopupId, Ui()->MouseX(), Ui()->MouseY(), 175.0f, 92.0f, this, PopupUserContext, Props);
		}
	}
	m_MessengerListScroll.End();

	// Right Area: Privacy settings OR Empty state OR Active Conversation
	if(m_MessengerPrivacyOpen)
	{
		static CButtonContainer s_Translate;
		Main.HSplitTop(26.0f, &Row, &Main);
		Label(Row, Localize("Chat settings"), 15.0f);
		Main.HSplitTop(24.0f, &Row, &Main);
		if(DoButton_CheckBox(&s_Translate, Localize("Translate private messages via Reiv"), g_Config.m_ClReivMessengerTranslate, &Row))
		{
			g_Config.m_ClReivMessengerTranslate ^= 1;
			ConfigManager()->Save();
		}
		return;
	}

	if(m_MessengerPeer.empty())
	{
		Label(Main, Localize("Select a conversation to start messaging"), 13.0f, ReivStyle::MUTED, TEXTALIGN_MC);
		return;
	}

	const bool Global = MessengerIsGlobal();

	// Top Header Bar
	CUIRect Header;
	Main.HSplitTop(40.0f, &Header, &Main);
	CUIRect HeaderAvatar, HeaderInfo, HeaderName, HeaderStatus, HeaderActions, SearchBtn, MoreBtn;
	Header.VSplitLeft(36.0f, &HeaderAvatar, &HeaderInfo);
	HeaderInfo.VSplitLeft(8.0f, nullptr, &HeaderInfo);

	m_MessengerSearchAnim = UiAnimation::Visibility(m_MessengerSearchAnim, m_MessengerSearchOpen, Frame);
	const float SearchExpandedW = std::min(220.0f, Main.w * 0.45f) * m_MessengerSearchAnim;
	HeaderInfo.VSplitRight(28.0f + 28.0f + SearchExpandedW + 8.0f, &HeaderInfo, &HeaderActions);

	if(Global)
	{
		HeaderAvatar.Draw(ReivStyle::SELECTION.WithAlpha(0.30f), IGraphics::CORNER_ALL, 18.0f);
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		Label(HeaderAvatar, "\uF0AC", 15.0f, ReivStyle::MINT, TEXTALIGN_MC);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	}
	else
	{
		const auto FriendIt = std::find_if(Sync.SocialPlayers().begin(), Sync.SocialPlayers().end(), [&](const auto &P) { return P.m_Id == m_MessengerPeer; });
		const char *pSkin = (FriendIt != Sync.SocialPlayers().end() && !FriendIt->m_Skin.empty()) ? FriendIt->m_Skin.c_str() : "default";
		CTeeRenderInfo TeeInfo;
		TeeInfo.Apply(GameClient()->m_Skins.Find(pSkin));
		if(FriendIt != Sync.SocialPlayers().end())
			TeeInfo.ApplyColors(FriendIt->m_CustomSkinColors, FriendIt->m_SkinBody, FriendIt->m_SkinFeet);
		TeeInfo.m_Size = 32.0f;
		RenderTools()->RenderTee(CAnimState::GetIdle(), &TeeInfo, EMOTE_NORMAL, vec2(1.0f, 0.0f), HeaderAvatar.Center() + vec2(0.0f, 2.0f));
	}

	HeaderInfo.HSplitTop(20.0f, &HeaderName, &HeaderStatus);
	Label(HeaderName, m_MessengerPeerName.c_str(), 14.0f);
	if(!Global)
	{
		static CButtonContainer s_HeaderProfileClick, s_HeaderNameContext;
		const int HeaderClick = Ui()->DoButtonLogic(&s_HeaderProfileClick, 0, &HeaderAvatar, BUTTONFLAG_LEFT | BUTTONFLAG_RIGHT);
		if(HeaderClick == 1)
			OpenMessengerProfile(m_MessengerPeer.c_str(), m_MessengerPeerName.c_str());
		if(HeaderClick == 2 || Ui()->DoButtonLogic(&s_HeaderNameContext, 0, &HeaderName, BUTTONFLAG_RIGHT) == 2)
		{
			g_MessengerPopup.m_PeerId = m_MessengerPeer;
			g_MessengerPopup.m_PeerName = m_MessengerPeerName;
			g_MessengerPopup.m_PeerBlocked = m_MessengerBlocked;
			SPopupMenuProperties Props;
			Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
			Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
			Ui()->DoPopupMenu(&s_UserContextPopupId, Ui()->MouseX(), Ui()->MouseY(), 175.0f, 92.0f, this, PopupUserContext, Props);
		}
	}

	std::string StatusText;
	ColorRGBA StatusColor = ReivStyle::MUTED;
	if(Global)
		StatusText = Localize("Public channel");
	else if(m_MessengerTyping)
	{
		StatusText = Localize("Typing…");
		StatusColor = ReivStyle::MINT;
	}
	else if(m_MessengerPeerOnline)
	{
		StatusText = Localize("Online");
		StatusColor = ReivStyle::MINT;
	}
	else
		StatusText = FormatLastSeen(m_MessengerPeerLastSeen);
	if(m_pMessengerStatus && m_pMessengerStatus[0])
		StatusText = m_pMessengerStatus;
	Label(HeaderStatus, StatusText.c_str(), 10.0f, StatusColor);

	static CButtonContainer s_SearchToggle, s_SearchPrev, s_SearchNext, s_SearchClose, s_MoreActions;
	HeaderActions.HMargin(6.0f, &HeaderActions);
	HeaderActions.VSplitRight(26.0f, &HeaderActions, &MoreBtn);
	HeaderActions.VSplitRight(4.0f, &HeaderActions, nullptr);
	TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
	if(DoButton_Menu(&s_MoreActions, "\uF142", 0, &MoreBtn))
	{
		SPopupMenuProperties Props;
		Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
		Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
		Ui()->DoPopupMenu(&s_HeaderActionsPopupId, MoreBtn.x - 140.0f, MoreBtn.y + MoreBtn.h + 4.0f, 166.0f, Global ? 63.0f : 142.0f, this, PopupHeaderActions, Props);
	}
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);

	HeaderActions.VSplitRight(26.0f, &HeaderActions, &SearchBtn);
	if(!m_MessengerSearchOpen)
	{
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		if(DoButton_Menu(&s_SearchToggle, "\uF002", 0, &SearchBtn))
		{
			m_MessengerSearchOpen = true;
			m_MessengerSearchFocus = true;
		}
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	}
	else
	{
		if(DoButton_Menu(&s_SearchClose, "×", 0, &SearchBtn) || Ui()->ConsumeHotkey(CUi::HOTKEY_ESCAPE))
		{
			m_MessengerSearchOpen = false;
			m_MessengerSearchInput.Clear();
			m_MessengerSearch.clear();
			m_MessengerBefore = m_MessengerJump = 0;
			m_MessengerNextHistory = 0;
		}
		if(HeaderActions.w >= 40.0f)
		{
			CUIRect SearchBox = HeaderActions;
			SearchBox.VSplitRight(4.0f, &SearchBox, nullptr);
			m_MessengerSearchInput.SetEmptyText(Localize("Search…"));
			if(m_MessengerSearchFocus)
			{
				Ui()->SetActiveItem(&m_MessengerSearchInput);
				m_MessengerSearchFocus = false;
			}
			Ui()->DoEditBox(&m_MessengerSearchInput, &SearchBox, 10.5f);
			if(m_MessengerSearch != m_MessengerSearchInput.GetString())
			{
				m_MessengerSearch = m_MessengerSearchInput.GetString();
				m_MessengerSearchMatchIndex = 0;
				m_MessengerBefore = m_MessengerJump = 0;
				m_MessengerNextHistory = Now + time_freq() / 4;
			}
		}
	}

	// Collect search matches if search is active
	std::vector<int64_t> vSearchMatches;
	if(!m_MessengerSearch.empty())
	{
		for(const auto &Msg : m_vMessengerMessages)
		{
			if(!Msg.m_Deleted && Msg.m_Kind == "text" && str_utf8_find_nocase(Msg.m_Body.c_str(), m_MessengerSearch.c_str()))
				vSearchMatches.push_back(Msg.m_Id);
		}
	}
	if(m_MessengerSearchOpen && !m_MessengerSearch.empty())
	{
		CUIRect SearchNav;
		Main.HSplitTop(22.0f, &SearchNav, &Main);
		CUIRect PrevBtn, NextBtn;
		SearchNav.VSplitRight(24.0f, &SearchNav, &NextBtn);
		SearchNav.VSplitRight(24.0f, &SearchNav, &PrevBtn);
		char aMatchInfo[48];
		if(vSearchMatches.empty())
			str_copy(aMatchInfo, Localize("No matches"));
		else
		{
			m_MessengerSearchMatchIndex = std::clamp(m_MessengerSearchMatchIndex, 0, static_cast<int>(vSearchMatches.size()) - 1);
			str_format(aMatchInfo, sizeof(aMatchInfo), "%d / %d", m_MessengerSearchMatchIndex + 1, static_cast<int>(vSearchMatches.size()));
		}
		Label(SearchNav, aMatchInfo, 10.0f, ReivStyle::MUTED, TEXTALIGN_MR);
		if(!vSearchMatches.empty())
		{
			if(DoButton_Menu(&s_SearchPrev, "▲", 0, &PrevBtn))
			{
				m_MessengerSearchMatchIndex = (m_MessengerSearchMatchIndex - 1 + static_cast<int>(vSearchMatches.size())) % static_cast<int>(vSearchMatches.size());
				m_MessengerJump = vSearchMatches[m_MessengerSearchMatchIndex];
				m_MessengerHighlightId = m_MessengerJump;
				m_MessengerHighlightUntil = Now + 2 * time_freq();
			}
			if(DoButton_Menu(&s_SearchNext, "▼", 0, &NextBtn))
			{
				m_MessengerSearchMatchIndex = (m_MessengerSearchMatchIndex + 1) % static_cast<int>(vSearchMatches.size());
				m_MessengerJump = vSearchMatches[m_MessengerSearchMatchIndex];
				m_MessengerHighlightId = m_MessengerJump;
				m_MessengerHighlightUntil = Now + 2 * time_freq();
			}
		}
	}

	// Subtle divider under header
	CUIRect Divider;
	Main.HSplitTop(1.0f, &Divider, &Main);
	Divider.Draw(ReivStyle::TEXT.WithAlpha(0.08f), IGraphics::CORNER_NONE, 0.0f);
	Main.HSplitTop(4.0f, nullptr, &Main);

	// Bottom Input Container: [Sticker/Emoji Icon] [Input] [Send Icon]
	const char *pInputStr = m_MessengerInput.GetString();
	int InputNewlines = 0;
	for(const char *p = pInputStr; *p; ++p)
		if(*p == '\n')
			++InputNewlines;
	const float InputHeight = std::clamp(30.0f + InputNewlines * 14.0f, 30.0f, 72.0f);

	CUIRect InputContainer;
	Main.HSplitBottom(InputHeight, &Main, &InputContainer);
	InputContainer.Draw(ReivStyle::SURFACE_LIGHT.WithAlpha(0.92f), IGraphics::CORNER_ALL, 8.0f);
	CUIRect InputInner;
	InputContainer.Margin(4.0f, &InputInner);
	CUIRect StickerIconBtn, SendIconBtn, InputBoxRect;
	InputInner.VSplitLeft(26.0f, &StickerIconBtn, &InputBoxRect);
	InputBoxRect.VSplitLeft(4.0f, nullptr, &InputBoxRect);
	InputBoxRect.VSplitRight(28.0f, &InputBoxRect, &SendIconBtn);
	InputBoxRect.VSplitRight(4.0f, &InputBoxRect, nullptr);

	static CButtonContainer s_StickerEmojiBtn, s_SendBtn, s_CancelBanner;
	TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
	if(DoButton_Menu(&s_StickerEmojiBtn, "\uF118", Ui()->IsPopupOpen(&s_StickerPanelPopupId), &StickerIconBtn))
	{
		SPopupMenuProperties Props;
		Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
		Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
		const float PanelW = std::min(Main.w, 300.0f);
		const float PanelH = std::min(Main.h, 280.0f);
		Ui()->DoPopupMenu(&s_StickerPanelPopupId, InputContainer.x, InputContainer.y - PanelH - 6.0f, PanelW, PanelH, this, PopupStickerEmojiPanel, Props);
	}
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	Ui()->DoToolTip(&s_StickerEmojiBtn, &StickerIconBtn, Localize("Emojis & Stickers"));

	m_MessengerInput.SetEmptyText(m_MessengerBlocked ? Localize("Conversation blocked") :
				      m_MessengerEditId  ? Localize("Edit message…") :
							   Localize("Write a message…"));
	const std::string Previous = m_MessengerInput.GetString();
	if(!m_MessengerBlocked)
	{
		constexpr float FontSize = 11.5f;
		struct SInputEmoji
		{
			int m_Offset;
			int m_Length;
			const char *m_pEmoji;
		};
		static std::string s_EmojiDraft;
		static std::vector<SInputEmoji> s_vInputEmoji;
		if(s_EmojiDraft != Previous)
		{
			s_EmojiDraft = Previous;
			s_vInputEmoji.clear();
			for(size_t Offset = 0; Offset < Previous.size(); ++Offset)
			{
				if(static_cast<unsigned char>(Previous[Offset]) < 0xC0)
					continue;
				const char *pBest = nullptr;
				size_t Length = 0;
				const std::string_view Tail = std::string_view(Previous).substr(Offset);
				for(const auto &Entry : aEmojiCatalog)
				{
					const std::string_view Emoji(Entry.m_pEmoji);
					if(Emoji.size() > Length && Tail.starts_with(Emoji))
					{
						pBest = Entry.m_pEmoji;
						Length = Emoji.size();
					}
				}
				if(pBest)
				{
					s_vInputEmoji.push_back({static_cast<int>(Offset), static_cast<int>(Length), pBest});
					Offset += Length - 1;
				}
			}
		}
		const bool DrawEmoji = !Input()->HasComposition() && Previous.find('\n') == std::string::npos;
		std::vector<STextColorSplit> vColors;
		if(DrawEmoji)
			for(const auto &Emoji : s_vInputEmoji)
				vColors.emplace_back(Emoji.m_Offset, Emoji.m_Length, ColorRGBA(1, 1, 1, 0));
		const float Scroll = m_MessengerInput.GetScrollOffset();
		Ui()->DoEditBox(&m_MessengerInput, &InputBoxRect, FontSize, IGraphics::CORNER_ALL, vColors);
		if(DrawEmoji && !s_vInputEmoji.empty())
		{
			Ui()->ClipEnable(&InputBoxRect);
			for(const auto &Emoji : s_vInputEmoji)
			{
				const float Start = Emoji.m_Offset > 0 ? TextRender()->TextWidth(FontSize, Previous.c_str(), Emoji.m_Offset) : 0.0f;
				const float End = TextRender()->TextWidth(FontSize, Previous.c_str(), Emoji.m_Offset + Emoji.m_Length);
				const float X = InputBoxRect.x + 2.0f - Scroll + (Start + End) * 0.5f;
				DrawEmojiIcon({X - FontSize * 0.5f, InputBoxRect.Center().y - FontSize * 0.5f, FontSize, FontSize}, Emoji.m_pEmoji);
			}
			Ui()->ClipDisable();
		}
	}

	const bool HasText = *str_utf8_skip_whitespaces(m_MessengerInput.GetString()) != '\0';
	const bool CanSend = !m_MessengerBlocked && HasText && !m_pMessengerWrite;
	TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
	const bool SendClicked = DoButton_Menu(&s_SendBtn, m_MessengerEditId ? "\uF00C" : "\uF1D8", 0, &SendIconBtn,
		BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_ALL, 6.0f, 0.0f,
		CanSend ? ReivStyle::SELECTION.WithAlpha(0.88f) : ReivStyle::SURFACE.WithAlpha(0.35f));
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);

	bool EnterSubmit = false;
	if(m_MessengerInput.IsActive() && Ui()->ConsumeHotkey(CUi::HOTKEY_ENTER))
	{
		if(Input()->ShiftIsPressed())
			m_MessengerInput.Insert("\n", m_MessengerInput.GetCursorOffset());
		else
			EnterSubmit = true;
	}
	if((SendClicked || EnterSubmit) && CanSend)
	{
		if(m_MessengerEditId)
			EditMessengerMessage(m_MessengerEditId, m_MessengerInput.GetString());
		else
			SendMessenger("text", m_MessengerInput.GetString());
	}
	if(!Global && m_MessengerInput.GetString()[0] && Previous != m_MessengerInput.GetString() && Now >= m_MessengerNextTyping)
	{
		const std::string Body = "{}";
		if(RequestMessenger(EMessengerRequest::TYPING, "/" + m_MessengerPeer + "/typing", &Body))
			m_MessengerNextTyping = Now + 4 * time_freq();
	}

	// Reply or Edit Banner above input
	if(m_MessengerReply || m_MessengerEditId)
	{
		CUIRect Banner, CancelBtn;
		Main.HSplitBottom(24.0f, &Main, &Banner);
		Main.HSplitBottom(4.0f, &Main, nullptr);
		Banner.Draw(ReivStyle::SURFACE_LIGHT.WithAlpha(0.75f), IGraphics::CORNER_ALL, 5.0f);
		CUIRect Accent;
		Banner.VSplitLeft(3.0f, &Accent, &Banner);
		Accent.Draw(m_MessengerEditId ? ReivStyle::BLUE : ReivStyle::MINT, IGraphics::CORNER_L, 5.0f);
		Banner.VSplitRight(22.0f, &Banner, &CancelBtn);
		Banner.VMargin(6.0f, &Banner);
		if(m_MessengerEditId)
		{
			Label(Banner, Localize("Editing message"), 10.5f, ReivStyle::BLUE);
			if(DoButton_Menu(&s_CancelBanner, "×", 0, &CancelBtn))
			{
				m_MessengerEditId = 0;
				m_MessengerInput.Clear();
			}
		}
		else
		{
			const auto Quoted = std::find_if(m_vMessengerMessages.begin(), m_vMessengerMessages.end(), [&](const auto &M) { return M.m_Id == m_MessengerReply; });
			const char *pAuthor = Quoted != m_vMessengerMessages.end() ?
						      (Quoted->m_Mine ? Localize("You") : (Quoted->m_Author.empty() ? m_MessengerPeerName.c_str() : Quoted->m_Author.c_str())) :
						      m_MessengerPeerName.c_str();
			const std::string Snippet = Quoted == m_vMessengerMessages.end() ? Localize("Original message") :
						    Quoted->m_Kind == "sticker"          ? StickerPreviewText(Quoted->m_Body) :
											   Quoted->m_Body;
			const std::string Caption = std::string(pAuthor) + ": " + Snippet;
			Label(Banner, Caption.c_str(), 10.5f, ReivStyle::MINT);
			if(DoButton_Menu(&s_CancelBanner, "×", 0, &CancelBtn))
				m_MessengerReply = 0;
		}
	}

	// History pagination bar (only when older history is available or currently viewing older)
	static CButtonContainer s_Older, s_Latest, s_JumpBottom;
	if(m_vMessengerMessages.size() == 50 || m_MessengerBefore > 0)
	{
		CUIRect HistRow, OlderBtn, LatestBtn;
		Main.HSplitTop(20.0f, &HistRow, &Main);
		HistRow.VSplitLeft(86.0f, &OlderBtn, &HistRow);
		HistRow.VSplitRight(86.0f, &HistRow, &LatestBtn);
		if(m_vMessengerMessages.size() == 50 && DoButton_Menu(&s_Older, Localize("Load older"), 0, &OlderBtn))
		{
			m_MessengerBefore = m_vMessengerMessages.front().m_Id;
			m_MessengerJump = 0;
			m_MessengerPreserveScroll = true;
			m_MessengerNextHistory = 0;
		}
		if(m_MessengerBefore > 0 && DoButton_Menu(&s_Latest, Localize("Latest"), 0, &LatestBtn))
		{
			m_MessengerBefore = m_MessengerNextHistory = m_MessengerJump = 0;
			m_MessengerScrollEnd = true;
		}
	}

	Main.HSplitTop(4.0f, nullptr, &Main);
	Main.HSplitBottom(4.0f, &Main, nullptr);
	const CUIRect ChatViewport = Main;

	// Message Scroll Region
	m_MessengerScroll.Begin(&Main);
	struct SMessageUi
	{
		CButtonContainer m_Bubble, m_Quote, m_Join, m_Avatar;
		CButtonContainer m_aReaction[12];
		UiAnimation::CFloat m_ReactionRow;
		std::string m_EmojiText;
		std::vector<std::pair<size_t, int>> m_vEmoji;
		bool m_EmojiOnly = false;
	};
	static SMessageUi s_aMessages[200];
	std::string LastDate;

	const auto FindMessage = [&](int64_t Id) {
		return std::find_if(m_vMessengerMessages.begin(), m_vMessengerMessages.end(), [Id](const auto &M) { return M.m_Id == Id; });
	};
	const auto AuthorName = [&](const SMessengerMessage &M) -> const char * {
		return M.m_Mine ? Localize("You") : (M.m_Author.empty() ? m_MessengerPeerName.c_str() : M.m_Author.c_str());
	};

	for(size_t Index = 0; Index < std::min(m_vMessengerMessages.size(), std::size(s_aMessages)); ++Index)
	{
		const auto &Msg = m_vMessengerMessages[Index];
		auto &Buttons = s_aMessages[Index];

		char aTime[16], aDate[16];
		FormatTimestamp(Msg.m_Time, aTime, sizeof(aTime), aDate, sizeof(aDate));
		if(aDate[0] && LastDate != aDate)
		{
			LastDate = aDate;
			CUIRect DateRow;
			Main.HSplitTop(20.0f, &DateRow, &Main);
			if(m_MessengerScroll.AddRect(DateRow))
			{
				const float DateW = std::min(DateRow.w - 20.0f, TextRender()->TextWidth(9.5f, aDate) + 18.0f);
				const CUIRect Pill{DateRow.Center().x - DateW * 0.5f, DateRow.y + 2.0f, DateW, 16.0f};
				Pill.Draw(ReivStyle::SURFACE_LIGHT.WithAlpha(0.75f), IGraphics::CORNER_ALL, 8.0f);
				Label(Pill, aDate, 9.5f, ReivStyle::MUTED, TEXTALIGN_MC);
			}
			Main.HSplitTop(4.0f, nullptr, &Main);
		}

		const std::string &CurrentAuthorKey = Msg.m_AuthorId.empty() ? Msg.m_Author : Msg.m_AuthorId;
		const bool Grouped = Index > 0 && SameAuthorSeries(m_vMessengerMessages[Index - 1].m_Mine,
							  m_vMessengerMessages[Index - 1].m_AuthorId.empty() ? m_vMessengerMessages[Index - 1].m_Author : m_vMessengerMessages[Index - 1].m_AuthorId,
							  m_vMessengerMessages[Index - 1].m_Time, Msg.m_Mine, CurrentAuthorKey, Msg.m_Time, Global);
		const bool GroupedAfter = Index + 1 < m_vMessengerMessages.size() && SameAuthorSeries(Msg.m_Mine, CurrentAuthorKey, Msg.m_Time,
											     m_vMessengerMessages[Index + 1].m_Mine,
											     m_vMessengerMessages[Index + 1].m_AuthorId.empty() ? m_vMessengerMessages[Index + 1].m_Author : m_vMessengerMessages[Index + 1].m_AuthorId,
											     m_vMessengerMessages[Index + 1].m_Time, Global);
		const bool ShowAvatar = !GroupedAfter;
		const bool Sticker = Msg.m_Kind == "sticker" && !Msg.m_Deleted;
		const bool Invite = Msg.m_Kind == "invite" && !Msg.m_Deleted;
		const auto Translation = m_MessengerTranslations.find(Msg.m_Id);
		const bool Translated = g_Config.m_ClReivMessengerTranslate && !Msg.m_Deleted &&
					Translation != m_MessengerTranslations.end() && !Translation->second.empty() && Translation->second != Msg.m_Body;
		const std::string Display = Msg.m_Deleted ? std::string(Localize("Message deleted")) : (Translated ? Translation->second : Msg.m_Body);
		if(Buttons.m_EmojiText != Display)
		{
			Buttons.m_EmojiText = Display;
			Buttons.m_vEmoji.clear();
			Buttons.m_EmojiOnly = true;
			for(size_t Offset = 0; Offset < Display.size();)
			{
				const unsigned char Ch = Display[Offset];
				bool Matched = false;
				if(Ch >= 0xC0)
				{
					for(size_t Length = std::min<size_t>(48, Display.size() - Offset); Length > 0; --Length)
					{
						const int Index = EmojiIndex(std::string_view(Display).substr(Offset, Length));
						if(Index < 0)
							continue;
						Buttons.m_vEmoji.emplace_back(Offset, Index);
						Offset += Length;
						Matched = true;
						break;
					}
				}
				if(!Matched)
				{
					Buttons.m_EmojiOnly &= Ch == ' ' || Ch == '\t' || Ch == '\n' || Ch == '\r';
					++Offset;
				}
			}
		}
		const size_t EmojiCount = Buttons.m_vEmoji.size();
		const bool StandaloneEmoji = Msg.m_Kind == "text" && !Msg.m_Deleted && Buttons.m_EmojiOnly && EmojiCount > 0;

		// Group unique reactions on this message
		struct SReactionGroup
		{
			std::string m_Emoji;
			int m_Count = 0;
			bool m_Mine = false;
			char m_aCount[12]{};
			float m_Width = 0.0f;
		};
		std::vector<SReactionGroup> vReactionGroups;
		for(const auto &Reaction : Msg.m_vReactions)
		{
			const auto &Emoji = Reaction.m_Emoji;
			auto It = std::find_if(vReactionGroups.begin(), vReactionGroups.end(), [&](const auto &G) { return G.m_Emoji == Emoji; });
			if(It == vReactionGroups.end())
			{
				vReactionGroups.push_back({Emoji});
				It = vReactionGroups.end() - 1;
			}
			++It->m_Count;
			It->m_Mine |= Reaction.m_AccountId == Sync.PublicId();
		}

		const float MaxBubbleW = std::max(72.0f, std::min(Main.w - 38.0f, Main.w * 0.68f));
		constexpr float TextFont = 11.5f;
		constexpr float FooterFont = 8.5f;
		constexpr float Inset = 8.0f;
		constexpr float FooterGap = 5.0f;
		constexpr float FooterRowH = 18.0f;
		constexpr float ReactionGap = 3.0f;
		const bool Media = Sticker || StandaloneEmoji;
		const float EmojiSide = EmojiCount <= 5 ? 54.0f - 7.5f * (static_cast<float>(EmojiCount) - 1.0f) : TextFont;
		constexpr float EmojiGap = 3.0f;
		const int EmojiColumns = std::max(1, std::min(static_cast<int>(EmojiCount), static_cast<int>((MaxBubbleW - 8.0f) / (EmojiSide + EmojiGap))));
		const int EmojiRows = (static_cast<int>(EmojiCount) + EmojiColumns - 1) / EmojiColumns;
		const auto LayoutInlineEmoji = [&](float Available, const CUIRect *pDraw) {
			float X = 0.0f, Y = 0.0f;
			constexpr float EmojiSize = TextFont + 2.0f;
			constexpr float EmojiInset = 1.5f;
			constexpr float RowHeight = EmojiSize + 2.0f;
			const auto Add = [&](std::string_view Token, int Emoji) {
				const float Width = Emoji >= 0 ? EmojiSize + 2.0f * EmojiInset : TextRender()->TextWidth(TextFont, Token.data(), static_cast<int>(Token.size()));
				if(X > 0.0f && X + Width > Available)
				{
					X = 0.0f;
					Y += RowHeight;
				}
				if(pDraw)
				{
					if(Emoji >= 0)
						DrawEmojiIcon({pDraw->x + X + EmojiInset, pDraw->y + Y + (RowHeight - EmojiSize) * 0.5f, EmojiSize, EmojiSize}, aEmojiCatalog[Emoji].m_pEmoji);
					else if(!Token.empty() && Token.front() != ' ')
						TextRender()->Text(pDraw->x + X, pDraw->y + Y + (RowHeight - TextFont) * 0.5f, TextFont, std::string(Token).c_str());
				}
				X += Width;
			};
			size_t Offset = 0, NextEmoji = 0;
			while(Offset < Display.size())
			{
				if(NextEmoji < EmojiCount && Buttons.m_vEmoji[NextEmoji].first == Offset)
				{
					const int Emoji = Buttons.m_vEmoji[NextEmoji++].second;
					Add({}, Emoji);
					Offset += str_length(aEmojiCatalog[Emoji].m_pEmoji);
					continue;
				}
				if(Display[Offset] == '\n')
				{
					X = 0.0f;
					Y += RowHeight;
					++Offset;
					continue;
				}
				size_t End = Offset + 1;
				const size_t Limit = NextEmoji < EmojiCount ? Buttons.m_vEmoji[NextEmoji].first : Display.size();
				if(Display[Offset] != ' ')
					while(End < Limit && Display[End] != ' ' && Display[End] != '\n')
						++End;
				Add(std::string_view(Display).substr(Offset, End - Offset), -1);
				Offset = End;
			}
			return Y + RowHeight;
		};
		const bool ShowAuthor = Global && !Msg.m_Mine && !Grouped;
		const float ForwardH = !Msg.m_ForwardedAuthor.empty() && !Msg.m_Deleted ? 15.0f : 0.0f;
		const float ReplyH = Msg.m_Reply && !Msg.m_Deleted ? 31.0f : 0.0f;
		const float AuthorH = ShowAuthor ? 15.0f : 0.0f;

		std::string FooterText;
		if(Translated)
			FooterText += std::string(Localize("Translated")) + " · ";
		if(Msg.m_Edited && !Msg.m_Deleted)
			FooterText += std::string(Localize("edited")) + " ";
		char aMessageTime[8], aMessageDate[16];
		FormatTimestamp(Msg.m_Time, aMessageTime, sizeof(aMessageTime), aMessageDate, sizeof(aMessageDate));
		FooterText += aMessageTime[0] ? aMessageTime : "--:--";
		if(Msg.m_Mine && !Global)
			FooterText += Msg.m_Failed ? " !" : Msg.m_Read ? " ✓✓" :
									 " ✓";
		const float MetaFooterW = Media ? 0.0f : TextRender()->TextWidth(FooterFont, FooterText.c_str()) + 1.0f;

		const size_t ReactionCount = std::min(vReactionGroups.size(), std::size(Buttons.m_aReaction));
		float ReactionContentW = 0.0f;
		for(size_t R = 0; R < ReactionCount; ++R)
		{
			auto &Group = vReactionGroups[R];
			str_format(Group.m_aCount, sizeof(Group.m_aCount), "%d", Group.m_Count);
			Group.m_Width = 24.0f + TextRender()->TextWidth(9.5f, Group.m_aCount);
			ReactionContentW += Group.m_Width + (R > 0 ? ReactionGap : 0.0f);
		}
		const float ReactionProgress = Buttons.m_ReactionRow.Update(time_get_nanoseconds(), ReactionCount ? 1.0f : 0.0f, std::chrono::milliseconds(150));

		float NaturalW;
		float ContentH;
		bool InlineFooter = false;
		if(Media)
		{
			NaturalW = Sticker ? 92.0f : EmojiColumns * (EmojiSide + EmojiGap) + 7.0f;
			ContentH = Sticker ? 74.0f : EmojiRows * (EmojiSide + EmojiGap) + 5.0f;
		}
		else if(Invite)
		{
			NaturalW = std::max(132.0f, TextRender()->TextWidth(9.5f, Localize("Server invite")) + 52.0f);
			ContentH = 29.0f;
		}
		else
		{
			const float TextW = TextRender()->TextWidth(TextFont, Display.c_str()) + 1.0f;
			const float QuoteW = ReplyH > 0.0f && !Msg.m_Quote.empty() ?
						     TextRender()->TextWidth(8.5f, Msg.m_Quote.c_str()) + TextRender()->TextWidth(8.5f, Msg.m_QuoteAuthor.c_str()) + 28.0f :
						     0.0f;
			const float HeaderW = ShowAuthor ? TextRender()->TextWidth(10.0f, AuthorName(Msg)) + 20.0f : 0.0f;
			NaturalW = std::max({TextW + 2.0f * Inset, QuoteW, HeaderW, MetaFooterW + 2.0f * Inset});
			const float InlineW = TextW + MetaFooterW + FooterGap + 2.0f * Inset;
			InlineFooter = AuthorH == 0.0f && ForwardH == 0.0f && ReplyH == 0.0f &&
				       Display.find('\n') == std::string::npos && InlineW <= MaxBubbleW;
			if(InlineFooter)
				NaturalW = mix(std::max(NaturalW, InlineW), NaturalW, ReactionProgress);
			ContentH = 14.0f;
		}
		const float ReactionMinW = ReactionContentW + MetaFooterW + 2.0f * Inset + (Media ? 0.0f : FooterGap);
		const float BubbleW = std::clamp(std::max(NaturalW, ReactionMinW), Media ? 62.0f : 72.0f, MaxBubbleW);
		const float FooterH = InlineFooter || Media ? (FooterRowH + 2.0f) * ReactionProgress : FooterRowH + 2.0f;
		const float PaddingTop = Media ? 0.0f : InlineFooter ? 4.0f :
								       6.0f;
		const float PaddingBottom = Media ? 3.0f * ReactionProgress : 4.0f;

		if(!Media && !Invite && EmojiCount > 0)
			ContentH = LayoutInlineEmoji(BubbleW - 2.0f * Inset, nullptr);
		else if(!Media && !Invite && !InlineFooter)
		{
			STextSizeProperties TextSize;
			float TextHeight = 0.0f;
			TextSize.m_pHeight = &TextHeight;
			TextRender()->TextWidth(TextFont, Display.c_str(), -1, BubbleW - 2.0f * Inset, 0, TextSize);
			ContentH = std::max(14.0f, TextHeight + 2.0f);
		}
		const float TotalH = PaddingTop + AuthorH + ForwardH + ReplyH + ContentH + FooterH + PaddingBottom;

		CUIRect RowRect, Bubble;
		Main.HSplitTop(TotalH, &RowRect, &Main);
		Main.HSplitTop(GroupedAfter ? 1.5f : 8.0f, nullptr, &Main);
		if(Msg.m_Mine)
		{
			CUIRect MessageArea;
			RowRect.VSplitRight(36.0f, &MessageArea, nullptr);
			MessageArea.VSplitRight(BubbleW, nullptr, &Bubble);
		}
		else
		{
			RowRect.VSplitLeft(BubbleW + 36.0f, &Bubble, nullptr);
			Bubble.x += 36.0f;
			Bubble.w = BubbleW;
		}

		const bool Jump = Msg.m_Id == m_MessengerJump;
		const bool Draw = m_MessengerScroll.AddRect(Bubble, Jump);
		if(Draw && !Global && !Msg.m_Mine && !m_MessengerBefore && m_MessengerSearch.empty())
			m_MessengerVisibleThrough = std::max(m_MessengerVisibleThrough, Msg.m_Id);
		if(Jump)
		{
			m_MessengerJump = 0;
			m_MessengerScrollEnd = false;
		}
		if(Index + 1 == m_vMessengerMessages.size() && m_MessengerScrollEnd)
		{
			m_MessengerScroll.ScrollHere(CScrollRegion::SCROLLHERE_BOTTOM);
			m_MessengerScrollEnd = false;
			m_MessengerNewBelowCount = 0;
		}
		if(!Draw)
			continue;

		if(ShowAvatar)
		{
			const float AvatarX = Msg.m_Mine ? RowRect.x + RowRect.w - 17.0f : RowRect.x + 17.0f;
			const vec2 AvatarCenter(AvatarX, RowRect.y + RowRect.h - 13.0f);
			Graphics()->TextureClear();
			Graphics()->QuadsBegin();
			Graphics()->SetColor(ReivStyle::SURFACE_LIGHT.WithMultipliedAlpha(Ui()->m_DrawOpacity));
			Graphics()->DrawCircle(AvatarCenter.x, AvatarCenter.y, 13.0f, 32);
			Graphics()->QuadsEnd();
			CTeeRenderInfo Avatar;
			const char *pAvatarSkin = Msg.m_HasAppearance ? Msg.m_TeeSkin.c_str() : Msg.m_Mine && g_Config.m_ClPlayerSkin[0] ? g_Config.m_ClPlayerSkin :
																	   "default";
			Avatar.Apply(GameClient()->m_Skins.Find(pAvatarSkin));
			if(Msg.m_HasAppearance)
				Avatar.ApplyColors(Msg.m_TeeCustom, Msg.m_TeeBody, Msg.m_TeeFeet);
			else if(Msg.m_Mine)
				Avatar.ApplyColors(g_Config.m_ClPlayerUseCustomColor, g_Config.m_ClPlayerColorBody, g_Config.m_ClPlayerColorFeet);
			Avatar.m_Size = 24.0f;
			RenderTools()->RenderIdleTeeAtCenter(&Avatar, AvatarCenter, EMOTE_NORMAL, vec2(1.0f, 0.0f), Ui()->m_DrawOpacity);
			const std::string ProfileId = !Msg.m_AuthorId.empty() ? Msg.m_AuthorId : Msg.m_Mine ? Sync.PublicId() :
											 Global             ? "" :
													      m_MessengerPeer;
			if(!ProfileId.empty() && Ui()->MouseInsideClip())
			{
				const CUIRect AvatarHit{AvatarCenter.x - 14.0f, AvatarCenter.y - 14.0f, 28.0f, 28.0f};
				if(Ui()->DoButtonLogic(&Buttons.m_Avatar, 0, &AvatarHit, BUTTONFLAG_LEFT))
					OpenMessengerProfile(ProfileId.c_str(), AuthorName(Msg));
			}
		}

		// Auto-translate incoming private text messages when enabled
		if(g_Config.m_ClReivMessengerTranslate && !Global && !Sticker && !StandaloneEmoji && !Invite && !Msg.m_Deleted && !Msg.m_Mine &&
			Msg.m_Body.size() <= 1024 && Translation == m_MessengerTranslations.end() && !m_pMessengerTranslation &&
			Now >= m_MessengerNextTranslation && m_MessengerTranslationLanguage >= 0 &&
			m_MessengerTranslationLanguage < static_cast<int>(std::size(CChat::CHAT_TRANSLATION_LANGUAGES)))
		{
			CJsonStringWriter Writer;
			Writer.BeginObject();
			Attribute(Writer, "text", Msg.m_Body.c_str());
			Attribute(Writer, "target", CChat::CHAT_TRANSLATION_LANGUAGES[m_MessengerTranslationLanguage]);
			Writer.EndObject();
			const std::string Origin = CReivSync::ResolveOrigin(g_Config.m_ClReivApiUrl);
			m_pMessengerTranslation = HttpPostJson((Origin + "/v1/chat/translate").c_str(), Writer.GetOutputString().c_str());
			m_pMessengerTranslation->Sensitive();
			m_pMessengerTranslation->MaxResponseSize(16384);
			m_pMessengerTranslation->Timeout(CTimeout{1500, 26000, 0, 0});
			m_MessengerTranslationId = Msg.m_Id;
			m_MessengerNextTranslation = Now + 2 * time_freq();
			Http()->Run(m_pMessengerTranslation);
		}

		const CUIRect BubbleHit = Bubble;
		CUIRect Footer;

		const bool Highlighted = (Msg.m_Id == m_MessengerHighlightId && Now < m_MessengerHighlightUntil) ||
					 (!m_MessengerSearch.empty() && std::find(vSearchMatches.begin(), vSearchMatches.end(), Msg.m_Id) != vSearchMatches.end());

		if(!Media || ReactionProgress > 0.01f)
		{
			const ColorRGBA Bg = Highlighted ? ReivStyle::BLUE.WithAlpha(0.38f) :
					     Msg.m_Mine  ? ReivStyle::SELECTION.WithAlpha(0.24f) :
							   ReivStyle::SURFACE_LIGHT.WithAlpha(0.88f);
			int Corners = IGraphics::CORNER_ALL;
			if(ShowAvatar)
				Corners &= ~(Msg.m_Mine ? IGraphics::CORNER_BR : IGraphics::CORNER_BL);
			const float Radius = std::min((Grouped || GroupedAfter) ? 6.0f : 11.0f, Bubble.h * 0.5f);
			if(!StandaloneEmoji)
				Bubble.Draw(Bg, Corners, Radius);
			const float TailBottom = Bubble.y + Bubble.h;
			if(ShowAvatar && !StandaloneEmoji)
			{
				const float Side = Msg.m_Mine ? 1.0f : -1.0f;
				const float Edge = Msg.m_Mine ? Bubble.x + Bubble.w : Bubble.x;
				Graphics()->TextureClear();
				Graphics()->QuadsBegin();
				Graphics()->SetColor(Bg.WithMultipliedAlpha(Ui()->m_DrawOpacity));
				const IGraphics::CFreeformItem Tail(vec2(Edge, TailBottom - 8.0f), vec2(Edge + Side * 1.8f, TailBottom - 3.8f),
					vec2(Edge, TailBottom), vec2(Edge + Side * 6.0f, TailBottom - 0.8f));
				Graphics()->QuadsDrawFreeform(&Tail, 1);
				Graphics()->QuadsEnd();
			}

			Bubble.VMargin(Inset, &Bubble);
			Bubble.HSplitTop(PaddingTop, nullptr, &Bubble);
			Bubble.HSplitBottom(PaddingBottom, &Bubble, nullptr);

			if(FooterH > 0.0f)
			{
				CUIRect Row, Reactions;
				Bubble.HSplitBottom(FooterH, &Bubble, &Row);
				Row.HSplitBottom(std::min(Row.h, FooterRowH), nullptr, &Row);
				Row.VSplitRight(MetaFooterW, &Reactions, &Footer);
				if(!Media)
					Reactions.VSplitRight(FooterGap, &Reactions, nullptr);
				for(size_t R = 0; R < ReactionCount; ++R)
				{
					const auto &Group = vReactionGroups[R];
					if(Reactions.w + 0.01f < Group.m_Width || Reactions.h < 4.0f)
						break;
					CUIRect Pill;
					Reactions.VSplitLeft(Group.m_Width, &Pill, &Reactions);
					Reactions.VSplitLeft(ReactionGap, nullptr, &Reactions);
					const CUIRect Hit = Pill;
					const float Scale = 0.84f + 0.16f * ReactionProgress;
					CUIRect DrawPill;
					Pill.VMargin(Pill.w * (1.0f - Scale) * 0.5f, &DrawPill);
					DrawPill.HMargin(Pill.h * (1.0f - Scale) * 0.5f, &DrawPill);
					const bool Hover = Ui()->MouseInside(&Hit);
					DrawPill.Draw((Group.m_Mine ? ReivStyle::SELECTION : ReivStyle::SURFACE_LIGHT).WithAlpha((Hover ? 0.85f : 0.60f) * ReactionProgress),
						IGraphics::CORNER_ALL, std::min(7.0f, DrawPill.h * 0.5f));
					CUIRect EmojiR, NumR;
					DrawPill.VMargin(4.0f, &EmojiR);
					EmojiR.VSplitLeft(14.0f, &EmojiR, &NumR);
					EmojiR.HMargin(2.0f, &EmojiR);
					DrawEmojiIcon(EmojiR, Group.m_Emoji.c_str(), ReactionProgress);
					Label(NumR, Group.m_aCount, 9.5f, ReivStyle::TEXT.WithMultipliedAlpha(ReactionProgress), TEXTALIGN_MC);
					if(Ui()->DoButtonLogic(&Buttons.m_aReaction[R], 0, &Hit, BUTTONFLAG_LEFT) && !m_pMessengerWrite)
						ToggleMessengerReaction(Msg.m_Id, Group.m_Emoji.c_str());
				}
			}
		}
		else if(Highlighted)
		{
			Bubble.Draw(ReivStyle::BLUE.WithAlpha(0.22f), IGraphics::CORNER_ALL, 8.0f);
		}

		if(Ui()->MouseInside(&BubbleHit) && Ui()->MouseButtonClicked(1) && !Ui()->IsPopupOpen())
		{
			g_MessengerPopup.m_MessageId = Msg.m_Id;
			SPopupMenuProperties Props;
			Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.96f);
			Props.m_BorderColor = ReivStyle::TEXT.WithAlpha(0.14f);
			const int ActionCount = 2 + (Msg.m_Kind == "text" ? 1 : 0) + (Msg.m_Mine ? (Msg.m_Kind == "text" ? 2 : 1) : 0);
			const float PopH = Msg.m_Deleted ? 0.0f : 44.0f + 26.0f * ActionCount;
			if(PopH > 0.0f)
				Ui()->DoPopupMenu(&s_MsgContextPopupId, Ui()->MouseX(), Ui()->MouseY(), 196.0f, PopH, this, PopupMessageContext, Props);
		}

		if(ShowAuthor)
		{
			Bubble.HSplitTop(AuthorH, &Row, &Bubble);
			Label(Row, AuthorName(Msg), 10.0f, ReivStyle::MINT);
		}
		if(!Msg.m_ForwardedAuthor.empty() && !Msg.m_Deleted)
		{
			Bubble.HSplitTop(ForwardH, &Row, &Bubble);
			char aForwarded[112];
			str_format(aForwarded, sizeof(aForwarded), Localize("Forwarded from %s"), Msg.m_ForwardedAuthor.c_str());
			Label(Row, aForwarded, 9.5f, ReivStyle::BLUE);
		}
		if(Msg.m_Reply && !Msg.m_Deleted)
		{
			Bubble.HSplitTop(ReplyH, &Row, &Bubble);
			CUIRect QuotePanel, Bar, QuoteBody, AuthorLine, PreviewLine;
			Row.HSplitTop(25.0f, &QuotePanel, nullptr);
			QuotePanel.Draw(ReivStyle::SURFACE.WithAlpha(0.42f), IGraphics::CORNER_ALL, 4.0f);
			QuotePanel.VSplitLeft(2.0f, &Bar, &QuoteBody);
			Bar.Draw(ReivStyle::MINT, IGraphics::CORNER_L, 3.0f);
			QuoteBody.VMargin(5.0f, &QuoteBody);
			QuoteBody.HSplitTop(10.0f, &AuthorLine, &PreviewLine);
			const auto Original = FindMessage(Msg.m_Reply);
			std::string QuoteText;
			if(Original != m_vMessengerMessages.end())
				QuoteText = Original->m_Deleted ? Localize("Message deleted") :
								  std::string(AuthorName(*Original)) + ": " + (Original->m_Kind == "sticker" ? StickerPreviewText(Original->m_Body) : Original->m_Body);
			else if(Msg.m_QuoteDeleted)
				QuoteText = Localize("Message deleted");
			else if(!Msg.m_Quote.empty())
				QuoteText = Msg.m_QuoteAuthor + ": " + Msg.m_Quote;
			else
				QuoteText = Localize("Original message is unavailable");
			const auto Colon = QuoteText.find(": ");
			if(Colon != std::string::npos)
			{
				SLabelProperties AuthorProps;
				AuthorProps.m_MaxWidth = AuthorLine.w;
				AuthorProps.m_EllipsisAtEnd = true;
				AuthorProps.SetColor(ReivStyle::MINT);
				Ui()->DoLabel(&AuthorLine, QuoteText.substr(0, Colon).c_str(), 8.5f, TEXTALIGN_ML, AuthorProps);
				SLabelProperties PreviewProps;
				PreviewProps.m_MaxWidth = PreviewLine.w;
				PreviewProps.m_EllipsisAtEnd = true;
				PreviewProps.SetColor(ReivStyle::MUTED);
				Ui()->DoLabel(&PreviewLine, QuoteText.substr(Colon + 2).c_str(), 8.5f, TEXTALIGN_ML, PreviewProps);
			}
			else
				Label(PreviewLine, QuoteText.c_str(), 8.5f, ReivStyle::MUTED);
			if(Ui()->DoButtonLogic(&Buttons.m_Quote, 0, &QuotePanel, BUTTONFLAG_LEFT))
			{
				m_MessengerJump = Msg.m_Reply;
				m_MessengerHighlightId = Msg.m_Reply;
				m_MessengerHighlightUntil = Now + 2 * time_freq();
				m_MessengerScrollEnd = false;
				if(Original == m_vMessengerMessages.end())
				{
					m_MessengerSearch.clear();
					m_MessengerSearchInput.Clear();
					m_MessengerBefore = Msg.m_Reply + 1;
					m_MessengerNextHistory = 0;
				}
			}
		}

		CUIRect ContentRect;
		Bubble.HSplitTop(ContentH, &ContentRect, nullptr);
		if(InlineFooter)
		{
			CUIRect InlineMeta;
			ContentRect.VSplitRight(MetaFooterW, nullptr, &InlineMeta);
			if(FooterH > 0.0f)
				Footer.y = mix(InlineMeta.Center().y, Footer.Center().y, ReactionProgress) - InlineMeta.h * 0.5f;
			else
				Footer = InlineMeta;
			Footer.h = InlineMeta.h;
			ContentRect.VSplitRight((MetaFooterW + FooterGap) * (1.0f - ReactionProgress), &ContentRect, nullptr);
		}

		if(Sticker)
		{
			const auto *pSticker = FindSticker(Msg.m_Body);
			if(pSticker)
			{
				if(pSticker->m_Pack == 1)
				{
					CTeeRenderInfo Info;
					const char *pSkin = Msg.m_HasMeta && !Msg.m_TeeSkin.empty() ? Msg.m_TeeSkin.c_str() :
												      (Msg.m_Mine && g_Config.m_ClPlayerSkin[0] ? g_Config.m_ClPlayerSkin : "default");
					Info.Apply(GameClient()->m_Skins.Find(pSkin));
					if(Msg.m_HasMeta)
						Info.ApplyColors(Msg.m_TeeCustom, Msg.m_TeeBody, Msg.m_TeeFeet);
					else if(Msg.m_Mine)
						Info.ApplyColors(g_Config.m_ClPlayerUseCustomColor, g_Config.m_ClPlayerColorBody, g_Config.m_ClPlayerColorFeet);
					Info.m_Size = 62.0f;
					const float Bounce = pSticker->m_Animated ? 3.0f * std::sin(static_cast<float>(Now % (2 * time_freq())) * pi / time_freq()) : 0.0f;
					RenderTools()->RenderTee(CAnimState::GetIdle(), &Info, pSticker->m_Emote, pSticker->m_Look, ContentRect.Center() + vec2(0.0f, Bounce));
				}
				else if(pSticker->m_Pack == 2)
				{
					CTeeRenderInfo Info;
					const char *pSkin = Msg.m_HasMeta && !Msg.m_PetSkin.empty() ? Msg.m_PetSkin.c_str() :
												      (Msg.m_Mine && g_Config.m_ClReivPetSkin[0] ? g_Config.m_ClReivPetSkin : "twinbop");
					Info.Apply(GameClient()->m_Skins.Find(pSkin));
					if(Msg.m_HasMeta)
						Info.ApplyColors(Msg.m_PetCustom, Msg.m_PetBody, Msg.m_PetFeet);
					else if(Msg.m_Mine)
						Info.ApplyColors(g_Config.m_ClReivPetCustomColor, g_Config.m_ClReivPetBodyColor, g_Config.m_ClReivPetFeetColor);
					// Normalized sticker display area independent of ClReivPetSize
					Info.m_Size = 58.0f;
					const float Bounce = pSticker->m_Animated ? 3.0f * std::sin(static_cast<float>(Now % (2 * time_freq())) * pi / time_freq()) : 0.0f;
					RenderTools()->RenderTee(CAnimState::GetIdle(), &Info, pSticker->m_Emote, pSticker->m_Look, ContentRect.Center() + vec2(0.0f, Bounce));
				}
				else
				{
					CUIRect EmojiRect{ContentRect.Center().x - 28.0f, ContentRect.Center().y - 28.0f, 56.0f, 56.0f};
					DrawEmojiIcon(EmojiRect, pSticker->m_pEmoji);
				}
			}
			else
				Label(ContentRect, Localize("Sticker"), 11.0f, ReivStyle::MUTED, TEXTALIGN_MC);
		}
		else if(StandaloneEmoji)
		{
			for(size_t i = 0; i < EmojiCount; ++i)
			{
				const int Column = static_cast<int>(i % EmojiColumns);
				const int Row = static_cast<int>(i / EmojiColumns);
				const int InRow = std::min(EmojiColumns, static_cast<int>(EmojiCount) - Row * EmojiColumns);
				const float Width = InRow * EmojiSide + (InRow - 1) * EmojiGap;
				const float X = ContentRect.Center().x - Width * 0.5f + Column * (EmojiSide + EmojiGap);
				const float Y = ContentRect.y + 2.5f + Row * (EmojiSide + EmojiGap);
				DrawEmojiIcon({X, Y, EmojiSide, EmojiSide}, aEmojiCatalog[Buttons.m_vEmoji[i].second].m_pEmoji);
			}
		}
		else if(Invite)
		{
			CUIRect TextArea, Action, Heading, Address;
			ContentRect.VSplitRight(26.0f, &TextArea, &Action);
			TextArea.VSplitRight(5.0f, &TextArea, nullptr);
			TextArea.HSplitTop(13.0f, &Heading, &Address);
			Label(Heading, Localize("Server invite"), 9.5f, ReivStyle::MINT);
			SLabelProperties AddressProps;
			AddressProps.m_MaxWidth = Address.w;
			AddressProps.m_EllipsisAtEnd = true;
			AddressProps.SetColor(ReivStyle::MUTED);
			Ui()->DoLabel(&Address, Msg.m_Body.c_str(), 9.0f, TEXTALIGN_ML, AddressProps);
			Action.Draw(ReivStyle::SELECTION, IGraphics::CORNER_ALL, 3.0f);
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			Label(Action, "\uF054", 11.0f, ReivStyle::TEXT, TEXTALIGN_MC);
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
			if(Ui()->DoButtonLogic(&Buttons.m_Join, 0, &Action, BUTTONFLAG_LEFT))
			{
				NETADDR Address;
				if(net_addr_from_str(&Address, Msg.m_Body.c_str()) == 0)
					Client()->Connect(Msg.m_Body.c_str());
			}
		}
		else if(EmojiCount > 0)
			LayoutInlineEmoji(ContentRect.w, &ContentRect);
		else
		{
			SLabelProperties Props;
			Props.m_MaxWidth = ContentRect.w;
			Props.SetColor(Msg.m_Deleted ? ReivStyle::MUTED : ReivStyle::TEXT);
			Ui()->DoLabel(&ContentRect, Display.c_str(), TextFont, TEXTALIGN_TL, Props);
		}

		if(!Media)
			Label(Footer, FooterText.c_str(), FooterFont, Msg.m_Read && Msg.m_Mine ? ReivStyle::MINT : ReivStyle::MUTED, TEXTALIGN_MR);
	}

	// Track whether user is at the bottom of the scroll region
	if(m_MessengerPreserveScroll)
	{
		m_MessengerPreserveScroll = false;
	}
	m_MessengerScroll.End();

	if(Ui()->MouseInside(&ChatViewport))
	{
		if(Input()->KeyIsPressed(KEY_MOUSE_WHEEL_UP))
			m_MessengerAtBottom = false;
		else if(Input()->KeyIsPressed(KEY_MOUSE_WHEEL_DOWN))
		{
			m_MessengerAtBottom = true;
			m_MessengerNewBelowCount = 0;
		}
	}
	if(m_MessengerNewBelowCount > 0 && !m_MessengerAtBottom)
	{
		char aJumpLabel[48];
		str_format(aJumpLabel, sizeof(aJumpLabel), "%s (%d)", Localize("Latest"), m_MessengerNewBelowCount);
		const float JumpW = std::max(96.0f, TextRender()->TextWidth(10.5f, aJumpLabel) + 20.0f);
		const CUIRect JumpBtn{ChatViewport.x + ChatViewport.w - JumpW - 10.0f, ChatViewport.y + ChatViewport.h - 32.0f, JumpW, 24.0f};
		if(DoButton_Menu(&s_JumpBottom, aJumpLabel, 1, &JumpBtn))
		{
			m_MessengerScrollEnd = true;
			m_MessengerAtBottom = true;
			m_MessengerNewBelowCount = 0;
		}
	}
}
