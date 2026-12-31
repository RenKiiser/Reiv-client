// Список серверов, фильтрация, сортировка, сведения о сервере и друзья онлайн.

/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "menus.h"

#include <base/dbg.h>
#include <base/log.h>
#include <base/time.h>

#include <engine/engine.h>
#include <engine/favorites.h>
#include <engine/font_icons.h>
#include <engine/friends.h>
#include <engine/gfx/image_manipulation.h>
#include <engine/keys.h>
#include <engine/serverbrowser.h>
#include <engine/shared/config.h>
#include <engine/shared/localization.h>
#include <engine/textrender.h>

#include <game/client/animstate.h>
#include <game/client/components/countryflags.h>
#include <game/client/gameclient.h>
#include <game/client/reiv_bay.h>
#include <game/client/reiv_style.h>
#include <game/client/ui.h>
#include <game/client/ui_animation.h>
#include <game/client/ui_listbox.h>
#include <game/localization.h>

#include <string_view>
#include <unordered_map>
#include <unordered_set>

static SPopupMenuProperties BrowserModal()
{
	SPopupMenuProperties Theme;
	Theme.m_BorderColor = Theme.m_BackgroundColor = ColorRGBA(0, 0, 0, 0);
	return Theme;
}

static constexpr ColorRGBA HIGHLIGHTED_TEXT_COLOR = ColorRGBA(0.4f, 0.4f, 1.0f, 1.0f);

static ColorRGBA PlayerBackgroundColor(bool Friend, bool Clan, bool Afk, bool InSelectedServer, bool Inside)
{
	static const ColorRGBA COLORS[] = {ColorRGBA(0.5f, 1.0f, 0.5f), ColorRGBA(0.4f, 0.4f, 1.0f), ColorRGBA(0.75f, 0.75f, 0.75f)};
	static const ColorRGBA COLORS_AFK[] = {ColorRGBA(1.0f, 1.0f, 0.5f), ColorRGBA(0.4f, 0.75f, 1.0f), ColorRGBA(0.6f, 0.6f, 0.6f)};
	int i;
	if(Friend)
		i = 0;
	else if(Clan)
		i = 1;
	else
		i = 2;
	return (Afk ? COLORS_AFK[i] : COLORS[i]).WithAlpha(0.3f + (Inside ? 0.15f : 0.0f) + (InSelectedServer ? 0.12f : 0.0f));
}

template<size_t N>
static void FormatServerbrowserPing(char (&aBuffer)[N], const CServerInfo *pInfo)
{
	if(!pInfo->m_LatencyIsEstimated)
	{
		str_format(aBuffer, sizeof(aBuffer), "%d", pInfo->m_Latency);
		return;
	}
	static const char *const LOCATION_NAMES[CServerInfo::NUM_LOCS] = {
		"", // LOC_UNKNOWN
		Localizable("AFR"), // LOC_AFRICA
		Localizable("ASI"), // LOC_ASIA
		Localizable("AUS"), // LOC_AUSTRALIA
		Localizable("EUR"), // LOC_EUROPE
		Localizable("NA"), // LOC_NORTH_AMERICA
		Localizable("SA"), // LOC_SOUTH_AMERICA
		Localizable("CHN"), // LOC_CHINA
	};
	dbg_assert(0 <= pInfo->m_Location && pInfo->m_Location < CServerInfo::NUM_LOCS, "location out of range");
	str_copy(aBuffer, Localize(LOCATION_NAMES[pInfo->m_Location]));
}

enum
{
	UI_TOOLBOX_PAGE_FILTERS = 0,
	UI_TOOLBOX_PAGE_INFO,
	UI_TOOLBOX_PAGE_FRIENDS,
	NUM_UI_TOOLBOX_PAGES,
};

// Подготовка видимых серверов и отрисовка строк списка.
void CMenus::RenderServerbrowserServerList(CUIRect View, bool &WasListboxItemActivated)
{
	if(g_Config.m_ClReivMenus)
	{
		using namespace ReivStyle::Bay;
		WasListboxItemActivated = false;
		static CScrollRegion s_List;
		static std::string s_Open, s_Reveal, s_FriendTarget;
		static bool s_AllFriends = false;
		static int s_LastView = -1;
		const auto Label = [&](CUIRect Rect, const char *pText, float Size, ColorRGBA Color, int Align = TEXTALIGN_ML) {
			SLabelProperties Props;
			Props.m_EnableWidthCheck = false;
			Props.m_MaxWidth = Rect.w;
			Props.m_EllipsisAtEnd = true;
			Props.SetColor(Color.WithMultipliedAlpha(Ui()->m_DrawOpacity));
			Ui()->DoLabel(&Rect, pText, Size, Align, Props);
		};
		const auto Icon = [&](CUIRect Rect, const char *pText, float Size, ColorRGBA Color) {
			const unsigned PreviousFlags = TextRender()->GetRenderFlags();
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			TextRender()->SetRenderFlags(TEXT_RENDER_FLAG_NO_FIRST_CHARACTER_X_BEARING | TEXT_RENDER_FLAG_NO_LAST_CHARACTER_ADVANCE | TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT);
			Label(Rect, pText, Size, Color, TEXTALIGN_MC);
			TextRender()->SetRenderFlags(PreviousFlags);
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		};
		const auto Flag = [&](const CServerInfo &Server, CUIRect Rect) {
			int Code = -1;
			if(const auto *pCommunity = ServerBrowser()->Community(Server.m_aCommunityId))
				for(const auto &Country : pCommunity->Countries())
					if(Country.FlagId() > 0 && Country.FlagId() < 900 && !str_comp(Country.Name(), Server.m_aCommunityCountry))
					{
						Code = Country.FlagId();
						break;
					}

			// Some communities group multiple hosts under "Europe". Only
			// interpret explicit, whole location tags, not parts of names.
			if(Code < 0)
			{
				static const std::unordered_map<std::string, int> s_Tags = {
					{"GER", 276}, {"DEU", 276}, {"RUS", 643}, {"MSK", 643}, {"POL", 616}, {"FIN", 246},
					{"NLD", 528}, {"NED", 528}, {"FRA", 250}, {"GBR", 826}, {"UK", 826},
					{"USA", 840}, {"CAN", 124}, {"BRA", 76}, {"CHL", 152}, {"CHI", 152},
					{"ARG", 32}, {"PER", 604}, {"MEX", 484}, {"COL", 170}, {"ZAF", 710},
					{"RSA", 710}, {"AUS", 36}, {"NZL", 554}, {"CHN", 156}, {"HKG", 344},
					{"TWN", 158}, {"JPN", 392}, {"KOR", 410}, {"SGP", 702}, {"SIN", 702},
					{"IND", 356}, {"IDN", 360}, {"IRN", 364}, {"TUR", 792}, {"UAE", 784},
					{"KAZ", 398}, {"UKR", 804}, {"BLR", 112}, {"SWE", 752}, {"NOR", 578},
					{"DNK", 208}, {"ESP", 724}, {"ITA", 380}, {"AUT", 40}, {"CHE", 756},
					{"CZE", 203}, {"ROU", 642}, {"LVA", 428}, {"LTU", 440}, {"EST", 233}};
				for(const char *p = Server.m_aName; *p && Code < 0;)
				{
					const char *pStart = p;
					while(*p >= 'A' && *p <= 'Z')
						++p;
					const auto Len = p - pStart;
					if((Len == 3 || Len == 2) && !(pStart != Server.m_aName && pStart[-1] >= 'a' && pStart[-1] <= 'z') && !(*p >= 'a' && *p <= 'z'))
					{
						const std::string Tag(pStart, p);
						const auto It = s_Tags.find(Tag);
						if(It != s_Tags.end())
							Code = It->second;
						else if(Len == 2 && pStart != Server.m_aName && pStart[-1] == '[' && *p == ']' && Tag != "EU")
						{
							const auto &Flags = GameClient()->m_CountryFlags;
							for(size_t i = 0; i < Flags.Num(); ++i)
								if(Tag == Flags.GetByIndex(i).m_aCountryCodeString)
									Code = Flags.GetByIndex(i).m_CountryCode;
						}
					}
					if(!Len)
						++p;
				}
			}
			const auto &Country = GameClient()->m_CountryFlags.GetByCountryCode(Code);
			if(Code <= 0 || Country.m_CountryCode != Code || !Country.m_Texture.IsValid())
			{
				Icon(Rect, "\uF0AC", 10, ReivStyle::MUTED);
				return;
			}
			Graphics()->TextureSet(Country.m_Texture);
			Graphics()->QuadsBegin();
			Graphics()->SetColor(1, 1, 1, Ui()->m_DrawOpacity);
			Graphics()->QuadsSetSubset(Country.m_U0, Country.m_V0, Country.m_U1, Country.m_V1);
			const IGraphics::CQuadItem Quad(Rect.x, Rect.Center().y - 5.0f, 16.0f, 10.0f);
			Graphics()->QuadsDrawTL(&Quad, 1);
			Graphics()->QuadsEnd();
		};
		auto &Sync = GameClient()->m_LocalProfile.Sync();
		CUIRect Side, Row, Back;
		View.VSplitLeft(ReivStyle::Bay::RailWidth(View.w), &Side, &View);
		View.VSplitLeft(Medium, nullptr, &View);
		Panel(Side, Ui()->m_DrawOpacity, Large);
		Panel(View, Ui()->m_DrawOpacity, Large);
		Side.Margin(11, &Side);
		View.Margin(15, &View);
		Side.HSplitBottom(30, &Side, &Back);
		static CButtonContainer s_Back;
		if(Button(Ui(), Graphics(), &s_Back, Back, Localize("Back"), ERole::Navigation, "\uF060"))
		{
			if(Client()->State() == IClient::STATE_ONLINE)
				SetActive(false);
			else
				SetShowStart(true);
		}
		static CButtonContainer s_aViews[5];
		const char *apViews[] = {Localize("Internet"), Localize("Favorites"), Localize("Recent"), Localize("Friends"), "LAN", Localize("Unfinished maps"), Localize("Servers with Reiv players"), Localize("Reiv servers")};
		const char *apIcons[] = {"\uF0AC", "\uF005", "\uF017", "\uF0C0", "\uF1EB"};
		const float Line = std::clamp((Side.h - 182.0f) / 8, 21.0f, 32.0f);
		for(int Index : {0, 1, 3, 2, 4})
		{
			Side.HSplitTop(Line, &Row, &Side);
			Row.HMargin(1, &Row);
			if(Button(Ui(), Graphics(), &s_aViews[Index], Row, apViews[Index], m_ReivServerView == Index ? ERole::Selected : ERole::Navigation, apIcons[Index]))
			{
				m_ReivServerView = Index;
				s_AllFriends = false;
				s_Reveal.clear();
				s_FriendTarget.clear();
			}
		}
		const auto Rule = [](CUIRect Rect) {
			Rect.h = 0.7f;
			Rect.Draw(ReivStyle::TEXT.WithAlpha(0.11f), IGraphics::CORNER_NONE, 0);
		};
		if(!s_AllFriends)
		{
			Side.HSplitTop(8, nullptr, &Side);
			Rule(Side);
			Side.HSplitTop(30, &Row, &Side);
			Row.VMargin(9, &Row);
			Label(Row, Localize("Filters"), 11, ReivStyle::MUTED);
			const auto Toggle = [&](int &Value, const char *pLabel) {
				Side.HSplitTop(Line, &Row, &Side);
				Row.VMargin(8, &Row);
				Row.HMargin((Line - 19) / 2, &Row);
				if(DoButton_CheckBox(&Value, pLabel, Value, &Row))
				{
					Value ^= 1;
					Client()->ServerBrowserUpdate();
				}
			};
			Toggle(g_Config.m_BrFilterFull, Localize("Free slots"));
			Toggle(g_Config.m_BrFilterEmpty, Localize("Not empty"));
			Toggle(g_Config.m_BrFilterPw, Localize("No password"));
		}
		RefreshBrowserFriends();
		struct SFriend
		{
			std::string m_Name, m_Address, m_Skin, m_Map;
			bool m_Custom;
			int m_Body, m_Feet;
			NETADDR m_Host;
		};
		static std::vector<SFriend> s_vOnline;
		static int64_t s_NextScan = 0;
		static unsigned s_ScanRevision = 0;
		if(time_get() >= s_NextScan || s_ScanRevision != ServerBrowser()->ListRevision())
		{
			s_NextScan = time_get() + time_freq();
			s_ScanRevision = ServerBrowser()->ListRevision();
			s_vOnline.clear();
			std::unordered_set<std::string> Seen;
			for(const auto &P : Sync.SocialPlayers())
			{
				if(P.m_Relation != "friend" || !P.m_Online || P.m_Address.empty())
					continue;
				NETADDR Addr{};
				if(net_addr_from_str(&Addr, P.m_Address.c_str()) != 0)
					continue;
				const auto *pEntry = ServerBrowser()->Find(Addr);
				if(!pEntry)
				{
					Addr.type |= NETTYPE_TW7;
					pEntry = ServerBrowser()->Find(Addr);
				}
				std::string Address = pEntry ? pEntry->m_Info.m_aAddress : P.m_Address;
				if(Seen.insert(Address + "\n" + P.m_Name).second)
					s_vOnline.push_back({Sync.FriendDisplayName(P.m_Id.c_str(), P.m_Name.c_str()), Address, P.m_Skin, pEntry ? pEntry->m_Info.m_aMap : P.m_Server, P.m_CustomSkinColors, P.m_SkinBody, P.m_SkinFeet, Addr});
			}
			for(int i = 0; i < ServerBrowser()->NumServers(); ++i)
			{
				const auto *pServer = ServerBrowser()->Get(i);
				if(!pServer || pServer->m_FriendState == IFriends::FRIEND_NO)
					continue;
				for(const auto &P : pServer->m_vClients)
					if(P.m_FriendState != IFriends::FRIEND_NO && Seen.insert(std::string(pServer->m_aAddress) + "\n" + P.m_aName).second)
						s_vOnline.push_back({P.m_aName, pServer->m_aAddress, "default", pServer->m_aMap, false, 0, 0, pServer->m_aAddresses[0]});
			}
			std::sort(s_vOnline.begin(), s_vOnline.end(), [](const auto &A, const auto &B) { return A.m_Name < B.m_Name; });
		}
		Side.HSplitTop(7, nullptr, &Side);
		Rule(Side);
		Side.HSplitTop(31, &Row, &Side);
		static CButtonContainer s_Online;
		char aBuf[256];
		str_format(aBuf, sizeof(aBuf), "%s  %d", Localize("Friends online"), (int)s_vOnline.size());
		Row.VMargin(8, &Row);
		Label(Row, aBuf, 11, Ui()->MouseHovered(&Row) ? Accent : ReivStyle::TEXT);
		if(Ui()->DoButtonLogic(&s_Online, 0, &Row, BUTTONFLAG_LEFT) && (s_AllFriends || s_vOnline.size() > 3))
			s_AllFriends = !s_AllFriends;
		static CScrollRegion s_FriendList;
		CScrollRegionParams FriendsParams;
		FriendsParams.m_ScrollUnit = 36;
		FriendsParams.m_ScrollbarThickness = 10;
		FriendsParams.m_ScrollbarMargin = 3;
		const float FriendHeight = std::min(37.0f, Side.h / 3);
		if(s_vOnline.empty())
			Label({Side.x, Side.y, Side.w, 32}, Localize("No friends online"), 10, ReivStyle::MUTED, TEXTALIGN_MC);
		s_FriendList.Begin(&Side, &FriendsParams);
		for(size_t i = 0; i < s_vOnline.size() && (s_AllFriends || i < 3); ++i)
		{
			const auto &Friend = s_vOnline[i];
			Side.HSplitTop(FriendHeight, &Row, &Side);
			if(!s_FriendList.AddRect(Row))
				continue;
			Row.Draw(Accent.WithAlpha(0.09f * Ui()->ButtonHover(&Friend)), IGraphics::CORNER_ALL, Small);
			if(Ui()->DoButtonLogic(&Friend, 0, &Row, BUTTONFLAG_LEFT))
			{
				m_ReivServerView = 0;
				s_Reveal = s_FriendTarget = Friend.m_Address;
			}
			CUIRect Avatar, Name;
			Row.VSplitLeft(34, &Avatar, &Row);
			CTeeRenderInfo Tee;
			Tee.Apply(GameClient()->m_Skins.Find(Friend.m_Skin.empty() ? "default" : Friend.m_Skin.c_str()));
			Tee.ApplyColors(Friend.m_Custom, Friend.m_Body, Friend.m_Feet);
			Tee.m_Size = std::min(22.0f, FriendHeight * 0.75f);
			RenderTools()->RenderIdleTeeAtCenter(&Tee, Avatar.Center(), EMOTE_NORMAL);
			CUIRect Dot{Avatar.x + 24, Avatar.Center().y + 5, 6, 6};
			Dot.Draw(Accent, IGraphics::CORNER_ALL, 3);
			if(const auto *pEntry = ServerBrowser()->Find(Friend.m_Host))
			{
				CUIRect Country;
				Row.VSplitRight(21, &Row, &Country);
				Flag(pEntry->m_Info, Country);
			}
			Row.HSplitMid(&Name, &Row);
			Label(Name, Friend.m_Name.c_str(), 11, ReivStyle::TEXT);
			Label(Row, Friend.m_Map.c_str(), 9, ReivStyle::MUTED);
		}
		s_FriendList.End();
		if(s_LastView != m_ReivServerView)
		{
			s_Open.clear();
			s_List.Reset();
			s_LastView = m_ReivServerView;
		}
		CUIRect Title, Actions, Search, Modes, Filters, Totals;
		View.HSplitTop(32, &Title, &View);
		Title.VSplitRight(126, &Title, &Actions);
		const char *pHeading = m_ReivServerView == 0 ? Localize("Servers") : apViews[m_ReivServerView];
		const float Width = std::min(Title.w * 0.52f, TextRender()->TextWidth(20, pHeading) + 12);
		Title.VSplitLeft(Width, &Title, &Totals);
		Label(Title, pHeading, 20, ReivStyle::TEXT);
		View.HSplitTop(12, nullptr, &View);
		View.HSplitTop(30, &Search, &View);
		Search.VSplitRight(97, &Search, &Filters);
		Search.VSplitRight(8, &Search, nullptr);
		Search.VSplitRight(145, &Search, &Modes);
		Search.VSplitRight(8, &Search, nullptr);
		static CLineInput s_Search(g_Config.m_BrFilterString, sizeof(g_Config.m_BrFilterString));
		s_Search.SetEmptyText(Localize("Search server, map or player"));
		if(Ui()->DoClearableEditBox(&s_Search, &Search, 11))
		{
			s_FriendTarget.clear();
			s_Reveal.clear();
			s_List.Reset();
			Client()->ServerBrowserUpdate();
		}
		static CButtonContainer s_Filter, s_Communities;
		static SPopupMenuId s_FilterPopup, s_CommunityPopup;
		if(Button(Ui(), Graphics(), &s_Filter, Filters, Localize("Filters"), ERole::Segment, "\uF1DE"))
		{
			const auto &Screen = *Ui()->Screen();
			Ui()->DoPopupMenu(&s_FilterPopup, Screen.Center().x - 224, Screen.Center().y - 217, 448, 434, this, [](void *pContext, CUIRect Area, bool) {
					auto *pMenus = static_cast<CMenus *>(pContext);
					auto *pUi = pMenus->Ui();
					auto *pGraphics = pMenus->Graphics();
					Area.Margin(-9, &Area);
					SoftShadow(pGraphics, Area, Large, 1);
					Panel(Area, 1, Large);
					Area.Margin(18, &Area);
					CUIRect Title, Close;
					Area.HSplitTop(30, &Title, &Area);
					Title.VSplitRight(90, &Title, &Close);
					static CButtonContainer s_CloseFilters;
					const bool Closed = Button(pUi, pGraphics, &s_CloseFilters, Close, Localize("Close"), ERole::Segment);
					pUi->DoLabel(&Title, Localize("Filters"), 19, TEXTALIGN_ML);
					Area.HSplitTop(12, nullptr, &Area);
					pMenus->RenderServerbrowserFilters(Area);
					return Closed ? CUi::POPUP_CLOSE_CURRENT : CUi::POPUP_KEEP_OPEN; }, BrowserModal());
		}
		auto &Filter = ServerBrowser()->CommunitiesFilter();
		const auto &Communities = ServerBrowser()->Communities();
		const int SelectedCount = (int)std::count_if(Communities.begin(), Communities.end(), [&](const auto &C) { return !Filter.Filtered(C.Id()); });
		CUIRect Menu = Face(Ui(), Graphics(), &s_Communities, Modes, ERole::Segment);
		Menu.VMargin(9, &Menu);
		CUIRect Chevron;
		Menu.VSplitRight(14, &Menu, &Chevron);
		Icon(Chevron, FontIcon::CHEVRON_DOWN, 9, Accent);
		str_copy(aBuf, Localize("Communities"));
		if(!Filter.Empty())
			str_format(aBuf, sizeof(aBuf), "%s · %d", Localize("Communities"), SelectedCount);
		Label(Menu, aBuf, 11, Accent);
		if(Ui()->DoButtonLogic(&s_Communities, 0, &Modes, BUTTONFLAG_LEFT))
		{
			Ui()->DoPopupMenu(&s_CommunityPopup, Modes.x + Modes.w - 282, Modes.y + Modes.h + 5, 282, std::min(390.0f, 72.0f + 32.0f * Communities.size()), this,
				[](void *pContext, CUIRect Area, bool) {
					auto *pMenus = static_cast<CMenus *>(pContext);
					auto *pUi = pMenus->Ui();
					auto &Selection = pMenus->ServerBrowser()->CommunitiesFilter();
					const auto &Items = pMenus->ServerBrowser()->Communities();
					Area.Margin(6, &Area);
					CUIRect All;
					Area.HSplitTop(30, &All, &Area);
					static CButtonContainer s_All;
					bool Changed = Button(pUi, pMenus->Graphics(), &s_All, All, Localize("All communities"), Selection.Empty() ? ERole::Selected : ERole::Segment);
					if(Changed)
						Selection.Clear();
					Area.HSplitTop(6, nullptr, &Area);
					static CScrollRegion s_Scroll;
					CScrollRegionParams Params;
					Params.m_ScrollUnit = 32;
					Params.m_ScrollbarThickness = 10;
					Params.m_ScrollbarMargin = 3;
					s_Scroll.Begin(&Area, &Params);
					int Count = (int)std::count_if(Items.begin(), Items.end(), [&](const auto &C) { return !Selection.Filtered(C.Id()); });
					for(const auto &C : Items)
					{
						CUIRect Item, Mark, Logo, Total;
						Area.HSplitTop(32, &Item, &Area);
						if(!s_Scroll.AddRect(Item))
							continue;
						const bool Selected = !Selection.Empty() && !Selection.Filtered(C.Id());
						Item.HMargin(1, &Item);
						Item.Draw(Selected ? ColorRGBA(0x29404F) : ReivStyle::TEXT.WithAlpha(0.08f * pUi->ButtonHover(&C)), IGraphics::CORNER_ALL, Small);
						if(pUi->DoButtonLogic(&C, Selected, &Item, BUTTONFLAG_LEFT))
						{
							if(Selection.Empty())
							{
								for(const auto &Other : Items)
									if(&C != &Other)
										Selection.Add(Other.Id());
							}
							else if(Selected && Count > 1)
								Selection.Add(C.Id());
							else if(Selected || Count + 1 == (int)Items.size())
								Selection.Clear();
							else
								Selection.Remove(C.Id());
							Changed = true;
						}
						Item.VMargin(6, &Item);
						Item.VSplitLeft(34, &Logo, &Item);
						Logo.HMargin(8, &Logo);
						if(const auto *pIcon = pMenus->m_CommunityIcons.Find(C.Id()))
							pMenus->m_CommunityIcons.Render(pIcon, Logo, true);
						Item.VSplitRight(20, &Item, &Mark);
						Item.VSplitRight(37, &Item, &Total);
						SLabelProperties Props;
						Props.m_MaxWidth = Item.w;
						Props.m_EllipsisAtEnd = true;
						pUi->DoLabel(&Item, C.Name(), 11, TEXTALIGN_ML, Props);
						char aTotal[24];
						str_format(aTotal, sizeof(aTotal), "%d", C.NumPlayers());
						Props.SetColor(ReivStyle::MUTED);
						pUi->DoLabel(&Total, aTotal, 10, TEXTALIGN_MR, Props);
						if(Selected)
						{
							Props.SetColor(Accent);
							pMenus->TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
							pUi->DoLabel(&Mark, "\uF00C", 10, TEXTALIGN_MR, Props);
							pMenus->TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
						}
					}
					s_Scroll.End();
					if(Changed)
					{
						pMenus->Client()->ServerBrowserUpdate();
						pMenus->UpdateCommunityCache(true);
						s_List.Reset();
					}
					return CUi::POPUP_KEEP_OPEN;
				});
		}
		View.HSplitTop(8, nullptr, &View);
		const int Sort = m_ReivServerSort;
		const auto SourceType = m_ReivServerView == 4 ? IServerBrowser::TYPE_LAN : IServerBrowser::TYPE_INTERNET;
		if(ServerBrowser()->GetCurrentType() != SourceType)
			ServerBrowser()->Refresh(SourceType);
		const int BrowserCount = ServerBrowser()->NumSortedServers();
		const auto &Profile = GameClient()->m_LocalProfile;
		enum ECompletion
		{
			UNKNOWN,
			UNFINISHED,
			FINISHED
		};
		static std::unordered_map<std::string, ECompletion> s_MapCompletion;
		static std::string s_ProfileId;
		static uint64_t s_FinishCount = 0;
		static unsigned s_CompletionRevision = 0;
		const unsigned ListRevision = ServerBrowser()->ListRevision();
		const uint64_t FinishCount = Profile.MapFinishCount();
		const bool ProfileChanged = s_ProfileId != Profile.Id() || s_FinishCount != FinishCount;
		if(ProfileChanged || s_CompletionRevision != ListRevision)
		{
			s_MapCompletion.clear();
			s_ProfileId = Profile.Id();
			s_FinishCount = FinishCount;
			s_CompletionRevision = ListRevision;
		}
		const auto ReivCompletion = [&Profile](const CServerInfo &Server) {
			if(!Profile.Id()[0] || !Server.m_aMap[0])
				return UNKNOWN;
			const auto [It, Inserted] = s_MapCompletion.try_emplace(Server.m_aMap, UNKNOWN);
			if(Inserted)
				It->second = (Profile.HasCreditedMap(Server.m_aMap) || Profile.Sync().HasImportedMap(Server.m_aMap)) ? FINISHED : UNFINISHED;
			return It->second;
		};
		const auto &vRecent = Sync.RecentServers();
		std::vector<std::string> vFriendServers;
		if(m_ReivServerView == 6)
			vFriendServers = Sync.OnlineServers();
		if(m_ReivServerView == 3)
			for(const auto &Player : Sync.SocialPlayers())
				if(Player.m_Relation == "friend" && Player.m_Online && !Player.m_Address.empty())
					vFriendServers.push_back(Player.m_Address);
		const auto ParseAddresses = [](const auto &vAddresses) {
			std::unordered_set<NETADDR> Addresses;
			Addresses.reserve(vAddresses.size());
			for(const auto &Address : vAddresses)
			{
				NETADDR Parsed;
				if(net_addr_from_str(&Parsed, Address.c_str()) == 0)
				{
					Parsed.type &= ~NETTYPE_TW7;
					Addresses.insert(Parsed);
				}
			}
			return Addresses;
		};
		const auto HasAddress = [](const CServerInfo &Server, const std::unordered_set<NETADDR> &Addresses) {
			for(int Index = 0; Index < Server.m_NumAddresses; ++Index)
			{
				NETADDR Candidate = Server.m_aAddresses[Index];
				Candidate.type &= ~NETTYPE_TW7;
				if(Addresses.contains(Candidate))
					return true;
			}
			return false;
		};
		static std::vector<int> s_vOrder;
		static std::vector<std::string> s_vFriendServers, s_vRecent;
		static unsigned s_OrderedRevision = 0;
		static int s_PreviousSort = -2, s_PreviousView = -1, s_OnlineTotal = 0;
		if(ProfileChanged || s_OrderedRevision != ListRevision || s_PreviousSort != Sort || s_PreviousView != m_ReivServerView ||
			s_vFriendServers != vFriendServers || (m_ReivServerView == 2 && s_vRecent != vRecent))
		{
			s_OrderedRevision = ListRevision;
			s_PreviousSort = Sort;
			s_OnlineTotal = 0;
			for(int Index = 0; Index < ServerBrowser()->NumServers(); ++Index)
				if(const auto *pServer = ServerBrowser()->Get(Index))
					s_OnlineTotal += pServer->m_NumClients;
			s_PreviousView = m_ReivServerView;
			s_vFriendServers = std::move(vFriendServers);
			if(m_ReivServerView == 2)
				s_vRecent = vRecent;
			// Parse each distinct address list once, not once for every server.
			const auto Addresses = ParseAddresses(m_ReivServerView == 2 ? s_vRecent : s_vFriendServers);
			s_vOrder.clear();
			for(int Index = 0; Index < BrowserCount; ++Index)
			{
				const auto &Server = *ServerBrowser()->SortedGet(Index);
				if(m_ReivServerView == 2 && !HasAddress(Server, Addresses))
					continue;
				if(m_ReivServerView == 1 && Server.m_Favorite == TRISTATE::NONE)
					continue;
				if(m_ReivServerView == 5 && Server.m_HasRank != CServerInfo::RANK_UNRANKED)
					continue;
				if((m_ReivServerView == 6 || (m_ReivServerView == 3 && Server.m_FriendState == IFriends::FRIEND_NO)) && !HasAddress(Server, Addresses))
					continue;
				s_vOrder.push_back(Index);
			}
			std::stable_sort(s_vOrder.begin(), s_vOrder.end(), [&](int A, int B) {
				const auto &Left = *ServerBrowser()->SortedGet(A);
				const auto &Right = *ServerBrowser()->SortedGet(B);
				if(Sort < 0)
				{
					// DDNet combined order: populated servers first, then
					// latency bands of 100 ms and population within a band.
					const int L = Left.m_NumFilteredPlayers;
					const int R = Right.m_NumFilteredPlayers;
					if(L == R)
						return Left.m_Latency < Right.m_Latency;
					if(!L || !R || Left.m_Latency / 100 == Right.m_Latency / 100)
						return L > R;
					return Left.m_Latency < Right.m_Latency;
				}
				int Order = 0;
				switch(Sort / 2)
				{
				case 0: Order = str_utf8_comp_nocase(Left.m_aName, Right.m_aName); break;
				case 1: Order = ServerBrowser()->Players(Right) - ServerBrowser()->Players(Left); break;
				case 2: Order = Left.m_Latency - Right.m_Latency; break;
				case 4: Order = str_utf8_comp_nocase(Left.m_aMap, Right.m_aMap); break;
				case 5: Order = str_utf8_comp_nocase(Left.m_aGameType, Right.m_aGameType); break;
				}
				return Sort % 2 ? Order > 0 : Order < 0;
			});
		}
		// Pinned friends may be outside the active search. Keep the user's
		// filters intact and resolve the address again after a list refresh.
		const CServerInfo *pPinned = nullptr;
		if(!s_FriendTarget.empty())
		{
			if(m_ReivServerView != 0 || std::any_of(s_vOrder.begin(), s_vOrder.end(), [&](int Index) {
				   return s_FriendTarget == ServerBrowser()->SortedGet(Index)->m_aAddress;
			   }))
				s_FriendTarget.clear();
			else
				for(int i = 0; i < ServerBrowser()->NumServers(); ++i)
				{
					const auto *pCandidate = ServerBrowser()->Get(i);
					if(pCandidate && s_FriendTarget == pCandidate->m_aAddress)
					{
						pPinned = pCandidate;
						break;
					}
				}
		}
		const int Offset = pPinned ? 1 : 0;
		const auto ServerAt = [&](int i) { return i < Offset ? pPinned : ServerBrowser()->SortedGet(s_vOrder[i - Offset]); };
		const int NumServers = (int)s_vOrder.size() + Offset;
		str_format(aBuf, sizeof(aBuf), Localize("%d of %d servers"), NumServers, ServerBrowser()->NumServers());
		char aSummary[384];
		str_format(aSummary, sizeof(aSummary), "%s   ·   %s %d", aBuf, Localize("Total online"), s_OnlineTotal);
		SLabelProperties SummaryStyle;
		SummaryStyle.m_MaxWidth = Totals.w;
		SummaryStyle.SetColor(ReivStyle::MUTED);
		Ui()->DoLabel(&Totals, aSummary, 10, TEXTALIGN_ML, SummaryStyle);
		CUIRect Headers;
		View.HSplitTop(32, &Headers, &View);
		static SPopupMenuId s_PlayersPopup;
		static NETADDR s_PopupAddr;
		const auto PlayersPopup = [&](NETADDR Address) {
			s_PopupAddr = Address;
			const vec2 Center = Ui()->Screen()->Center();
			Ui()->DoPopupMenu(&s_PlayersPopup, Center.x - 245, Center.y - 208, 490, 416, this, [](void *pContext, CUIRect Box, bool) {
					auto *pMenus = static_cast<CMenus *>(pContext);
					const auto *pEntry = pMenus->ServerBrowser()->Find(s_PopupAddr);
					if(!pEntry)
						return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
					auto *pUi = pMenus->Ui();
					auto *pGraphics = pMenus->Graphics();
					Box.Margin(-9, &Box);
					SoftShadow(pGraphics, Box, Large, 1);
					Panel(Box, 1, Large);
					Box.Margin(18, &Box);
					CUIRect Title, Close, Subtitle;
					Box.HSplitTop(30, &Title, &Box);
					Title.VSplitRight(90, &Title, &Close);
					static CButtonContainer s_ClosePlayers;
					const bool Closed = Button(pUi, pGraphics, &s_ClosePlayers, Close, Localize("Close"), ERole::Segment);
					char aTitle[96];
					str_format(aTitle, sizeof(aTitle), "%s   %d / %d", Localize("Players"), pEntry->m_Info.m_NumClients, pEntry->m_Info.m_MaxClients);
					pUi->DoLabel(&Title, aTitle, 19, TEXTALIGN_ML);
					Box.HSplitTop(24, &Subtitle, &Box);
					SLabelProperties Props;
					Props.m_MaxWidth = Subtitle.w;
					Props.m_EllipsisAtEnd = true;
					Props.SetColor(Accent);
					pUi->DoLabel(&Subtitle, pEntry->m_Info.m_aName, 12, TEXTALIGN_ML, Props);
					Box.HSplitTop(8, nullptr, &Box);
					pMenus->RenderServerbrowserInfoScoreboard(Box, &pEntry->m_Info);
					return Closed ? CUi::POPUP_CLOSE_CURRENT : CUi::POPUP_KEEP_OPEN; }, BrowserModal());
		};
		static CButtonContainer s_aHeaders[5], s_Join, s_Players, s_Copy;
		const auto Columns = [](CUIRect Line, CUIRect *pCols) {
			Line.VMargin(7, &Line);
			Line.VSplitLeft(29, &pCols[0], &Line);
			Line.VSplitRight(4, &Line, nullptr);
			Line.VSplitRight(68, &Line, &pCols[5]);
			Line.VSplitRight(66, &Line, &pCols[4]);
			const float Available = Line.w;
			Line.VSplitLeft(Available * 0.48f, &pCols[1], &Line);
			Line.VSplitLeft(Available * 0.30f, &pCols[2], &pCols[3]);
		};
		const bool Compact = View.w < 680;
		const float DetailHeight = Compact ? 108.0f : 72.0f;
		if(NumServers * 37 + (s_Open.empty() ? 0 : DetailHeight) > View.h)
			Headers.VSplitRight(12, &Headers, nullptr);
		CUIRect aCols[6];
		Columns(Headers, aCols);
		const char *apColumns[] = {Localize("Title"), Localize("Map"), Localize("Mode"), Localize("Players"), Localize("Ping")};
		const int aSort[] = {0, 8, 10, 2, 4};
		for(int i = 0; i < 5; ++i)
		{
			CUIRect Cell = aCols[i + 1];
			if(Ui()->DoButtonLogic(&s_aHeaders[i], 0, &Cell, BUTTONFLAG_LEFT))
			{
				m_ReivServerSort = Sort == aSort[i] ? Sort + 1 : Sort == aSort[i] + 1 ? -1 :
													aSort[i];
				s_List.Reset();
			}
			if(Sort >= 0 && Sort / 2 == aSort[i] / 2)
			{
				CUIRect Arrow;
				if(i < 3)
				{
					const float Width = std::min(Cell.w - 14, TextRender()->TextWidth(10, apColumns[i]) + 5);
					Cell.VSplitLeft(Width, &Cell, &Arrow);
					Arrow.w = 14;
				}
				else
					Cell.VSplitRight(14, &Cell, &Arrow);
				Icon(Arrow, ((Sort % 2) != (i == 3)) ? FontIcon::CHEVRON_DOWN : FontIcon::CHEVRON_UP, 8, Accent);
			}
			Label(Cell, apColumns[i], 10, Sort < 0 && i >= 3 ? Accent : ReivStyle::MUTED, i >= 3 ? TEXTALIGN_MR : TEXTALIGN_ML);
		}
		int Selected = -1;
		m_SelectedIndex = -1;
		for(int i = 0; i < NumServers; ++i)
		{
			const auto *p = ServerAt(i);
			if(!s_Reveal.empty() && s_Reveal == p->m_aAddress)
			{
				s_Open = s_Reveal;
				str_copy(g_Config.m_UiServerAddress, p->m_aAddress);
				Selected = i;
				break;
			}
			if(!str_comp(p->m_aAddress, g_Config.m_UiServerAddress))
			{
				Selected = i;
				if(s_Reveal.empty())
					break;
			}
		}
		if(!s_Reveal.empty() && s_Open != s_Reveal && !ServerBrowser()->IsRefreshing() && !ServerBrowser()->IsGettingServerlist())
		{
			str_copy(g_Config.m_UiServerAddress, s_Reveal.c_str());
			s_Reveal.clear();
			s_FriendTarget.clear();
			s_Open.clear();
			Selected = -1;
			PopupMessage(Localize("Server"), Localize("Server hidden by filters or unavailable. Use direct connect."), Localize("Ok"));
		}
		if(NumServers && !Ui()->IsPopupOpen() && !s_Search.IsActive())
		{
			const int Step = (int)Ui()->ConsumeHotkey(CUi::HOTKEY_DOWN) - (int)Ui()->ConsumeHotkey(CUi::HOTKEY_UP);
			if(Step)
			{
				Selected = std::clamp(Selected + Step, 0, NumServers - 1);
				s_Open = s_Reveal = ServerAt(Selected)->m_aAddress;
				str_copy(g_Config.m_UiServerAddress, s_Open.c_str());
			}
			if(Selected >= 0 && Ui()->ConsumeHotkey(CUi::HOTKEY_ENTER))
				WasListboxItemActivated = true;
		}
		if(Selected >= Offset)
			m_SelectedIndex = s_vOrder[Selected - Offset];
		if(!NumServers)
			Label(View, ServerBrowser()->IsRefreshing() ? Localize("Getting server list from master server") : Localize("No servers found"), 14, ReivStyle::MUTED, TEXTALIGN_MC);
		CScrollRegionParams Params;
		Params.m_ScrollbarThickness = 12;
		Params.m_ScrollbarMargin = 4;
		Params.m_ScrollUnit = 37;
		s_List.Begin(&View, &Params);
		// Keep the closing row alive when the selection moves directly
		// to a different server. Addresses survive sorting and refreshes.
		static std::unordered_map<std::string, UiAnimation::CFloat> s_Folds;
		const auto Now = time_get_nanoseconds();
		if(!s_Open.empty() && !s_Folds.contains(s_Open))
			s_Folds[s_Open].Update(Now, 0.0f, UiAnimation::TAB);
		std::erase_if(s_Folds, [&](auto &Entry) {
			return Entry.first != s_Open && Entry.second.Update(Now, 0.0f, UiAnimation::TAB) <= 0.001f;
		});
		for(int i = 0; i < NumServers; ++i)
		{
			const CServerInfo *p = ServerAt(i);
			float Open = 0;
			for(auto &[Address, Motion] : s_Folds)
				if(Address == p->m_aAddress)
					Open = Motion.Update(Now, Address == s_Open ? 1.0f : 0.0f, UiAnimation::TAB);
			const bool Active = Open > 0.001f;
			CUIRect Block;
			View.HSplitTop(37 + (Active ? DetailHeight * Open : 0), &Block, &View);
			const bool Reveal = Active && s_Reveal == p->m_aAddress;
			const bool Visible = s_List.AddRect(Block);
			if(Reveal)
			{
				s_List.ScrollHere();
				if(Open > 0.99f)
					s_Reveal.clear();
			}
			if(!Visible)
				continue;
			CUIRect Detail;
			Block.HSplitTop(37, &Row, &Detail);
			CUIRect Body = Block;
			Body.HMargin(2, &Body);
			CUIRect Face = Row;
			Face.HMargin(2, &Face);
			const float Hover = Ui()->ButtonHover(p);
			if(Active)
			{
				Body.Draw(ColorRGBA(0x202A33).WithAlpha(Open), IGraphics::CORNER_ALL, Medium);
				Face.Draw(ColorRGBA(0x29404F).WithAlpha(Open), IGraphics::CORNER_ALL, Medium);
			}
			if(Hover > 0)
				Face.Draw(ReivStyle::TEXT.WithAlpha(0.055f * Hover * (1.0f - Open)), IGraphics::CORNER_ALL, Medium);
			CUIRect Divider = Row;
			Divider.VMargin(Medium, &Divider);
			Rule(Divider);
			Columns(Row, aCols);
			const bool Fav = p->m_Favorite != TRISTATE::NONE;
			// Center the star's visible bounds independently of the icon font baseline.
			constexpr float Radius = 6.7f;
			const vec2 Center = aCols[0].Center() + vec2(0, Radius * 0.09549f);
			IGraphics::CFreeformItem aStar[5];
			for(int Point = 0; Point < 5; ++Point)
			{
				const float Angle = (Point * 0.4f - 0.5f) * pi;
				aStar[Point] = IGraphics::CFreeformItem(Center, Center + direction(Angle - pi / 5) * (Radius * 0.51f),
					Center + direction(Angle + pi / 5) * (Radius * 0.51f), Center + direction(Angle) * Radius);
			}
			Graphics()->TextureClear();
			Graphics()->QuadsBegin();
			Graphics()->SetColor((Fav ? ColorRGBA(0xF3CB78) : ReivStyle::MUTED.WithAlpha(0.5f + 0.45f * Ui()->ButtonHover(&p->m_Favorite))).WithMultipliedAlpha(Ui()->m_DrawOpacity));
			Graphics()->QuadsDrawFreeform(aStar, 5);
			Graphics()->QuadsEnd();
			if(Ui()->DoButtonLogic(&p->m_Favorite, Fav, &aCols[0], BUTTONFLAG_LEFT))
			{
				if(Fav)
					Favorites()->Remove(p->m_aAddresses, p->m_NumAddresses);
				else
					Favorites()->Add(p->m_aAddresses, p->m_NumAddresses);
				Client()->ServerBrowserUpdate();
			}
			Row.VSplitLeft(36, nullptr, &Row);
			if(Ui()->DoButtonLogic(p, 0, &Row, BUTTONFLAG_LEFT))
			{
				const bool Same = s_Open == p->m_aAddress;
				const bool DoubleClick = Ui()->DoDoubleClickLogic(p) && !str_comp(g_Config.m_UiServerAddress, p->m_aAddress);
				s_Open = Same && !DoubleClick ? "" : p->m_aAddress;
				s_Reveal = s_Open;
				str_copy(g_Config.m_UiServerAddress, p->m_aAddress);
				m_SelectedIndex = i >= Offset ? s_vOrder[i - Offset] : -1;
				if(DoubleClick)
					WasListboxItemActivated = true;
				if((Same && !DoubleClick) || i >= Offset)
					s_FriendTarget.clear();
			}
			CUIRect Community, FlagRect;
			aCols[1].VSplitLeft(27, &Community, &aCols[1]);
			Community.HMargin((Community.h - 11) / 2, &Community);
			if(const auto *pIcon = m_CommunityIcons.Find(p->m_aCommunityId))
				m_CommunityIcons.Render(pIcon, Community, true);
			else
				Icon(Community, "\uF0C0", 10, ReivStyle::MUTED);
			if(const auto *pCommunity = ServerBrowser()->Community(p->m_aCommunityId))
				Ui()->DoToolTip(&p->m_aCommunityId, &Community, pCommunity->Name());
			aCols[1].VSplitLeft(23, &FlagRect, &aCols[1]);
			Flag(*p, FlagRect);
			if(p->m_Flags & SERVER_FLAG_PASSWORD)
			{
				CUIRect Lock;
				aCols[1].VSplitLeft(15, &Lock, &aCols[1]);
				Icon(Lock, "\uF023", 9, ReivStyle::MUTED);
			}
			for(int j : {1, 2, 3})
				aCols[j].VSplitRight(8, &aCols[j], nullptr);
			Label(aCols[1], p->m_aName, 11, ReivStyle::TEXT);
			Label(aCols[2], p->m_aMap, 11, ReivStyle::TEXT);
			Label(aCols[3], p->m_aGameType, 10, p->m_GametypeColor);
			str_format(aBuf, sizeof(aBuf), "%d / %d", ServerBrowser()->Players(*p), ServerBrowser()->Max(*p));
			Label(aCols[4], aBuf, 11, ReivStyle::TEXT, TEXTALIGN_MR);
			char aPing[32];
			FormatServerbrowserPing(aPing, p);
			if(!p->m_LatencyIsEstimated)
				str_format(aPing, sizeof(aPing), "%d ms", p->m_Latency);
			Label(aCols[5], aPing, 11, p->m_LatencyIsEstimated ? ReivStyle::MUTED : p->m_Latency > 90 ? ColorRGBA(0xEBC889) :
														    Accent,
				TEXTALIGN_MR);
			if(!Active)
				continue;
			Ui()->ClipEnable(&Detail);
			const auto PreviousOpacity = Ui()->m_DrawOpacity;
			Ui()->m_DrawOpacity *= Open;
			Detail.h = DetailHeight;
			Detail.Margin(10, &Detail);
			CUIRect Join, Players, Controls;
			if(Compact)
			{
				Detail.HSplitBottom(36, &Detail, &Controls);
				Controls.VSplitMid(&Players, &Join, 8);
			}
			else
			{
				Detail.VSplitRight(158, &Detail, &Join);
				Detail.VSplitRight(8, &Detail, nullptr);
				Detail.VSplitRight(86, &Detail, &Players);
				Players.HMargin(10, &Players);
				Join.HMargin(8, &Join);
			}
			const auto Outline = TextRender()->GetTextOutlineColor();
			TextRender()->TextOutlineColor(Outline.WithAlpha(0));
			const bool JoinClicked = Button(Ui(), Graphics(), &s_Join, Join, Localize("Connect"), ERole::Primary);
			TextRender()->TextOutlineColor(Outline);
			if(JoinClicked && s_Open == p->m_aAddress)
				Connect(p->m_aAddress);
			str_format(aBuf, sizeof(aBuf), "%s · %d", Localize("Players"), p->m_NumClients);
			if(Button(Ui(), Graphics(), &s_Players, Players, aBuf, ERole::Segment) && s_Open == p->m_aAddress)
				PlayersPopup(p->m_aAddresses[0]);
			const auto Info = [&](CUIRect Area, const char *pCaption, const char *pValue) {
				CUIRect Caption;
				Area.HMargin(6, &Area);
				Area.VSplitRight(8, &Area, nullptr);
				Area.HSplitMid(&Caption, &Area);
				Label(Caption, pCaption, 10, ReivStyle::MUTED);
				Label(Area, pValue, 11, ReivStyle::TEXT);
			};
			CUIRect Address, Status;
			const bool ShowCompletion = !str_comp_nocase(p->m_aCommunityId, "ddnet");
			Detail.VSplitLeft(Detail.w * (ShowCompletion ? 0.43f : 0.54f), &Address, &Detail);
			if(ShowCompletion)
				Detail.VSplitLeft(Detail.w * 0.43f, &Status, &Detail);
			CUIRect Copy;
			const float AddressWidth = std::min(Address.w - 26, TextRender()->TextWidth(11, p->m_aAddress) + 10);
			Copy = {Address.x + AddressWidth, Address.y + Address.h * 0.5f, 16, Address.h * 0.5f - 6};
			Address.w = AddressWidth;
			Icon(Copy, "\uF0C5", 10, ReivStyle::MUTED);
			Info(Address, Localize("Server address"), p->m_aAddress);
			Address.w += 16;
			Ui()->DoToolTip(&s_Copy, &Address, p->m_aAddress);
			if(Ui()->DoButtonLogic(&s_Copy, 0, &Address, BUTTONFLAG_LEFT))
				Input()->SetClipboardText(p->m_aAddress);
			if(ShowCompletion)
				Info(Status, Localize("Completion"), ReivCompletion(*p) == FINISHED || p->m_HasRank == CServerInfo::RANK_RANKED ? Localize("Finished") : p->m_HasRank == CServerInfo::RANK_UNRANKED ? Localize("Unfinished") :
																										      "—");
			std::string Names;
			for(const auto &F : s_vOnline)
				if(F.m_Address == p->m_aAddress)
					Names += (Names.empty() ? "" : ", ") + F.m_Name;
			Info(Detail, Localize("Friends"), Names.empty() ? "—" : Names.c_str());
			Ui()->m_DrawOpacity = PreviousOpacity;
			Ui()->ClipDisable();
		}
		s_List.End();
		RenderServerbrowserStatusBox(Actions, WasListboxItemActivated);
		return;
	}
	static CListBox s_ListBox;

	CUIRect Headers;
	View.HSplitTop(ms_ListheaderHeight, &Headers, &View);
	Headers.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.25f), IGraphics::CORNER_T, 5.0f);
	Headers.VSplitRight(s_ListBox.ScrollbarWidthMax(), &Headers, nullptr);
	View.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.15f), IGraphics::CORNER_NONE, 0.0f);

	struct SColumn
	{
		int m_Id;
		int m_Sort;
		const char *m_pCaption;
		int m_Direction;
		float m_Width;
		CUIRect m_Rect;
	};

	enum
	{
		COL_FLAG_LOCK = 0,
		COL_FLAG_FAV,
		COL_COMMUNITY,
		COL_NAME,
		COL_GAMETYPE,
		COL_MAP,
		COL_FRIENDS,
		COL_PLAYERS,
		COL_PING,
	};

	enum
	{
		UI_ELEM_LOCK_ICON = 0,
		UI_ELEM_FAVORITE_ICON,
		UI_ELEM_NAME_1,
		UI_ELEM_NAME_2,
		UI_ELEM_NAME_3,
		UI_ELEM_GAMETYPE,
		UI_ELEM_MAP_1,
		UI_ELEM_MAP_2,
		UI_ELEM_MAP_3,
		UI_ELEM_FINISH_ICON,
		UI_ELEM_PLAYERS,
		UI_ELEM_FRIEND_ICON,
		UI_ELEM_PING,
		UI_ELEM_KEY_ICON,
		NUM_UI_ELEMS,
	};

	constexpr float ClickableIconSpace = 20.0f;

	static SColumn s_aCols[] = {
		{-1, -1, "", -1, 2.0f, {0}},
		{COL_FLAG_LOCK, -1, "", -1, 14.0f, {0}},
		{COL_FLAG_FAV, IServerBrowser::SORT_FAVORITES, "", -1, ClickableIconSpace, {0}},
		{COL_COMMUNITY, -1, "", -1, 28.0f, {0}},
		{COL_NAME, IServerBrowser::SORT_NAME, Localizable("Name"), 0, 50.0f, {0}},
		{COL_GAMETYPE, IServerBrowser::SORT_GAMETYPE, Localizable("Type"), 1, 50.0f, {0}},
		{COL_MAP, IServerBrowser::SORT_MAP, Localizable("Map"), 1, 120.0f + (Headers.w - 480) / 8, {0}},
		{COL_FRIENDS, IServerBrowser::SORT_NUMFRIENDS, "", 1, ClickableIconSpace, {0}},
		{COL_PLAYERS, IServerBrowser::SORT_NUMPLAYERS, Localizable("Players"), 1, 60.0f, {0}},
		{-1, -1, "", 1, 4.0f, {0}},
		{COL_PING, IServerBrowser::SORT_PING, Localizable("Ping"), 1, 40.0f, {0}},
	};

	const int NumCols = std::size(s_aCols);

	// do layout
	for(int i = 0; i < NumCols; i++)
	{
		if(s_aCols[i].m_Direction == -1)
		{
			Headers.VSplitLeft(s_aCols[i].m_Width, &s_aCols[i].m_Rect, &Headers);

			if(i + 1 < NumCols)
			{
				Headers.VSplitLeft(2.0f, nullptr, &Headers);
			}
		}
	}

	for(int i = NumCols - 1; i >= 0; i--)
	{
		if(s_aCols[i].m_Direction == 1)
		{
			Headers.VSplitRight(s_aCols[i].m_Width, &Headers, &s_aCols[i].m_Rect);
			Headers.VSplitRight(2.0f, &Headers, nullptr);
		}
	}

	for(auto &Col : s_aCols)
	{
		if(Col.m_Direction == 0)
			Col.m_Rect = Headers;
	}

	const bool PlayersOrPing = (g_Config.m_BrSort == IServerBrowser::SORT_NUMPLAYERS || g_Config.m_BrSort == IServerBrowser::SORT_PING);

	// do headers
	for(const auto &Col : s_aCols)
	{
		int Checked = g_Config.m_BrSort == Col.m_Sort;
		if(PlayersOrPing && g_Config.m_BrSortOrder == 2 && (Col.m_Sort == IServerBrowser::SORT_NUMPLAYERS || Col.m_Sort == IServerBrowser::SORT_PING))
			Checked = 2;

		if(DoButton_GridHeader(&Col.m_Id, Localize(Col.m_pCaption), Checked, &Col.m_Rect))
		{
			if(Col.m_Sort != -1)
			{
				if(g_Config.m_BrSort == Col.m_Sort)
					g_Config.m_BrSortOrder = (g_Config.m_BrSortOrder + 1) % (PlayersOrPing ? 3 : 2);
				else
					g_Config.m_BrSortOrder = 0;
				g_Config.m_BrSort = Col.m_Sort;
			}
		}

		if(Col.m_Id == COL_FRIENDS)
		{
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
			Ui()->DoLabel(&Col.m_Rect, FontIcon::HEART, 14.0f, TEXTALIGN_MC);
			TextRender()->SetRenderFlags(0);
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		}
		else if(Col.m_Id == COL_FLAG_FAV)
		{
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
			Ui()->DoLabel(&Col.m_Rect, FontIcon::STAR, 14.0f, TEXTALIGN_MC);
			TextRender()->SetRenderFlags(0);
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		}
	}

	const int NumServers = ServerBrowser()->NumSortedServers();
	static bool s_HadRows = false;
	static int64_t s_ListReveal = 0;
	if(NumServers > 0 && !s_HadRows)
		s_ListReveal = time_get();
	s_HadRows = NumServers > 0;
	const int64_t RevealStart = std::max(m_WindowTransition, s_ListReveal);

	// display important messages in the middle of the screen so no
	// users misses it
	{
		if(!ServerBrowser()->NumServers() && ServerBrowser()->IsGettingServerlist())
		{
			Ui()->DoLabel(&View, Localize("Getting server list from master server"), 16.0f, TEXTALIGN_MC);
		}
		else if(!ServerBrowser()->NumServers())
		{
			if(ServerBrowser()->GetCurrentType() == IServerBrowser::TYPE_LAN)
			{
				CUIRect Label, Button;
				View.HMargin((View.h - (16.0f + 18.0f + 8.0f)) / 2.0f, &Label);
				Label.HSplitTop(16.0f, &Label, &Button);
				Button.HSplitTop(8.0f, nullptr, &Button);
				Button.VMargin((Button.w - 320.0f) / 2.0f, &Button);
				char aBuf[128];
				str_format(aBuf, sizeof(aBuf), Localize("No local servers found (ports %d-%d)"), IServerBrowser::LAN_PORT_BEGIN, IServerBrowser::LAN_PORT_END);
				Ui()->DoLabel(&Label, aBuf, 16.0f, TEXTALIGN_MC);
				static CButtonContainer s_StartLocalServerButton;
				if(DoButton_Menu(&s_StartLocalServerButton, Localize("Start and connect to local server"), 0, &Button))
				{
					const bool WasRunning = GameClient()->m_LocalServer.IsServerRunning();
					if(WasRunning)
					{
						RefreshBrowserTab(true);
					}
					if(WasRunning || GameClient()->m_LocalServer.RunServer({}))
					{
						GameClient()->m_LocalServer.Connect();
					}
				}
			}
			else if(ServerBrowser()->IsServerlistError())
			{
				Ui()->DoLabel(&View, Localize("Could not get server list from master server"), 16.0f, TEXTALIGN_MC);
			}
			else
			{
				Ui()->DoLabel(&View, Localize("No servers found"), 16.0f, TEXTALIGN_MC);
			}
		}
		else if(ServerBrowser()->NumServers() && !NumServers)
		{
			CUIRect Label, ResetButton;
			View.HMargin((View.h - (16.0f + 18.0f + 8.0f)) / 2.0f, &Label);
			Label.HSplitTop(16.0f, &Label, &ResetButton);
			ResetButton.HSplitTop(8.0f, nullptr, &ResetButton);
			ResetButton.VMargin((ResetButton.w - 200.0f) / 2.0f, &ResetButton);
			Ui()->DoLabel(&Label, Localize("No servers match your filter criteria"), 16.0f, TEXTALIGN_MC);
			static CButtonContainer s_ResetButton;
			if(DoButton_Menu(&s_ResetButton, Localize("Reset filter"), 0, &ResetButton))
			{
				ResetServerbrowserFilters();
			}
		}
	}

	s_ListBox.SetActive(!Ui()->IsPopupOpen());
	s_ListBox.DoStart(ms_ListheaderHeight, NumServers, 1, 3, -1, &View, false);

	if(m_ServerBrowserShouldRevealSelection)
	{
		s_ListBox.ScrollToSelected();
		m_ServerBrowserShouldRevealSelection = false;
	}
	m_SelectedIndex = -1;

	const auto &&RenderBrowserIcons = [this](CUIElement::SUIElementRect &UIRect, CUIRect *pRect, const ColorRGBA &TextColor, const ColorRGBA &TextOutlineColor, const char *pText, int TextAlign, bool SmallFont = false) {
		const float FontSize = SmallFont ? 6.0f : 14.0f;
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
		TextRender()->TextColor(TextColor);
		TextRender()->TextOutlineColor(TextOutlineColor);
		Ui()->DoLabelStreamed(UIRect, pRect, pText, FontSize, TextAlign);
		TextRender()->TextOutlineColor(TextRender()->DefaultTextOutlineColor());
		TextRender()->TextColor(TextRender()->DefaultTextColor());
		TextRender()->SetRenderFlags(0);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	};

	std::vector<CUIElement *> &vpServerBrowserUiElements = m_avpServerBrowserUiElements[ServerBrowser()->GetCurrentType()];
	std::vector<char> &vServerbrowserElementIds = m_vServerbrowserElementIds[ServerBrowser()->GetCurrentType()];
	if(vpServerBrowserUiElements.size() < (size_t)NumServers)
	{
		vpServerBrowserUiElements.resize(NumServers, nullptr);
		vServerbrowserElementIds.resize(NumServers);
	}

	for(int i = 0; i < NumServers; i++)
	{
		const CServerInfo *pItem = ServerBrowser()->SortedGet(i);

		if(vpServerBrowserUiElements[i] == nullptr)
		{
			vpServerBrowserUiElements[i] = Ui()->GetNewUIElement(NUM_UI_ELEMS);
		}
		CUIElement *pUiElement = vpServerBrowserUiElements[i];

		const CListboxItem ListItem = s_ListBox.DoNextItem(&vServerbrowserElementIds[i], str_comp(pItem->m_aAddress, g_Config.m_UiServerAddress) == 0);
		if(ListItem.m_Selected)
			m_SelectedIndex = i;

		if(!ListItem.m_Visible)
		{
			// reset active item, if not visible
			if(Ui()->CheckActiveItem(&vServerbrowserElementIds[i]))
				Ui()->SetActiveItem(nullptr);

			// don't render invisible items
			continue;
		}

		const float FontSize = 12.0f;
		const int Row = std::clamp(static_cast<int>((ListItem.m_Rect.y - View.y) / std::max(1.0f, ListItem.m_Rect.h)), 0, 20);
		const float Progress = std::clamp((time_get() - RevealStart) / (0.20f * time_freq()) - Row * 0.025f, 0.0f, 1.0f);
		if(Progress <= 0.0f)
			continue;
		Ui()->m_DrawOpacity = UiAnimation::EaseIn(Progress);
		char aTemp[64];
		for(const auto &Col : s_aCols)
		{
			CUIRect Button;
			Button.x = Col.m_Rect.x;
			Button.y = ListItem.m_Rect.y + 5.0f * (1.0f - UiAnimation::EaseIn(Progress));
			Button.h = ListItem.m_Rect.h;
			Button.w = Col.m_Rect.w;

			const int Id = Col.m_Id;
			if(Id == COL_FLAG_LOCK)
			{
				if(pItem->m_Flags & SERVER_FLAG_PASSWORD)
				{
					RenderBrowserIcons(*pUiElement->Rect(UI_ELEM_LOCK_ICON), &Button, ColorRGBA(0.75f, 0.75f, 0.75f, 1.0f), TextRender()->DefaultTextOutlineColor(), FontIcon::LOCK, TEXTALIGN_MC);
				}
				else if(pItem->m_RequiresLogin)
				{
					RenderBrowserIcons(*pUiElement->Rect(UI_ELEM_KEY_ICON), &Button, ColorRGBA(0.75f, 0.75f, 0.75f, 1.0f), TextRender()->DefaultTextOutlineColor(), FontIcon::KEY, TEXTALIGN_MC);
				}
			}
			else if(Id == COL_FLAG_FAV)
			{
				if(pItem->m_Favorite != TRISTATE::NONE)
				{
					RenderBrowserIcons(*pUiElement->Rect(UI_ELEM_FAVORITE_ICON), &Button, ColorRGBA(1.0f, 0.85f, 0.3f, 1.0f), TextRender()->DefaultTextOutlineColor(), FontIcon::STAR, TEXTALIGN_MC);
				}
			}
			else if(Id == COL_COMMUNITY)
			{
				const CCommunity *pCommunity = ServerBrowser()->Community(pItem->m_aCommunityId);
				if(pCommunity != nullptr)
				{
					const CCommunityIcon *pIcon = m_CommunityIcons.Find(pCommunity->Id());
					if(pIcon != nullptr)
					{
						CUIRect CommunityIcon;
						Button.Margin(2.0f, &CommunityIcon);
						m_CommunityIcons.Render(pIcon, CommunityIcon, true);
						Ui()->DoButtonLogic(&pItem->m_aCommunityId, 0, &CommunityIcon, BUTTONFLAG_NONE);
						Ui()->DoToolTip(&pItem->m_aCommunityId, &CommunityIcon, pCommunity->Name());
					}
				}
			}
			else if(Id == COL_NAME)
			{
				SLabelProperties Props;
				Props.m_MaxWidth = Button.w;
				Props.m_StopAtEnd = true;
				Props.m_EnableWidthCheck = false;
				Props.m_pTooltipId = &vServerbrowserElementIds[i];
				bool Printed = false;
				if(g_Config.m_BrFilterString[0] && (pItem->m_QuickSearchHit & IServerBrowser::QUICK_SERVERNAME))
					Printed = PrintHighlighted(pItem->m_aName, [&](const char *pFilteredStr, const int FilterLen) {
						Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_NAME_1), &Button, pItem->m_aName, FontSize, TEXTALIGN_ML, Props, (int)(pFilteredStr - pItem->m_aName));
						TextRender()->TextColor(HIGHLIGHTED_TEXT_COLOR);
						Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_NAME_2), &Button, pFilteredStr, FontSize, TEXTALIGN_ML, Props, FilterLen, &pUiElement->Rect(UI_ELEM_NAME_1)->m_Cursor);
						TextRender()->TextColor(TextRender()->DefaultTextColor());
						Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_NAME_3), &Button, pFilteredStr + FilterLen, FontSize, TEXTALIGN_ML, Props, -1, &pUiElement->Rect(UI_ELEM_NAME_2)->m_Cursor);
					});
				if(!Printed)
					Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_NAME_1), &Button, pItem->m_aName, FontSize, TEXTALIGN_ML, Props);
			}
			else if(Id == COL_GAMETYPE)
			{
				SLabelProperties Props;
				Props.m_MaxWidth = Button.w;
				Props.m_StopAtEnd = true;
				Props.m_EnableWidthCheck = false;
				Props.m_pTooltipId = &vServerbrowserElementIds[i];
				if(g_Config.m_UiColorizeGametype)
				{
					TextRender()->TextColor(pItem->m_GametypeColor);
				}
				Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_GAMETYPE), &Button, pItem->m_aGameType, FontSize, TEXTALIGN_ML, Props);
				TextRender()->TextColor(TextRender()->DefaultTextColor());
			}
			else if(Id == COL_MAP)
			{
				{
					CUIRect Icon;
					Button.VMargin(4.0f, &Button);
					Button.VSplitLeft(Button.h, &Icon, &Button);
					if(g_Config.m_BrIndicateFinished && pItem->m_HasRank == CServerInfo::RANK_RANKED)
					{
						Icon.Margin(2.0f, &Icon);
						RenderBrowserIcons(*pUiElement->Rect(UI_ELEM_FINISH_ICON), &Icon, TextRender()->DefaultTextColor(), TextRender()->DefaultTextOutlineColor(), FontIcon::FLAG_CHECKERED, TEXTALIGN_MC);
					}
				}

				SLabelProperties Props;
				Props.m_MaxWidth = Button.w;
				Props.m_StopAtEnd = true;
				Props.m_EnableWidthCheck = false;
				Props.m_pTooltipId = &vServerbrowserElementIds[i];
				bool Printed = false;
				if(g_Config.m_BrFilterString[0] && (pItem->m_QuickSearchHit & IServerBrowser::QUICK_MAPNAME))
					Printed = PrintHighlighted(pItem->m_aMap, [&](const char *pFilteredStr, const int FilterLen) {
						Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_MAP_1), &Button, pItem->m_aMap, FontSize, TEXTALIGN_ML, Props, (int)(pFilteredStr - pItem->m_aMap));
						TextRender()->TextColor(HIGHLIGHTED_TEXT_COLOR);
						Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_MAP_2), &Button, pFilteredStr, FontSize, TEXTALIGN_ML, Props, FilterLen, &pUiElement->Rect(UI_ELEM_MAP_1)->m_Cursor);
						TextRender()->TextColor(TextRender()->DefaultTextColor());
						Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_MAP_3), &Button, pFilteredStr + FilterLen, FontSize, TEXTALIGN_ML, Props, -1, &pUiElement->Rect(UI_ELEM_MAP_2)->m_Cursor);
					});
				if(!Printed)
					Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_MAP_1), &Button, pItem->m_aMap, FontSize, TEXTALIGN_ML, Props);
			}
			else if(Id == COL_FRIENDS)
			{
				if(pItem->m_FriendState != IFriends::FRIEND_NO)
				{
					RenderBrowserIcons(*pUiElement->Rect(UI_ELEM_FRIEND_ICON), &Button, ColorRGBA(0.94f, 0.4f, 0.4f, 1.0f), TextRender()->DefaultTextOutlineColor(), FontIcon::HEART, TEXTALIGN_MC);

					if(pItem->m_FriendNum > 1)
					{
						str_format(aTemp, sizeof(aTemp), "%d", pItem->m_FriendNum);
						TextRender()->TextColor(0.94f, 0.8f, 0.8f, 1.0f);
						Ui()->DoLabel(&Button, aTemp, 9.0f, TEXTALIGN_MC);
						TextRender()->TextColor(TextRender()->DefaultTextColor());
					}
				}
			}
			else if(Id == COL_PLAYERS)
			{
				str_format(aTemp, sizeof(aTemp), "%i/%i", pItem->m_NumFilteredPlayers, ServerBrowser()->Max(*pItem));
				if(g_Config.m_BrFilterString[0] && (pItem->m_QuickSearchHit & IServerBrowser::QUICK_PLAYER))
				{
					TextRender()->TextColor(HIGHLIGHTED_TEXT_COLOR);
				}
				Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_PLAYERS), &Button, aTemp, FontSize, TEXTALIGN_MR);
				TextRender()->TextColor(TextRender()->DefaultTextColor());
			}
			else if(Id == COL_PING)
			{
				Button.VMargin(4.0f, &Button);
				FormatServerbrowserPing(aTemp, pItem);
				if(g_Config.m_UiColorizePing)
				{
					TextRender()->TextColor(CRenderTools::GetPingTextColor(pItem->m_Latency));
				}
				Ui()->DoLabelStreamed(*pUiElement->Rect(UI_ELEM_PING), &Button, aTemp, FontSize, TEXTALIGN_MR);
				TextRender()->TextColor(TextRender()->DefaultTextColor());
			}
		}
		Ui()->m_DrawOpacity = 1.0f;
	}

	const int NewSelected = s_ListBox.DoEnd();
	if(NewSelected != m_SelectedIndex)
	{
		m_SelectedIndex = NewSelected;
		if(m_SelectedIndex >= 0)
		{
			// select the new server
			const CServerInfo *pItem = ServerBrowser()->SortedGet(NewSelected);
			if(pItem)
			{
				str_copy(g_Config.m_UiServerAddress, pItem->m_aAddress);
				m_ServerBrowserShouldRevealSelection = true;
				g_Config.m_UiToolboxPage = UI_TOOLBOX_PAGE_INFO;
			}
		}
	}

	WasListboxItemActivated = s_ListBox.WasItemActivated();
}

void CMenus::RenderServerbrowserStatusBox(CUIRect StatusBox, bool WasListboxItemActivated)
{
	if(g_Config.m_ClReivMenus)
	{
		CUIRect Direct, Refresh;
		StatusBox.VSplitRight(StatusBox.h, &Direct, &Refresh);
		Direct.VSplitRight(7, &Direct, nullptr);
		static CButtonContainer s_Direct, s_Refresh;
		static SPopupMenuId s_DirectPopup;
		static bool s_FocusAddress = false;
		static char s_aDirectAddress[sizeof(g_Config.m_UiServerAddress)];
		static CLineInput s_Address(s_aDirectAddress, sizeof(s_aDirectAddress));
		if(ReivStyle::Bay::Button(Ui(), Graphics(), &s_Direct, Direct, Localize("By IP"), ReivStyle::Bay::ERole::Segment, "\uF0C1"))
		{
			s_FocusAddress = true;
			s_Address.Set(g_Config.m_UiServerAddress);
			const CUIRect &Screen = *Ui()->Screen();
			Ui()->DoPopupMenu(&s_DirectPopup, (Screen.w - 400.0f) / 2.0f, (Screen.h - 182.0f) / 2.0f, 400.0f, 182.0f, this, [](void *pContext, CUIRect View, bool Active) -> CUi::EPopupMenuFunctionResult {
					auto *pMenus = static_cast<CMenus *>(pContext);
					static CButtonContainer s_Close, s_Connect;
					auto *pUi = pMenus->Ui();
					auto *pGraphics = pMenus->Graphics();
					using namespace ReivStyle::Bay;
					View.Margin(-9, &View);
					SoftShadow(pGraphics, View, Large, 1);
					Panel(View, 1, Large);
					View.Margin(20, &View);
					CUIRect Heading, Address, Caption, Actions, Cancel, Join, Paste;
					View.HSplitTop(30, &Heading, &View);
					SLabelProperties Hint;
					pUi->DoLabel(&Heading, Localize("Direct connect"), 19, TEXTALIGN_ML);
					View.HSplitTop(10, nullptr, &View);
					View.HSplitTop(20, &Caption, &View);
					Hint.SetColor(ReivStyle::MUTED.WithMultipliedAlpha(pUi->m_DrawOpacity));
					pUi->DoLabel(&Caption, Localize("IP address or hostname"), 11, TEXTALIGN_ML, Hint);
					View.HSplitTop(32, &Address, &View);
					Address.VSplitRight(89, &Address, &Paste);
					Address.VSplitRight(7, &Address, nullptr);
					if(s_FocusAddress && Active)
					{
						pUi->SetActiveItem(&s_Address);
						s_Address.SelectAll();
						s_FocusAddress = false;
					}
					s_Address.SetEmptyText("127.0.0.1:8303");
					pUi->DoClearableEditBox(&s_Address, &Address, 12);
					static CButtonContainer s_Paste;
					if(Button(pUi, pGraphics, &s_Paste, Paste, Localize("Paste"), ERole::Segment))
					{
						const std::string Clipboard = pMenus->Input()->GetClipboardText();
						const char *pStart = str_utf8_skip_whitespaces(Clipboard.c_str());
						const std::string_view AddressText(pStart);
						s_Address.Set(std::string(AddressText.substr(0, AddressText.find_first_of(" \t\r\n"))).c_str());
						s_Address.SetCursorOffset(s_Address.GetLength());
						pUi->SetActiveItem(&s_Address);
					}
					View.HSplitBottom(35, nullptr, &Actions);
					Actions.VSplitRight(184, &Cancel, &Join);
					Cancel.VSplitRight(10, &Cancel, nullptr);
					const bool CloseClicked = Button(pUi, pGraphics, &s_Close, Cancel, Localize("Cancel"), ERole::Navigation);
					const auto Outline = pMenus->TextRender()->GetTextOutlineColor();
					pMenus->TextRender()->TextOutlineColor(Outline.WithAlpha(0));
					const bool ConnectClicked = Button(pUi, pGraphics, &s_Connect, Join, Localize("Connect"), ERole::Primary);
					pMenus->TextRender()->TextOutlineColor(Outline);
					if(CloseClicked)
						return CUi::POPUP_CLOSE_CURRENT;
					if(Active && (ConnectClicked || pMenus->Ui()->ConsumeHotkey(CUi::HOTKEY_ENTER)) && *str_utf8_skip_whitespaces(s_Address.GetString()))
					{
						pMenus->Connect(str_utf8_skip_whitespaces(s_Address.GetString()));
						return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
					}
					return CUi::POPUP_KEEP_OPEN; }, BrowserModal());
		}
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		Refresh.Draw(ReivStyle::TEXT.WithAlpha(0.06f + 0.08f * Ui()->ButtonHover(&s_Refresh)), IGraphics::CORNER_ALL, ReivStyle::Bay::Small);
		Ui()->DoLabel(&Refresh, "\uF021", 12.0f, TEXTALIGN_MC);
		const bool RefreshClicked = Ui()->DoButtonLogic(&s_Refresh, 0, &Refresh, BUTTONFLAG_LEFT);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		Ui()->DoToolTip(&s_Refresh, &Refresh, Localize("Refresh"));
		if(RefreshClicked || Input()->KeyPress(KEY_F5))
		{
			ServerBrowser()->Refresh(m_ReivServerView == 4 ? IServerBrowser::TYPE_LAN : IServerBrowser::TYPE_INTERNET);
		}
		if(WasListboxItemActivated && g_Config.m_UiServerAddress[0] && !Ui()->IsPopupOpen())
			Connect(g_Config.m_UiServerAddress);
		return;
	}
	// Render bar that shows the loading progression.
	// The bar is only shown while loading and fades out when it's done.
	CUIRect RefreshBar;
	StatusBox.HSplitTop(5.0f, &RefreshBar, &StatusBox);
	static float s_LoadingProgressionFadeEnd = 0.0f;
	if(ServerBrowser()->IsRefreshing() && ServerBrowser()->LoadingProgression() < 100)
	{
		s_LoadingProgressionFadeEnd = Client()->GlobalTime() + 2.0f;
	}
	const float LoadingProgressionTimeDiff = s_LoadingProgressionFadeEnd - Client()->GlobalTime();
	if(LoadingProgressionTimeDiff > 0.0f)
	{
		const float RefreshBarAlpha = std::min(LoadingProgressionTimeDiff, 0.8f);
		RefreshBar.h = 2.0f;
		RefreshBar.w *= ServerBrowser()->LoadingProgression() / 100.0f;
		RefreshBar.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, RefreshBarAlpha), IGraphics::CORNER_NONE, 0.0f);
	}

	TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
	TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
	const float SearchExcludeAddrStrMax = 130.0f;
	const float SearchIconWidth = TextRender()->TextWidth(16.0f, FontIcon::MAGNIFYING_GLASS);
	const float ExcludeIconWidth = TextRender()->TextWidth(16.0f, FontIcon::BAN);
	const float ExcludeSearchIconMax = std::max(SearchIconWidth, ExcludeIconWidth);
	TextRender()->SetRenderFlags(0);
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);

	CUIRect SearchInfoAndAddr, ServersAndConnect, ServersPlayersOnline, SearchAndInfo, ServerAddr, ConnectButtons;
	StatusBox.VSplitRight(135.0f, &SearchInfoAndAddr, &ServersAndConnect);
	if(SearchInfoAndAddr.w > 350.0f)
		SearchInfoAndAddr.VSplitLeft(350.0f, &SearchInfoAndAddr, nullptr);
	SearchInfoAndAddr.HSplitTop(40.0f, &SearchAndInfo, &ServerAddr);
	ServersAndConnect.HSplitTop(35.0f, &ServersPlayersOnline, &ConnectButtons);
	ConnectButtons.HSplitTop(5.0f, nullptr, &ConnectButtons);

	CUIRect QuickSearch, QuickExclude;
	SearchAndInfo.HSplitTop(20.0f, &QuickSearch, &QuickExclude);
	QuickSearch.Margin(2.0f, &QuickSearch);
	QuickExclude.Margin(2.0f, &QuickExclude);

	// render quick search
	{
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
		Ui()->DoLabel(&QuickSearch, FontIcon::MAGNIFYING_GLASS, 16.0f, TEXTALIGN_ML);
		TextRender()->SetRenderFlags(0);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		QuickSearch.VSplitLeft(ExcludeSearchIconMax, nullptr, &QuickSearch);
		QuickSearch.VSplitLeft(5.0f, nullptr, &QuickSearch);

		char aBufSearch[64];
		str_format(aBufSearch, sizeof(aBufSearch), "%s:", Localize("Search"));
		Ui()->DoLabel(&QuickSearch, aBufSearch, 14.0f, TEXTALIGN_ML);
		QuickSearch.VSplitLeft(SearchExcludeAddrStrMax, nullptr, &QuickSearch);
		QuickSearch.VSplitLeft(5.0f, nullptr, &QuickSearch);

		static CLineInput s_FilterInput(g_Config.m_BrFilterString, sizeof(g_Config.m_BrFilterString));
		static char s_aTooltipText[64];
		str_format(s_aTooltipText, sizeof(s_aTooltipText), "%s: \"solo; nameless tee; kobra 2\"", Localize("Example of usage"));
		Ui()->DoToolTip(&s_FilterInput, &QuickSearch, s_aTooltipText);
		if(!Ui()->IsPopupOpen() && Input()->KeyPress(KEY_F) && Input()->ModifierIsPressed())
		{
			Ui()->SetActiveItem(&s_FilterInput);
			s_FilterInput.SelectAll();
		}
		if(Ui()->DoClearableEditBox(&s_FilterInput, &QuickSearch, 12.0f))
			Client()->ServerBrowserUpdate();
	}

	// render quick exclude
	{
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
		Ui()->DoLabel(&QuickExclude, FontIcon::BAN, 16.0f, TEXTALIGN_ML);
		TextRender()->SetRenderFlags(0);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		QuickExclude.VSplitLeft(ExcludeSearchIconMax, nullptr, &QuickExclude);
		QuickExclude.VSplitLeft(5.0f, nullptr, &QuickExclude);

		char aBufExclude[64];
		str_format(aBufExclude, sizeof(aBufExclude), "%s:", Localize("Exclude"));
		Ui()->DoLabel(&QuickExclude, aBufExclude, 14.0f, TEXTALIGN_ML);
		QuickExclude.VSplitLeft(SearchExcludeAddrStrMax, nullptr, &QuickExclude);
		QuickExclude.VSplitLeft(5.0f, nullptr, &QuickExclude);

		static CLineInput s_ExcludeInput(g_Config.m_BrExcludeString, sizeof(g_Config.m_BrExcludeString));
		static char s_aTooltipText[64];
		str_format(s_aTooltipText, sizeof(s_aTooltipText), "%s: \"CHN; [A]\"", Localize("Example of usage"));
		Ui()->DoToolTip(&s_ExcludeInput, &QuickSearch, s_aTooltipText);
		if(!Ui()->IsPopupOpen() && Input()->KeyPress(KEY_X) && Input()->ShiftIsPressed() && Input()->ModifierIsPressed())
		{
			Ui()->SetActiveItem(&s_ExcludeInput);
			s_ExcludeInput.SelectAll();
		}
		if(Ui()->DoClearableEditBox(&s_ExcludeInput, &QuickExclude, 12.0f))
			Client()->ServerBrowserUpdate();
	}

	// render status
	{
		CUIRect ServersOnline, PlayersOnline;
		ServersPlayersOnline.HSplitMid(&PlayersOnline, &ServersOnline);

		char aBuf[128];
		if(ServerBrowser()->NumServers() != 1)
			str_format(aBuf, sizeof(aBuf), Localize("%d of %d servers"), ServerBrowser()->NumSortedServers(), ServerBrowser()->NumServers());
		else
			str_format(aBuf, sizeof(aBuf), Localize("%d of %d server"), ServerBrowser()->NumSortedServers(), ServerBrowser()->NumServers());
		Ui()->DoLabel(&ServersOnline, aBuf, 12.0f, TEXTALIGN_MR);

		if(ServerBrowser()->NumSortedPlayers() != 1)
			str_format(aBuf, sizeof(aBuf), Localize("%d players"), ServerBrowser()->NumSortedPlayers());
		else
			str_format(aBuf, sizeof(aBuf), Localize("%d player"), ServerBrowser()->NumSortedPlayers());
		Ui()->DoLabel(&PlayersOnline, aBuf, 12.0f, TEXTALIGN_MR);
	}

	// address info
	{
		CUIRect ServerAddrLabel, ServerAddrEditBox;
		ServerAddr.Margin(2.0f, &ServerAddr);
		ServerAddr.VSplitLeft(SearchExcludeAddrStrMax + 5.0f + ExcludeSearchIconMax + 5.0f, &ServerAddrLabel, &ServerAddrEditBox);

		Ui()->DoLabel(&ServerAddrLabel, Localize("Server address:"), 14.0f, TEXTALIGN_ML);
		static CLineInput s_ServerAddressInput(g_Config.m_UiServerAddress, sizeof(g_Config.m_UiServerAddress));
		if(Ui()->DoClearableEditBox(&s_ServerAddressInput, &ServerAddrEditBox, 12.0f))
			m_ServerBrowserShouldRevealSelection = true;
	}

	// buttons
	{
		CUIRect ButtonRefresh, ButtonConnect;
		ConnectButtons.VSplitMid(&ButtonRefresh, &ButtonConnect, 5.0f);

		// refresh button
		{
			char aLabelBuf[32] = {0};
			const auto &&RefreshLabelFunc = [this, aLabelBuf]() mutable {
				if(ServerBrowser()->IsRefreshing() || ServerBrowser()->IsGettingServerlist())
					str_format(aLabelBuf, sizeof(aLabelBuf), "%s%s", FontIcon::ARROW_ROTATE_RIGHT, FontIcon::ELLIPSIS);
				else
					str_copy(aLabelBuf, FontIcon::ARROW_ROTATE_RIGHT);
				return aLabelBuf;
			};

			SMenuButtonProperties Props;
			Props.m_HintRequiresStringCheck = true;
			Props.m_UseIconFont = true;

			static CButtonContainer s_RefreshButton;
			if(Ui()->DoButton_Menu(m_RefreshButton, &s_RefreshButton, RefreshLabelFunc, &ButtonRefresh, Props) || (!Ui()->IsPopupOpen() && (Input()->KeyPress(KEY_F5) || (Input()->KeyPress(KEY_R) && Input()->ModifierIsPressed()))))
			{
				RefreshBrowserTab(true);
			}
		}

		// connect button
		{
			const auto &&ConnectLabelFunc = []() { return FontIcon::RIGHT_TO_BRACKET; };

			SMenuButtonProperties Props;
			Props.m_UseIconFont = true;
			Props.m_Color = ColorRGBA(0.5f, 1.0f, 0.5f, 0.5f);

			static CButtonContainer s_ConnectButton;
			if(Ui()->DoButton_Menu(m_ConnectButton, &s_ConnectButton, ConnectLabelFunc, &ButtonConnect, Props) || WasListboxItemActivated || (!Ui()->IsPopupOpen() && Ui()->ConsumeHotkey(CUi::HOTKEY_ENTER)))
			{
				Connect(g_Config.m_UiServerAddress);
			}
		}
	}
}

void CMenus::Connect(const char *pAddress)
{
	if(Client()->State() == IClient::STATE_ONLINE && GameClient()->CurrentRaceTime() / 60 >= g_Config.m_ClConfirmDisconnectTime && g_Config.m_ClConfirmDisconnectTime >= 0)
	{
		// The popup is only rendered while the menus are active
		SetActive(true);
		str_copy(m_aNextServer, pAddress);
		PopupConfirm(Localize("Disconnect"), Localize("Are you sure that you want to disconnect and switch to a different server?"), Localize("Yes"), Localize("No"), &CMenus::PopupConfirmSwitchServer);
	}
	else
	{
		Client()->Connect(pAddress);
	}
}

void CMenus::PopupConfirmSwitchServer()
{
	Client()->Connect(m_aNextServer);
}

void CMenus::RenderServerbrowserFilters(CUIRect View)
{
	if(g_Config.m_ClReivMenus)
	{
		using namespace ReivStyle::Bay;
		static CButtonContainer s_aTabs[3], s_Reset, s_aSpecial[2];
		static int s_Tab = 0;
		const char *apTabs[] = {Localize("General"), Localize("Search"), Localize("Countries")};
		s_Tab = Tabs(Ui(), View, s_aTabs, apTabs, s_Tab);
		CUIRect Reset;
		View.HSplitBottom(30, &View, &Reset);
		if(Button(Ui(), Graphics(), &s_Reset, Reset, Localize("Reset filter"), ERole::Segment))
		{
			ResetServerbrowserFilters();
			m_ReivServerView = 0;
			Client()->ServerBrowserUpdate();
		}
		auto Toggle = [&](int &Value, const char *pLabel) {
			CUIRect Line = SettingRow(View, 34);
			Line.HMargin(6, &Line);
			if(!DoButton_CheckBox(&Value, pLabel, Value, &Line))
				return false;
			Value ^= 1;
			Client()->ServerBrowserUpdate();
			return true;
		};
		if(s_Tab == 0)
		{
			Toggle(g_Config.m_BrFilterEmpty, Localize("Has people playing"));
			Toggle(g_Config.m_BrFilterFull, Localize("Server not full"));
			Toggle(g_Config.m_BrFilterPw, Localize("No password"));
			Toggle(g_Config.m_BrFilterLogin, Localize("No login required"));
			Toggle(g_Config.m_BrFilterFriends, Localize("Show friends only"));
			Toggle(g_Config.m_BrFilterSpectators, Localize("Count players only"));
			Toggle(g_Config.m_BrFilterConnectingPlayers, Localize("Filter connecting players"));
			View.HSplitTop(10, nullptr, &View);
			CUIRect Actions, Left, Right;
			View.HSplitTop(30, &Actions, &View);
			Actions.VSplitMid(&Left, &Right, 8);
			if(Button(Ui(), Graphics(), &s_aSpecial[0], Left, Localize("Unfinished maps"), m_ReivServerView == 5 ? ERole::Selected : ERole::Segment))
				m_ReivServerView = m_ReivServerView == 5 ? 0 : 5;
			if(Button(Ui(), Graphics(), &s_aSpecial[1], Right, Localize("Servers with Reiv players"), m_ReivServerView == 6 ? ERole::Selected : ERole::Segment))
				m_ReivServerView = m_ReivServerView == 6 ? 0 : 6;
		}
		else if(s_Tab == 1)
		{
			static CLineInput s_Exclude(g_Config.m_BrExcludeString, sizeof(g_Config.m_BrExcludeString));
			static CLineInput s_Mode(g_Config.m_BrFilterGametype, sizeof(g_Config.m_BrFilterGametype));
			static CLineInput s_Address(g_Config.m_BrFilterServerAddress, sizeof(g_Config.m_BrFilterServerAddress));
			auto Field = [&](CLineInput &InputField, const char *pText) {
				CUIRect Line = SettingRow(View, 48), Label;
				Line.VSplitLeft(140, &Label, &Line);
				Ui()->DoLabel(&Label, pText, 12, TEXTALIGN_ML);
				Line.HMargin(10, &Line);
				if(Ui()->DoClearableEditBox(&InputField, &Line, 12))
					Client()->ServerBrowserUpdate();
			};
			Field(s_Exclude, Localize("Exclude"));
			Field(s_Address, Localize("Server address:"));
			Field(s_Mode, Localize("Game types:"));
			Toggle(g_Config.m_BrFilterGametypeStrict, Localize("Strict gametype filter"));
			if(ServerBrowser()->CommunityCache().AnyRanksAvailable())
			{
				if(Toggle(g_Config.m_BrIndicateFinished, Localize("Indicate map finish")) && g_Config.m_BrIndicateFinished)
					ServerBrowser()->Refresh(ServerBrowser()->GetCurrentType());
				if(g_Config.m_BrIndicateFinished)
					Toggle(g_Config.m_BrFilterUnfinishedMap, Localize("Unfinished map"));
				else
					g_Config.m_BrFilterUnfinishedMap = 0;
			}
		}
		else
		{
			CUIRect Button;
			// player country
			{
				CUIRect Flag;
				View.HSplitTop(24.0f, &Button, &View);
				Button.VSplitRight(60.0f, &Button, &Flag);
				if(DoButton_CheckBox(&g_Config.m_BrFilterCountry, Localize("Player country:"), g_Config.m_BrFilterCountry, &Button))
					g_Config.m_BrFilterCountry ^= 1;

				const float OldWidth = Flag.w;
				Flag.w = Flag.h * 2.0f;
				Flag.x += (OldWidth - Flag.w) / 2.0f;
				GameClient()->m_CountryFlags.Render(g_Config.m_BrFilterCountryIndex, ColorRGBA(1.0f, 1.0f, 1.0f, Ui()->HotItem() == &g_Config.m_BrFilterCountryIndex ? 1.0f : (g_Config.m_BrFilterCountry ? 0.9f : 0.5f)), Flag.x, Flag.y, Flag.w, Flag.h);

				if(Ui()->DoButtonLogic(&g_Config.m_BrFilterCountryIndex, 0, &Flag, BUTTONFLAG_LEFT))
				{
					static SPopupMenuId s_PopupCountryId;
					static SPopupCountrySelectionContext s_PopupCountryContext;
					s_PopupCountryContext.m_pMenus = this;
					s_PopupCountryContext.m_Selection = g_Config.m_BrFilterCountryIndex;
					s_PopupCountryContext.m_New = true;
					Ui()->DoPopupMenu(&s_PopupCountryId, Flag.x, Flag.y + Flag.h, 490, 210, &s_PopupCountryContext, PopupCountrySelection);
				}
			}

			if(ServerBrowser()->CommunityCache().CountriesTypesFilterAvailable())
			{
				CUIRect Caption, Grid;
				View.HSplitTop(31, &Caption, &View);
				Ui()->DoLabel(&Caption, Localize("Countries"), 14, TEXTALIGN_ML);
				View.HSplitTop(108, &Grid, &View);
				RenderServerbrowserCountriesFilter(Grid);
				View.HSplitTop(31, &Caption, &View);
				Ui()->DoLabel(&Caption, Localize("Types"), 14, TEXTALIGN_ML);
				View.HSplitBottom(8, &View, nullptr);
				RenderServerbrowserTypesFilter(View);
			}
		}
		return;
	}

	const float RowHeight = 18.0f;
	const float FontSize = (RowHeight - 4.0f) * CUi::ms_FontmodHeight; // based on DoButton_CheckBox

	View.Margin(5.0f, &View);

	CUIRect Button, ResetButton;
	View.HSplitBottom(RowHeight, &View, &ResetButton);
	View.HSplitBottom(3.0f, &View, nullptr);

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterEmpty, Localize("Has people playing"), g_Config.m_BrFilterEmpty, &Button))
		g_Config.m_BrFilterEmpty ^= 1;

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterSpectators, Localize("Count players only"), g_Config.m_BrFilterSpectators, &Button))
		g_Config.m_BrFilterSpectators ^= 1;

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterFull, Localize("Server not full"), g_Config.m_BrFilterFull, &Button))
		g_Config.m_BrFilterFull ^= 1;

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterFriends, Localize("Show friends only"), g_Config.m_BrFilterFriends, &Button))
		g_Config.m_BrFilterFriends ^= 1;

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterPw, Localize("No password"), g_Config.m_BrFilterPw, &Button))
		g_Config.m_BrFilterPw ^= 1;

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterLogin, Localize("No login required"), g_Config.m_BrFilterLogin, &Button))
		g_Config.m_BrFilterLogin ^= 1;

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterGametypeStrict, Localize("Strict gametype filter"), g_Config.m_BrFilterGametypeStrict, &Button))
		g_Config.m_BrFilterGametypeStrict ^= 1;

	View.HSplitTop(3.0f, nullptr, &View);
	View.HSplitTop(RowHeight, &Button, &View);
	Ui()->DoLabel(&Button, Localize("Game types:"), FontSize, TEXTALIGN_ML);
	Button.VSplitRight(60.0f, nullptr, &Button);
	static CLineInput s_GametypeInput(g_Config.m_BrFilterGametype, sizeof(g_Config.m_BrFilterGametype));
	if(Ui()->DoEditBox(&s_GametypeInput, &Button, FontSize))
		Client()->ServerBrowserUpdate();

	// server address
	View.HSplitTop(6.0f, nullptr, &View);
	View.HSplitTop(RowHeight, &Button, &View);
	View.HSplitTop(6.0f, nullptr, &View);
	Ui()->DoLabel(&Button, Localize("Server address:"), FontSize, TEXTALIGN_ML);
	Button.VSplitRight(60.0f, nullptr, &Button);
	static CLineInput s_FilterServerAddressInput(g_Config.m_BrFilterServerAddress, sizeof(g_Config.m_BrFilterServerAddress));
	if(Ui()->DoEditBox(&s_FilterServerAddressInput, &Button, FontSize))
		Client()->ServerBrowserUpdate();

	// player country
	{
		CUIRect Flag;
		View.HSplitTop(RowHeight, &Button, &View);
		Button.VSplitRight(60.0f, &Button, &Flag);
		if(DoButton_CheckBox(&g_Config.m_BrFilterCountry, Localize("Player country:"), g_Config.m_BrFilterCountry, &Button))
			g_Config.m_BrFilterCountry ^= 1;

		const float OldWidth = Flag.w;
		Flag.w = Flag.h * 2.0f;
		Flag.x += (OldWidth - Flag.w) / 2.0f;
		GameClient()->m_CountryFlags.Render(g_Config.m_BrFilterCountryIndex, ColorRGBA(1.0f, 1.0f, 1.0f, Ui()->HotItem() == &g_Config.m_BrFilterCountryIndex ? 1.0f : (g_Config.m_BrFilterCountry ? 0.9f : 0.5f)), Flag.x, Flag.y, Flag.w, Flag.h);

		if(Ui()->DoButtonLogic(&g_Config.m_BrFilterCountryIndex, 0, &Flag, BUTTONFLAG_LEFT))
		{
			static SPopupMenuId s_PopupCountryId;
			static SPopupCountrySelectionContext s_PopupCountryContext;
			s_PopupCountryContext.m_pMenus = this;
			s_PopupCountryContext.m_Selection = g_Config.m_BrFilterCountryIndex;
			s_PopupCountryContext.m_New = true;
			Ui()->DoPopupMenu(&s_PopupCountryId, Flag.x, Flag.y + Flag.h, 490, 210, &s_PopupCountryContext, PopupCountrySelection);
		}
	}

	View.HSplitTop(RowHeight, &Button, &View);
	if(DoButton_CheckBox(&g_Config.m_BrFilterConnectingPlayers, Localize("Filter connecting players"), g_Config.m_BrFilterConnectingPlayers, &Button))
		g_Config.m_BrFilterConnectingPlayers ^= 1;

	// map finish filters
	if(ServerBrowser()->CommunityCache().AnyRanksAvailable())
	{
		View.HSplitTop(RowHeight, &Button, &View);
		if(DoButton_CheckBox(&g_Config.m_BrIndicateFinished, Localize("Indicate map finish"), g_Config.m_BrIndicateFinished, &Button))
		{
			g_Config.m_BrIndicateFinished ^= 1;
			if(g_Config.m_BrIndicateFinished)
				ServerBrowser()->Refresh(ServerBrowser()->GetCurrentType());
		}

		if(g_Config.m_BrIndicateFinished)
		{
			View.HSplitTop(RowHeight, &Button, &View);
			if(DoButton_CheckBox(&g_Config.m_BrFilterUnfinishedMap, Localize("Unfinished map"), g_Config.m_BrFilterUnfinishedMap, &Button))
				g_Config.m_BrFilterUnfinishedMap ^= 1;
		}
		else
		{
			g_Config.m_BrFilterUnfinishedMap = 0;
		}
	}

	// countries and types filters
	if(ServerBrowser()->CommunityCache().CountriesTypesFilterAvailable())
	{
		const ColorRGBA ColorActive = ColorRGBA(0.0f, 0.0f, 0.0f, 0.3f);
		const ColorRGBA ColorInactive = ColorRGBA(0.0f, 0.0f, 0.0f, 0.15f);

		CUIRect TabContents, CountriesTab, TypesTab;
		View.HSplitTop(6.0f, nullptr, &View);
		View.HSplitTop(19.0f, &Button, &View);
		View.HSplitTop(std::min(4.0f * 22.0f, View.h), &TabContents, &View);
		Button.VSplitMid(&CountriesTab, &TypesTab);
		TabContents.Draw(ColorActive, IGraphics::CORNER_B, 4.0f);

		enum EFilterTab
		{
			FILTERTAB_COUNTRIES = 0,
			FILTERTAB_TYPES,
		};
		static EFilterTab s_ActiveTab = FILTERTAB_COUNTRIES;

		static CButtonContainer s_CountriesButton;
		if(DoButton_MenuTab(&s_CountriesButton, Localize("Countries"), s_ActiveTab == FILTERTAB_COUNTRIES, &CountriesTab, IGraphics::CORNER_TL, nullptr, &ColorInactive, &ColorActive, nullptr, 4.0f))
		{
			s_ActiveTab = FILTERTAB_COUNTRIES;
		}

		static CButtonContainer s_TypesButton;
		if(DoButton_MenuTab(&s_TypesButton, Localize("Types"), s_ActiveTab == FILTERTAB_TYPES, &TypesTab, IGraphics::CORNER_TR, nullptr, &ColorInactive, &ColorActive, nullptr, 4.0f))
		{
			s_ActiveTab = FILTERTAB_TYPES;
		}

		if(s_ActiveTab == FILTERTAB_COUNTRIES)
		{
			RenderServerbrowserCountriesFilter(TabContents);
		}
		else if(s_ActiveTab == FILTERTAB_TYPES)
		{
			RenderServerbrowserTypesFilter(TabContents);
		}
	}

	static CButtonContainer s_ResetButton;
	if(DoButton_Menu(&s_ResetButton, Localize("Reset filter"), 0, &ResetButton))
	{
		ResetServerbrowserFilters();
	}
}

void CMenus::ResetServerbrowserFilters()
{
	g_Config.m_BrFilterString[0] = '\0';
	g_Config.m_BrExcludeString[0] = '\0';
	g_Config.m_BrFilterFull = 0;
	g_Config.m_BrFilterEmpty = 0;
	g_Config.m_BrFilterSpectators = 0;
	g_Config.m_BrFilterFriends = 0;
	g_Config.m_BrFilterCountry = 0;
	g_Config.m_BrFilterCountryIndex = DefaultConfig::BrFilterCountryIndex;
	g_Config.m_BrFilterPw = 0;
	g_Config.m_BrFilterGametype[0] = '\0';
	g_Config.m_BrFilterGametypeStrict = 0;
	g_Config.m_BrFilterConnectingPlayers = 1;
	g_Config.m_BrFilterServerAddress[0] = '\0';
	g_Config.m_BrFilterLogin = true;

	if(g_Config.m_UiPage != PAGE_LAN)
	{
		if(ServerBrowser()->CommunityCache().AnyRanksAvailable())
		{
			g_Config.m_BrFilterUnfinishedMap = 0;
		}
		if(g_Config.m_UiPage == PAGE_INTERNET || g_Config.m_UiPage == PAGE_FAVORITES)
		{
			ServerBrowser()->CommunitiesFilter().Clear();
		}
		ServerBrowser()->CountriesFilter().Clear();
		ServerBrowser()->TypesFilter().Clear();
		UpdateCommunityCache(true);
	}

	Client()->ServerBrowserUpdate();
}

void CMenus::RenderServerbrowserDDNetFilter(CUIRect View,
	IFilterList &Filter,
	float ItemHeight, int MaxItems, int ItemsPerRow,
	CScrollRegion &ScrollRegion, std::vector<unsigned char> &vItemIds,
	bool UpdateCommunityCacheOnChange,
	const std::function<const char *(int ItemIndex)> &GetItemName,
	const std::function<void(int ItemIndex, CUIRect Item, const void *pItemId, bool Active)> &RenderItem)
{
	vItemIds.resize(MaxItems);

	CScrollRegionParams ScrollParams;
	ScrollParams.m_ScrollbarThickness = 10.0f;
	ScrollParams.m_ScrollbarMargin = 3.0f;
	ScrollParams.m_ScrollUnit = 2.0f * ItemHeight;
	ScrollRegion.Begin(&View, &ScrollParams);

	CUIRect Row;
	int ColumnIndex = 0;
	for(int ItemIndex = 0; ItemIndex < MaxItems; ++ItemIndex)
	{
		CUIRect Item;
		if(ColumnIndex == 0)
			View.HSplitTop(ItemHeight, &Row, &View);
		Row.VSplitLeft(View.w / ItemsPerRow, &Item, &Row);
		ColumnIndex = (ColumnIndex + 1) % ItemsPerRow;
		if(!ScrollRegion.AddRect(Item))
			continue;

		const void *pItemId = &vItemIds[ItemIndex];
		const char *pName = GetItemName(ItemIndex);
		const bool Active = !Filter.Filtered(pName);

		const int Click = Ui()->DoButtonLogic(pItemId, 0, &Item, BUTTONFLAG_ALL);
		if(Click == 1 || Click == 2)
		{
			// left/right click to toggle filter
			if(Filter.Empty())
			{
				if(Click == 1)
				{
					// Left click: when all are active, only activate one and none
					for(int j = 0; j < MaxItems; ++j)
					{
						if(const char *pItemName = GetItemName(j);
							j != ItemIndex &&
							!((&Filter == &ServerBrowser()->CountriesFilter() && str_comp(pItemName, IServerBrowser::COMMUNITY_COUNTRY_NONE) == 0) ||
								(&Filter == &ServerBrowser()->TypesFilter() && str_comp(pItemName, IServerBrowser::COMMUNITY_TYPE_NONE) == 0)))
							Filter.Add(pItemName);
					}
				}
				else if(Click == 2)
				{
					// Right click: when all are active, only deactivate one
					if(MaxItems >= 2)
					{
						Filter.Add(GetItemName(ItemIndex));
					}
				}
			}
			else
			{
				bool AllFilteredExceptUs = true;
				for(int j = 0; j < MaxItems; ++j)
				{
					if(const char *pItemName = GetItemName(j);
						j != ItemIndex && !Filter.Filtered(pItemName) &&
						!((&Filter == &ServerBrowser()->CountriesFilter() && str_comp(pItemName, IServerBrowser::COMMUNITY_COUNTRY_NONE) == 0) ||
							(&Filter == &ServerBrowser()->TypesFilter() && str_comp(pItemName, IServerBrowser::COMMUNITY_TYPE_NONE) == 0)))
					{
						AllFilteredExceptUs = false;
						break;
					}
				}
				// When last one is removed, re-enable all currently selectable items.
				// Don't use Clear, to avoid enabling also currently unselectable items.
				if(AllFilteredExceptUs && Active)
				{
					for(int j = 0; j < MaxItems; ++j)
					{
						Filter.Remove(GetItemName(j));
					}
				}
				else if(Active)
				{
					Filter.Add(pName);
				}
				else
				{
					Filter.Remove(pName);
				}
			}

			Client()->ServerBrowserUpdate();
			if(UpdateCommunityCacheOnChange)
				UpdateCommunityCache(true);
		}
		else if(Click == 3)
		{
			// middle click to reset (re-enable all currently selectable items)
			for(int j = 0; j < MaxItems; ++j)
			{
				Filter.Remove(GetItemName(j));
			}
			Client()->ServerBrowserUpdate();
			if(UpdateCommunityCacheOnChange)
				UpdateCommunityCache(true);
		}

		if(Ui()->HotItem() == pItemId && !ScrollRegion.Animating())
			Item.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.33f), IGraphics::CORNER_ALL, 2.0f);
		RenderItem(ItemIndex, Item, pItemId, Active);
	}

	ScrollRegion.End();
}

namespace
{
	constexpr float COMMUNITY_TITLE_HEIGHT = 19.0f;
	constexpr float COMMUNITY_ITEM_HEIGHT = 13.0f;
	constexpr float COMMUNITY_ITEM_SPACING = 2.0f;
	constexpr float COMMUNITY_ROW_HEIGHT = COMMUNITY_ITEM_HEIGHT + 2.0f * COMMUNITY_ITEM_SPACING;
	constexpr int COMMUNITY_VISIBLE_ROWS = 4;
}

void CMenus::RenderServerbrowserCommunitiesFilter(CUIRect View)
{
	CUIRect Tab;
	View.HSplitTop(COMMUNITY_TITLE_HEIGHT, &Tab, &View);
	if(g_Config.m_ClReivMenus)
	{
		Tab.VMargin(4.0f, &Tab);
		Ui()->DoLabel(&Tab, Localize("Communities"), 10.0f, TEXTALIGN_ML);
	}
	else
	{
		Tab.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.3f), IGraphics::CORNER_T, 4.0f);
		Ui()->DoLabel(&Tab, Localize("Communities"), 12.0f, TEXTALIGN_MC);
		View.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.15f), IGraphics::CORNER_B, 4.0f);
	}

	const int MaxEntries = ServerBrowser()->Communities().size();
	if(MaxEntries == 0)
	{
		CUIRect ErrorLabel;
		View.Margin(5.0f, &ErrorLabel);
		SLabelProperties ErrorLabelProps;
		ErrorLabelProps.m_MaxWidth = ErrorLabel.w;
		ErrorLabelProps.SetColor(ColorRGBA(1.0f, 0.0f, 0.0f, 1.0f));
		Ui()->DoLabel(&ErrorLabel, Localize("Error loading communities"), 10.0f, TEXTALIGN_MC, ErrorLabelProps);
		return;
	}

	const int EntriesPerRow = 1;

	static CScrollRegion s_ScrollRegion;
	static std::vector<unsigned char> s_vItemIds;
	static std::vector<unsigned char> s_vFavoriteButtonIds;

	const float Spacing = COMMUNITY_ITEM_SPACING;

	const auto &&GetItemName = [&](int ItemIndex) {
		return ServerBrowser()->Communities()[ItemIndex].Id();
	};
	const auto &&RenderItem = [&](int ItemIndex, CUIRect Item, const void *pItemId, bool Active) {
		const auto &Community = ServerBrowser()->Communities()[ItemIndex];
		const float Alpha = (Active ? 0.9f : 0.2f) + (Ui()->HotItem() == pItemId ? 0.1f : 0.0f);

		CUIRect Icon, NameLabel, PlayerCountIcon, PlayerCountLabel, FavoriteButton;
		if(!g_Config.m_ClReivMenus)
			Item.VSplitRight(Item.h, &Item, &FavoriteButton);
		Item.HMargin(Spacing, &Item);
		Item.VSplitLeft(Spacing, nullptr, &Item);
		Item.VSplitRight(1.0f, &Item, nullptr);
		Item.VSplitLeft(Item.h * 2.0f, &Icon, &NameLabel);
		NameLabel.VSplitLeft(Spacing, nullptr, &NameLabel);
		NameLabel.VSplitRight(8.0f, &NameLabel, &PlayerCountIcon);
		NameLabel.VSplitRight(25.0f, &NameLabel, &PlayerCountLabel);

		const char *pItemName = Community.Id();
		const CCommunityIcon *pIcon = m_CommunityIcons.Find(pItemName);
		if(pIcon != nullptr)
		{
			m_CommunityIcons.Render(pIcon, Icon, Active);
		}

		TextRender()->TextColor(1.0f, 1.0f, 1.0f, Alpha);
		Ui()->DoLabel(&NameLabel, Community.Name(), NameLabel.h * CUi::ms_FontmodHeight, TEXTALIGN_ML);
		char aNumPlayersLabel[8];
		str_format(aNumPlayersLabel, sizeof(aNumPlayersLabel), "%d", Community.NumPlayers());
		Ui()->DoLabel(&PlayerCountLabel, aNumPlayersLabel, 7.0f, TEXTALIGN_MR);
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		Ui()->DoLabel(&PlayerCountIcon, FontIcon::USER, 7.0f, TEXTALIGN_MC);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		TextRender()->TextColor(TextRender()->DefaultTextColor());

		if(g_Config.m_ClReivMenus)
			return;
		const bool Favorite = ServerBrowser()->FavoriteCommunitiesFilter().Filtered(pItemName);
		if(DoButton_Favorite(&s_vFavoriteButtonIds[ItemIndex], pItemId, Favorite, &FavoriteButton))
		{
			if(Favorite)
			{
				ServerBrowser()->FavoriteCommunitiesFilter().Remove(pItemName);
			}
			else
			{
				ServerBrowser()->FavoriteCommunitiesFilter().Add(pItemName);
			}
		}
		Ui()->DoToolTip(&s_vFavoriteButtonIds[ItemIndex], &FavoriteButton,
			Favorite ? Localize("Click to remove this community from your favorites.") : Localize("Click to add this community to your favorites."));
	};

	s_vFavoriteButtonIds.resize(MaxEntries);
	RenderServerbrowserDDNetFilter(View, ServerBrowser()->CommunitiesFilter(), COMMUNITY_ROW_HEIGHT, MaxEntries, EntriesPerRow, s_ScrollRegion, s_vItemIds, true, GetItemName, RenderItem);
}

void CMenus::RenderServerbrowserCountriesFilter(CUIRect View)
{
	const int MaxEntries = ServerBrowser()->CommunityCache().SelectableCountries().size();
	const int EntriesPerRow = MaxEntries > 8 ? 5 : 4;

	static CScrollRegion s_ScrollRegion;
	static std::vector<unsigned char> s_vItemIds;

	const float ItemHeight = 18.0f;
	const float Spacing = 2.0f;

	const auto &&GetItemName = [&](int ItemIndex) {
		return ServerBrowser()->CommunityCache().SelectableCountries()[ItemIndex]->Name();
	};
	const auto &&RenderItem = [&](int ItemIndex, CUIRect Item, const void *pItemId, bool Active) {
		Item.Margin(Spacing, &Item);
		const float OldWidth = Item.w;
		Item.w = Item.h * 2.0f;
		Item.x += (OldWidth - Item.w) / 2.0f;
		GameClient()->m_CountryFlags.Render(ServerBrowser()->CommunityCache().SelectableCountries()[ItemIndex]->FlagId(), ColorRGBA(1.0f, 1.0f, 1.0f, (Active ? 0.9f : 0.2f) + (Ui()->HotItem() == pItemId ? 0.1f : 0.0f)), Item.x, Item.y, Item.w, Item.h);
	};

	RenderServerbrowserDDNetFilter(View, ServerBrowser()->CountriesFilter(), ItemHeight + 2.0f * Spacing, MaxEntries, EntriesPerRow, s_ScrollRegion, s_vItemIds, false, GetItemName, RenderItem);
}

void CMenus::RenderServerbrowserTypesFilter(CUIRect View)
{
	const int MaxEntries = ServerBrowser()->CommunityCache().SelectableTypes().size();
	const int EntriesPerRow = 3;

	static CScrollRegion s_ScrollRegion;
	static std::vector<unsigned char> s_vItemIds;

	const float ItemHeight = 13.0f;
	const float Spacing = 2.0f;

	const auto &&GetItemName = [&](int ItemIndex) {
		return ServerBrowser()->CommunityCache().SelectableTypes()[ItemIndex]->Name();
	};
	const auto &&RenderItem = [&](int ItemIndex, CUIRect Item, const void *pItemId, bool Active) {
		Item.Margin(Spacing, &Item);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, (Active ? 0.9f : 0.2f) + (Ui()->HotItem() == pItemId ? 0.1f : 0.0f));
		Ui()->DoLabel(&Item, GetItemName(ItemIndex), Item.h * CUi::ms_FontmodHeight, TEXTALIGN_MC);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	};

	RenderServerbrowserDDNetFilter(View, ServerBrowser()->TypesFilter(), ItemHeight + 2.0f * Spacing, MaxEntries, EntriesPerRow, s_ScrollRegion, s_vItemIds, false, GetItemName, RenderItem);
}

CUi::EPopupMenuFunctionResult CMenus::PopupCountrySelection(void *pContext, CUIRect View, bool Active)
{
	SPopupCountrySelectionContext *pPopupContext = static_cast<SPopupCountrySelectionContext *>(pContext);
	CMenus *pMenus = pPopupContext->m_pMenus;

	static CListBox s_ListBox;
	s_ListBox.SetActive(Active);
	s_ListBox.DoStart(50.0f, pMenus->GameClient()->m_CountryFlags.Num(), 8, 1, -1, &View, false);

	if(pPopupContext->m_New)
	{
		pPopupContext->m_New = false;
		s_ListBox.ScrollToSelected();
	}

	for(size_t i = 0; i < pMenus->GameClient()->m_CountryFlags.Num(); ++i)
	{
		const CCountryFlags::CCountryFlag &Entry = pMenus->GameClient()->m_CountryFlags.GetByIndex(i);

		const CListboxItem Item = s_ListBox.DoNextItem(&Entry, Entry.m_CountryCode == pPopupContext->m_Selection);
		if(!Item.m_Visible)
			continue;

		CUIRect FlagRect, Label;
		Item.m_Rect.Margin(5.0f, &FlagRect);
		FlagRect.HSplitBottom(12.0f, &FlagRect, &Label);
		Label.HSplitTop(2.0f, nullptr, &Label);
		const float OldWidth = FlagRect.w;
		FlagRect.w = FlagRect.h * 2.0f;
		FlagRect.x += (OldWidth - FlagRect.w) / 2.0f;
		pMenus->GameClient()->m_CountryFlags.Render(Entry.m_CountryCode, ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f), FlagRect.x, FlagRect.y, FlagRect.w, FlagRect.h);

		pMenus->Ui()->DoLabel(&Label, Entry.m_aCountryCodeString, 10.0f, TEXTALIGN_MC);
	}

	const int NewSelected = s_ListBox.DoEnd();
	pPopupContext->m_Selection = NewSelected >= 0 ? pMenus->GameClient()->m_CountryFlags.GetByIndex(NewSelected).m_CountryCode : CountryCode::DEFAULT;
	if(s_ListBox.WasItemSelected() || s_ListBox.WasItemActivated())
	{
		g_Config.m_BrFilterCountry = 1;
		g_Config.m_BrFilterCountryIndex = pPopupContext->m_Selection;
		pMenus->Client()->ServerBrowserUpdate();
		return CUi::POPUP_CLOSE_CURRENT;
	}

	return CUi::POPUP_KEEP_OPEN;
}

// Правая панель с данными выбранного сервера.
void CMenus::RenderServerbrowserInfo(CUIRect View)
{
	const CServerInfo *pSelectedServer = ServerBrowser()->SortedGet(m_SelectedIndex);

	const float RowHeight = 18.0f;
	const float FontSize = (RowHeight - 4.0f) * CUi::ms_FontmodHeight; // based on DoButton_CheckBox

	CUIRect ServerDetails, Scoreboard;
	const float CompletionHeight = g_Config.m_ClReivMenus ? 16.0f : 0.0f;
	View.HSplitTop(4.0f * 15.0f + RowHeight + 2.0f * 5.0f + 2.0f * 2.0f + CompletionHeight, &ServerDetails, &Scoreboard);

	if(pSelectedServer)
	{
		ServerDetails.Margin(5.0f, &ServerDetails);
		if(g_Config.m_ClReivMenus)
		{
			static int s_DDNetDetailBadge, s_ReivDetailBadge;
			CUIRect Name, DDNetBadge, ReivBadge;
			ServerDetails.HSplitTop(CompletionHeight, &Name, &ServerDetails);
			Name.VSplitRight(16.0f, &Name, &ReivBadge);
			Name.VSplitRight(16.0f, &Name, &DDNetBadge);
			SLabelProperties NameStyle;
			NameStyle.m_MaxWidth = Name.w;
			NameStyle.m_EllipsisAtEnd = true;
			Ui()->DoLabel(&Name, pSelectedServer->m_aName, 11.0f, TEXTALIGN_ML, NameStyle);
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			if(pSelectedServer->m_HasRank == CServerInfo::RANK_RANKED)
			{
				Ui()->DoLabel(&DDNetBadge, FontIcon::FLAG_CHECKERED, 10.0f, TEXTALIGN_MC);
				Ui()->DoToolTip(&s_DDNetDetailBadge, &DDNetBadge, Localize("Map completed on the current nickname"));
			}
			if(GameClient()->m_LocalProfile.HasCreditedMap(pSelectedServer->m_aMap))
			{
				SLabelProperties BadgeStyle;
				BadgeStyle.SetColor(ReivStyle::MINT);
				Ui()->DoLabel(&ReivBadge, "\uF058", 10.0f, TEXTALIGN_MC, BadgeStyle);
				Ui()->DoToolTip(&s_ReivDetailBadge, &ReivBadge, Localize("Completion recorded in Reiv"));
			}
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		}

		// copy info button
		{
			CUIRect Button;
			ServerDetails.HSplitBottom(15.0f, &ServerDetails, &Button);
			static CButtonContainer s_CopyButton;
			if(DoButton_Menu(&s_CopyButton, Localize("Copy info"), 0, &Button))
			{
				char aInfo[256];
				str_format(
					aInfo,
					sizeof(aInfo),
					"%s\n"
					"Address: ddnet://%s\n",
					pSelectedServer->m_aName,
					pSelectedServer->m_aAddress);
				Input()->SetClipboardText(aInfo);
			}
		}

		// Server cards already provide the favorite control in REIV.
		if(!g_Config.m_ClReivMenus)
		{
			CUIRect ButtonAddFav, ButtonLeakIp;
			ServerDetails.HSplitBottom(2.0f, &ServerDetails, nullptr);
			ServerDetails.HSplitBottom(RowHeight, &ServerDetails, &ButtonAddFav);
			ServerDetails.HSplitBottom(2.0f, &ServerDetails, nullptr);
			ButtonAddFav.VSplitMid(&ButtonAddFav, &ButtonLeakIp);
			static int s_AddFavButton = 0;
			if(DoButton_CheckBox_Tristate(&s_AddFavButton, Localize("Favorite"), pSelectedServer->m_Favorite, &ButtonAddFav))
			{
				if(pSelectedServer->m_Favorite != TRISTATE::NONE)
				{
					Favorites()->Remove(pSelectedServer->m_aAddresses, pSelectedServer->m_NumAddresses);
				}
				else
				{
					Favorites()->Add(pSelectedServer->m_aAddresses, pSelectedServer->m_NumAddresses);
					if(g_Config.m_UiPage == PAGE_LAN)
					{
						Favorites()->AllowPing(pSelectedServer->m_aAddresses, pSelectedServer->m_NumAddresses, true);
					}
				}
				Client()->ServerBrowserUpdate();
			}
			if(pSelectedServer->m_Favorite != TRISTATE::NONE)
			{
				static int s_LeakIpButton = 0;
				if(DoButton_CheckBox_Tristate(&s_LeakIpButton, Localize("Leak IP"), pSelectedServer->m_FavoriteAllowPing, &ButtonLeakIp))
				{
					Favorites()->AllowPing(pSelectedServer->m_aAddresses, pSelectedServer->m_NumAddresses, pSelectedServer->m_FavoriteAllowPing == TRISTATE::NONE);
					Client()->ServerBrowserUpdate();
				}
			}
		}

		CUIRect LeftColumn, RightColumn, Row;
		ServerDetails.VSplitLeft(80.0f, &LeftColumn, &RightColumn);

		LeftColumn.HSplitTop(15.0f, &Row, &LeftColumn);
		Ui()->DoLabel(&Row, Localize("Version"), FontSize, TEXTALIGN_ML);

		RightColumn.HSplitTop(15.0f, &Row, &RightColumn);
		Ui()->DoLabel(&Row, pSelectedServer->m_aVersion, FontSize, TEXTALIGN_ML);

		LeftColumn.HSplitTop(15.0f, &Row, &LeftColumn);
		Ui()->DoLabel(&Row, Localize("Game type"), FontSize, TEXTALIGN_ML);

		SLabelProperties GameTypeLabelProps;
		if(g_Config.m_UiColorizeGametype)
		{
			GameTypeLabelProps.SetColor(pSelectedServer->m_GametypeColor);
		}
		RightColumn.HSplitTop(15.0f, &Row, &RightColumn);
		Ui()->DoLabel(&Row, pSelectedServer->m_aGameType, FontSize, TEXTALIGN_ML, GameTypeLabelProps);

		LeftColumn.HSplitTop(15.0f, &Row, &LeftColumn);
		Ui()->DoLabel(&Row, Localize("Ping"), FontSize, TEXTALIGN_ML);

		SLabelProperties PingLabelProps;
		if(g_Config.m_UiColorizePing)
		{
			PingLabelProps.SetColor(CRenderTools::GetPingTextColor(pSelectedServer->m_Latency));
		}
		char aPingLabel[8];
		FormatServerbrowserPing(aPingLabel, pSelectedServer);
		RightColumn.HSplitTop(15.0f, &Row, &RightColumn);
		Ui()->DoLabel(&Row, aPingLabel, FontSize, TEXTALIGN_ML, PingLabelProps);

		RenderServerbrowserInfoScoreboard(Scoreboard, pSelectedServer);
	}
	else
	{
		Ui()->DoLabel(&ServerDetails, Localize("No server selected"), FontSize, TEXTALIGN_MC);
	}
}

void CMenus::RenderServerbrowserInfoScoreboard(CUIRect View, const CServerInfo *pSelectedServer)
{
	const bool Modern = g_Config.m_ClReivMenus;
	const float FontSize = Modern ? 12.0f : 10.0f;
	auto Columns = [](CUIRect &Name, CUIRect &Skin, CUIRect &Clan, CUIRect &Score, CUIRect &Flag) {
		Name.VSplitLeft(26, &Skin, &Name);
		Name.VSplitLeft(8, nullptr, &Name);
		Name.VSplitRight(30, &Name, &Flag);
		Name.VSplitRight(78, &Name, &Score);
		Name.VSplitRight(116, &Name, &Clan);
	};
	if(Modern)
	{
		CUIRect Name, Skin, Clan, Score, Flag;
		View.HSplitTop(25, &Name, &View);
		Name.VSplitLeft(5, nullptr, &Name);
		Name.VSplitRight(16, &Name, nullptr);
		Columns(Name, Skin, Clan, Score, Flag);
		SLabelProperties Label;
		Label.SetColor(ColorRGBA(0.65f, 0.69f, 0.74f, 1));
		Ui()->DoLabel(&Name, Localize("Player"), 11, TEXTALIGN_ML, Label);
		Ui()->DoLabel(&Clan, Localize("Clan"), 11, TEXTALIGN_ML, Label);
		Ui()->DoLabel(&Score, Localize("Score"), 11, TEXTALIGN_MC, Label);
		if(pSelectedServer->m_vClients.empty())
			Ui()->DoLabel(&View, Localize("No players"), 14, TEXTALIGN_MC, Label);
	}

	static CListBox s_ListBox;
	View.VSplitLeft(5.0f, nullptr, &View);
	s_ListBox.DoAutoSpacing(2.0f);
	s_ListBox.SetScrollbarWidth(16.0f);
	s_ListBox.SetScrollbarMargin(5.0f);
	s_ListBox.DoStart(g_Config.m_ClReivMenus ? 35.0f : 25.0f, (int)pSelectedServer->m_vClients.size(), 1, 3, -1, &View, false, IGraphics::CORNER_NONE, true);

	for(size_t i = 0; i < pSelectedServer->m_vClients.size(); i++)
	{
		const CServerInfo::CClient &CurrentClient = pSelectedServer->m_vClients[i];
		const CListboxItem Item = s_ListBox.DoNextItem(&CurrentClient, false, ReivStyle::RADIUS, !g_Config.m_ClReivMenus);
		if(!Item.m_Visible)
			continue;

		CUIRect Skin, Name, Clan, Score, Flag;
		Name = Item.m_Rect;

		if(Modern)
		{
			CUIRect Rule{Name.x, Name.y, Name.w, 0.7f};
			Rule.Draw(ColorRGBA(1, 1, 1, 0.09f), IGraphics::CORNER_NONE, 0);
			Name.HMargin(2, &Name);
			Name.Draw(ColorRGBA(0.4f, 0.9f, 0.85f, 0.12f * Ui()->ButtonHover(&CurrentClient)), IGraphics::CORNER_ALL, 8);
			Columns(Name, Skin, Clan, Score, Flag);
		}
		else
		{
			const ColorRGBA Color = PlayerBackgroundColor(CurrentClient.m_FriendState == IFriends::FRIEND_PLAYER, CurrentClient.m_FriendState == IFriends::FRIEND_CLAN, CurrentClient.m_Afk, false, false);
			Name.Draw(Color, IGraphics::CORNER_ALL, 4.0f);
			Name.VSplitLeft(1.0f, nullptr, &Name);
			Name.VSplitLeft(34.0f, &Score, &Name);
			Name.VSplitLeft(18.0f, &Skin, &Name);
			Name.VSplitRight(26.0f, &Name, &Flag);
			Flag.HMargin(6.0f, &Flag);
			Name.HSplitTop(12.0f, &Name, &Clan);
		}

		// score
		char aTemp[16];
		if(!CurrentClient.m_Player)
		{
			str_copy(aTemp, "SPEC");
		}
		else if(pSelectedServer->m_ClientScoreKind == CServerInfo::CLIENT_SCORE_KIND_POINTS)
		{
			str_format(aTemp, sizeof(aTemp), "%d", CurrentClient.m_Score);
		}
		else
		{
			std::optional<int> Time = {};

			if(pSelectedServer->m_ClientScoreKind == CServerInfo::CLIENT_SCORE_KIND_TIME_BACKCOMPAT)
			{
				const int TempTime = absolute(CurrentClient.m_Score);
				if(TempTime != 0 && TempTime != 9999)
					Time = TempTime;
			}
			else
			{
				// CServerInfo::CLIENT_SCORE_KIND_POINTS
				if(CurrentClient.m_Score >= 0)
					Time = CurrentClient.m_Score;
			}

			if(Time.has_value())
			{
				str_time((int64_t)Time.value() * 100, ETimeFormat::HOURS, aTemp, sizeof(aTemp));
			}
			else
			{
				aTemp[0] = '\0';
			}
		}

		SLabelProperties Result;
		if(Modern)
			Result.SetColor(ReivStyle::Bay::Accent);
		Ui()->DoLabel(&Score, aTemp, FontSize, Modern ? TEXTALIGN_MC : TEXTALIGN_ML, Result);

		// render tee if available
		if(CurrentClient.m_aSkin[0] != '\0')
		{
			const CTeeRenderInfo TeeInfo = GetTeeRenderInfo(vec2(Skin.w, Skin.h), CurrentClient.m_aSkin, CurrentClient.m_CustomSkinColors, CurrentClient.m_CustomSkinColorBody, CurrentClient.m_CustomSkinColorFeet);
			RenderTools()->RenderIdleTeeAtCenter(&TeeInfo, vec2(Skin.x + TeeInfo.m_Size / 2.0f, Skin.y + Skin.h / 2.0f), CurrentClient.m_Afk ? EMOTE_BLINK : EMOTE_NORMAL);
			Ui()->DoButtonLogic(&CurrentClient.m_aSkin, 0, &Skin, BUTTONFLAG_NONE);
			Ui()->DoToolTip(&CurrentClient.m_aSkin, &Skin, CurrentClient.m_aSkin);
		}
		else if(CurrentClient.m_aaSkin7[protocol7::SKINPART_BODY][0] != '\0')
		{
			CTeeRenderInfo TeeInfo;
			TeeInfo.m_Size = std::min(Skin.w, Skin.h);
			for(int Part = 0; Part < protocol7::NUM_SKINPARTS; Part++)
			{
				GameClient()->m_Skins7.FindSkinPart(Part, CurrentClient.m_aaSkin7[Part], true)->ApplyTo(TeeInfo.m_aSixup[g_Config.m_ClDummy]);
				GameClient()->m_Skins7.ApplyColorTo(TeeInfo.m_aSixup[g_Config.m_ClDummy], CurrentClient.m_aUseCustomSkinColor7[Part], CurrentClient.m_aCustomSkinColor7[Part], Part);
			}
			RenderTools()->RenderIdleTeeAtCenter(&TeeInfo, vec2(Skin.x + TeeInfo.m_Size / 2.0f, Skin.y + Skin.h / 2.0f), CurrentClient.m_Afk ? EMOTE_BLINK : EMOTE_NORMAL);
		}

		if(g_Config.m_ClReivMenus)
		{
			const auto &Players = GameClient()->m_LocalProfile.Sync().SocialPlayers();
			const auto Matches = [&](const auto &Player) {
				if(!Player.m_ReivBadge || !Player.m_Online || Player.m_Name != CurrentClient.m_aName)
					return false;
				NETADDR Address;
				if(net_addr_from_str(&Address, Player.m_Address.c_str()) != 0)
					return false;
				for(int i = 0; i < pSelectedServer->m_NumAddresses; ++i)
				{
					NETADDR Candidate = pSelectedServer->m_aAddresses[i];
					Address.type &= ~NETTYPE_TW7;
					Candidate.type &= ~NETTYPE_TW7;
					if(net_addr_comp(&Address, &Candidate) == 0)
						return true;
				}
				return false;
			};
			if(std::count_if(Players.begin(), Players.end(), Matches) == 1 &&
				std::count_if(pSelectedServer->m_vClients.begin(), pSelectedServer->m_vClients.end(), [&](const auto &Player) {
					return str_comp(Player.m_aName, CurrentClient.m_aName) == 0;
				}) == 1)
			{
				CUIRect Badge;
				Name.VSplitLeft(12.0f, &Badge, &Name);
				GameClient()->RenderReivBadge(Badge.Center() - vec2(5.0f, 5.0f), 10.0f);
			}
		}

		if(Modern)
		{
			SLabelProperties Label;
			Label.m_MaxWidth = Name.w - 6;
			Label.m_EllipsisAtEnd = true;
			if(CurrentClient.m_FriendState != IFriends::FRIEND_NO)
				Label.SetColor(ReivStyle::Bay::Accent);
			else if(CurrentClient.m_Afk)
				Label.SetColor(ColorRGBA(0.62f, 0.65f, 0.7f, 1));
			Ui()->DoLabel(&Name, CurrentClient.m_aName, FontSize, TEXTALIGN_ML, Label);
			Label.m_MaxWidth = Clan.w - 6;
			Label.SetColor(ColorRGBA(0.7f, 0.74f, 0.8f, 1));
			Ui()->DoLabel(&Clan, CurrentClient.m_aClan[0] ? CurrentClient.m_aClan : "\u2014", 11, TEXTALIGN_ML, Label);
			GameClient()->m_CountryFlags.RenderRounded(CurrentClient.m_Country, ColorRGBA(1, 1, 1, 1), Flag.Center().x - 9, Flag.Center().y - 5, 18, 10);
			continue;
		}

		// name
		CTextCursor NameCursor;
		NameCursor.SetPosition(vec2(Name.x, Name.y + (Name.h - (FontSize - 1.0f)) / 2.0f));
		NameCursor.m_FontSize = FontSize - 1.0f;
		NameCursor.m_Flags |= TEXTFLAG_STOP_AT_END;
		NameCursor.m_LineWidth = Name.w;
		char aPlayerName[80];
		str_format(aPlayerName, sizeof(aPlayerName), "%s%s%s", CurrentClient.m_aName,
			CurrentClient.m_FriendState == IFriends::FRIEND_PLAYER ? " ♥" : "",
			CurrentClient.m_Player ? "" : " · S");
		const char *pName = aPlayerName;
		bool Printed = false;
		if(g_Config.m_BrFilterString[0])
			Printed = PrintHighlighted(pName, [&](const char *pFilteredStr, const int FilterLen) {
				TextRender()->TextEx(&NameCursor, pName, (int)(pFilteredStr - pName));
				TextRender()->TextColor(HIGHLIGHTED_TEXT_COLOR);
				TextRender()->TextEx(&NameCursor, pFilteredStr, FilterLen);
				TextRender()->TextColor(TextRender()->DefaultTextColor());
				TextRender()->TextEx(&NameCursor, pFilteredStr + FilterLen, -1);
			});
		if(!Printed)
			TextRender()->TextEx(&NameCursor, pName, -1);

		// clan
		CTextCursor ClanCursor;
		ClanCursor.SetPosition(vec2(Clan.x, Clan.y + (Clan.h - (FontSize - 2.0f)) / 2.0f));
		ClanCursor.m_FontSize = FontSize - 2.0f;
		ClanCursor.m_Flags |= TEXTFLAG_STOP_AT_END;
		ClanCursor.m_LineWidth = Clan.w;
		const char *pClan = CurrentClient.m_aClan;
		Printed = false;
		if(g_Config.m_BrFilterString[0])
			Printed = PrintHighlighted(pClan, [&](const char *pFilteredStr, const int FilterLen) {
				TextRender()->TextEx(&ClanCursor, pClan, (int)(pFilteredStr - pClan));
				TextRender()->TextColor(0.4f, 0.4f, 1.0f, 1.0f);
				TextRender()->TextEx(&ClanCursor, pFilteredStr, FilterLen);
				TextRender()->TextColor(TextRender()->DefaultTextColor());
				TextRender()->TextEx(&ClanCursor, pFilteredStr + FilterLen, -1);
			});
		if(!Printed)
			TextRender()->TextEx(&ClanCursor, pClan, -1);

		// flag
		GameClient()->m_CountryFlags.Render(CurrentClient.m_Country, ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), Flag.x, Flag.y, Flag.w, Flag.h);
	}

	const int NewSelected = s_ListBox.DoEnd();
	if(s_ListBox.WasItemSelected())
	{
		const CServerInfo::CClient &SelectedClient = pSelectedServer->m_vClients[NewSelected];
		if(SelectedClient.m_FriendState == IFriends::FRIEND_PLAYER)
			GameClient()->Friends()->RemoveFriend(SelectedClient.m_aName, SelectedClient.m_aClan);
		else
			GameClient()->Friends()->AddFriend(SelectedClient.m_aName, SelectedClient.m_aClan);
		FriendlistOnUpdate();
		Client()->ServerBrowserUpdate();
	}
}

void CMenus::RenderServerbrowserFriends(CUIRect View, bool ReivPage)
{
	RefreshBrowserFriends();
	const float FontSize = 10.0f;
	static bool s_aListExtended[NUM_FRIEND_TYPES] = {true, true, false};
	const float SpacingH = ReivPage ? 5.0f : 2.0f;

	CUIRect List, ServerFriends;
	if(ReivPage)
	{
		ReivStyle::DrawProfilePanel(View, 0.58f);
		View.Margin(8.0f, &View);
	}
	View.HSplitBottom(70.0f, &List, &ServerFriends);
	List.HSplitTop(5.0f, nullptr, &List);
	List.VSplitLeft(5.0f, nullptr, &List);

	// calculate friends
	// TODO: optimize this
	bool ConfirmRemove = false;
	for(auto &vFriends : m_avFriends)
		vFriends.clear();
	m_avFriends[FRIEND_OFF].reserve(GameClient()->Friends()->NumFriends());
	for(int FriendIndex = 0; FriendIndex < GameClient()->Friends()->NumFriends(); ++FriendIndex)
	{
		m_avFriends[FRIEND_OFF].emplace_back(GameClient()->Friends()->GetFriend(FriendIndex));
	}
	bool HasFriend = std::any_of(m_avFriends[FRIEND_OFF].begin(), m_avFriends[FRIEND_OFF].end(), [&](const auto &Friend) {
		return Friend.Name()[0] != '\0';
	}),
	     HasClan = std::any_of(m_avFriends[FRIEND_OFF].begin(), m_avFriends[FRIEND_OFF].end(), [&](const auto &Friend) {
		     return Friend.Name()[0] == '\0';
	     });

	for(int ServerIndex = 0; ServerIndex < ServerBrowser()->NumServers(); ++ServerIndex)
	{
		const CServerInfo *pEntry = ServerBrowser()->Get(ServerIndex);
		if(pEntry->m_FriendState == IFriends::FRIEND_NO)
			continue;

		for(const CServerInfo::CClient &CurrentClient : pEntry->m_vClients)
		{
			if(CurrentClient.m_FriendState == IFriends::FRIEND_NO)
				continue;

			const int FriendIndex = CurrentClient.m_FriendState == IFriends::FRIEND_PLAYER ? FRIEND_PLAYER_ON : FRIEND_CLAN_ON;
			m_avFriends[FriendIndex].emplace_back(CurrentClient, pEntry);
			const auto &&RemovalPredicate = [CurrentClient](const CFriendItem &Friend) {
				return (Friend.Name()[0] == '\0' || str_comp(Friend.Name(), CurrentClient.m_aName) == 0) && ((Friend.Name()[0] != '\0' && g_Config.m_ClFriendsIgnoreClan) || str_comp(Friend.Clan(), CurrentClient.m_aClan) == 0);
			};
			m_avFriends[FRIEND_OFF].erase(std::remove_if(m_avFriends[FRIEND_OFF].begin(), m_avFriends[FRIEND_OFF].end(), RemovalPredicate), m_avFriends[FRIEND_OFF].end());
		}
	}
	for(auto &vFriends : m_avFriends)
		std::sort(vFriends.begin(), vFriends.end());

	// friends list
	static CScrollRegion s_ScrollRegion;
	CScrollRegionParams ScrollParams;
	ScrollParams.m_ScrollbarThickness = 16.0f;
	ScrollParams.m_ScrollbarMargin = 5.0f;
	ScrollParams.m_ScrollUnit = 80.0f;
	ScrollParams.m_ForceShowScrollbar = true;
	s_ScrollRegion.Begin(&List, &ScrollParams);

	char aBuf[256];
	for(size_t FriendType = 0; FriendType < NUM_FRIEND_TYPES; ++FriendType)
	{
		// header
		CUIRect Header, GroupIcon, GroupLabel;
		List.HSplitTop(ms_ListheaderHeight, &Header, &List);
		s_ScrollRegion.AddRect(Header);
		if(ReivPage)
			ReivStyle::DrawProfileButton(Header, s_aListExtended[FriendType], Ui()->HotItem() == &s_aListExtended[FriendType], 5.0f);
		else
			Header.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, Ui()->HotItem() == &s_aListExtended[FriendType] ? 0.4f : 0.25f), IGraphics::CORNER_ALL, 5.0f);
		Header.VSplitLeft(Header.h, &GroupIcon, &GroupLabel);
		GroupIcon.Margin(2.0f, &GroupIcon);
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		TextRender()->TextColor(Ui()->HotItem() == &s_aListExtended[FriendType] ? TextRender()->DefaultTextColor() : ColorRGBA(0.6f, 0.6f, 0.6f, 1.0f));
		Ui()->DoLabel(&GroupIcon, s_aListExtended[FriendType] ? FontIcon::SQUARE_MINUS : FontIcon::SQUARE_PLUS, GroupIcon.h * CUi::ms_FontmodHeight, TEXTALIGN_MC);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		switch(FriendType)
		{
		case FRIEND_PLAYER_ON:
			str_format(aBuf, sizeof(aBuf), Localize("Online friends (%d)"), (int)m_avFriends[FriendType].size());
			break;
		case FRIEND_CLAN_ON:
			str_format(aBuf, sizeof(aBuf), Localize("Online clanmates (%d)"), (int)m_avFriends[FriendType].size());
			break;
		case FRIEND_OFF:
			str_format(aBuf, sizeof(aBuf), Localize("Offline (%d)", "friends (server browser)"), (int)m_avFriends[FriendType].size());
			break;
		default:
			dbg_assert_failed("FriendType invalid");
		}
		Ui()->DoLabel(&GroupLabel, aBuf, FontSize, TEXTALIGN_ML);
		if(Ui()->DoButtonLogic(&s_aListExtended[FriendType], 0, &Header, BUTTONFLAG_LEFT))
		{
			s_aListExtended[FriendType] = !s_aListExtended[FriendType];
		}

		// entries
		if(s_aListExtended[FriendType])
		{
			for(size_t FriendIndex = 0; FriendIndex < m_avFriends[FriendType].size(); ++FriendIndex)
			{
				// space
				{
					CUIRect Space;
					List.HSplitTop(SpacingH, &Space, &List);
					s_ScrollRegion.AddRect(Space);
				}

				CUIRect Rect;
				const auto &Friend = m_avFriends[FriendType][FriendIndex];
				List.HSplitTop(11.0f + 10.0f + 2 * 2.0f + 1.0f + (Friend.ServerInfo() == nullptr ? 0.0f : 10.0f), &Rect, &List);
				s_ScrollRegion.AddRect(Rect);
				if(s_ScrollRegion.RectClipped(Rect))
					continue;

				const bool Inside = Ui()->HotItem() == Friend.ListItemId() || Ui()->HotItem() == Friend.RemoveButtonId() || Ui()->HotItem() == Friend.CommunityTooltipId() || Ui()->HotItem() == Friend.SkinTooltipId();
				int ButtonResult = Ui()->DoButtonLogic(Friend.ListItemId(), 0, &Rect, BUTTONFLAG_LEFT);

				if(Friend.ServerInfo())
				{
					Ui()->DoToolTip(Friend.ListItemId(), &Rect, Localize("Click to select server. Double click to join your friend."));
				}

				// Compare unsorted server id of the friend with the unsorted id of the currently selected server
				bool InSelectedServer = m_SelectedIndex >= 0 && Friend.ServerInfo() && Friend.ServerInfo()->m_ServerIndex == ServerBrowser()->SortedGet(m_SelectedIndex)->m_ServerIndex;

				const ColorRGBA Color = PlayerBackgroundColor(FriendType == FRIEND_PLAYER_ON, FriendType == FRIEND_CLAN_ON, FriendType == FRIEND_OFF ? true : Friend.IsAfk(), InSelectedServer, Inside);
				if(ReivPage)
					ReivStyle::DrawProfileButton(Rect, InSelectedServer, Inside, 6.0f);
				else
					Rect.Draw(Color, IGraphics::CORNER_ALL, 5.0f);
				Rect.Margin(2.0f, &Rect);

				CUIRect RemoveButton, NameLabel, ClanLabel, InfoLabel;
				Rect.HSplitTop(16.0f, &RemoveButton, nullptr);
				RemoveButton.VSplitRight(13.0f, nullptr, &RemoveButton);
				RemoveButton.HMargin((RemoveButton.h - RemoveButton.w) / 2.0f, &RemoveButton);
				Rect.VSplitLeft(2.0f, nullptr, &Rect);

				if(Friend.ServerInfo())
					Rect.HSplitBottom(10.0f, &Rect, &InfoLabel);
				Rect.HSplitTop(11.0f + 10.0f, &Rect, nullptr);

				// tee
				CUIRect Skin;
				Rect.VSplitLeft(Rect.h, &Skin, &Rect);
				Rect.VSplitLeft(2.0f, nullptr, &Rect);
				if(Friend.Skin()[0] != '\0')
				{
					const CTeeRenderInfo TeeInfo = GetTeeRenderInfo(vec2(Skin.w, Skin.h), Friend.Skin(), Friend.CustomSkinColors(), Friend.CustomSkinColorBody(), Friend.CustomSkinColorFeet());
					RenderTools()->RenderIdleTeeAtCenter(&TeeInfo, vec2(Skin.x + Skin.w / 2.0f, Skin.y + Skin.h * 0.55f), Friend.IsAfk() ? EMOTE_BLINK : EMOTE_NORMAL);
					Ui()->DoButtonLogic(Friend.SkinTooltipId(), 0, &Skin, BUTTONFLAG_NONE);
					Ui()->DoToolTip(Friend.SkinTooltipId(), &Skin, Friend.Skin());
				}
				else if(Friend.Skin7(protocol7::SKINPART_BODY)[0] != '\0')
				{
					CTeeRenderInfo TeeInfo;
					TeeInfo.m_Size = std::min(Skin.w, Skin.h);
					for(int Part = 0; Part < protocol7::NUM_SKINPARTS; Part++)
					{
						GameClient()->m_Skins7.FindSkinPart(Part, Friend.Skin7(Part), true)->ApplyTo(TeeInfo.m_aSixup[g_Config.m_ClDummy]);
						GameClient()->m_Skins7.ApplyColorTo(TeeInfo.m_aSixup[g_Config.m_ClDummy], Friend.UseCustomSkinColor7(Part), Friend.CustomSkinColor7(Part), Part);
					}
					RenderTools()->RenderIdleTeeAtCenter(&TeeInfo, vec2(Skin.x + Skin.w / 2.0f, Skin.y + Skin.h * 0.55f), Friend.IsAfk() ? EMOTE_BLINK : EMOTE_NORMAL);
				}
				Rect.HSplitTop(11.0f, &NameLabel, &ClanLabel);

				// name
				Ui()->DoLabel(&NameLabel, Friend.Name(), FontSize - 1.0f, TEXTALIGN_ML);

				// clan
				Ui()->DoLabel(&ClanLabel, Friend.Clan(), FontSize - 2.0f, TEXTALIGN_ML);

				// server info
				if(Friend.ServerInfo())
				{
					// community icon
					const CCommunity *pCommunity = ServerBrowser()->Community(Friend.ServerInfo()->m_aCommunityId);
					if(pCommunity != nullptr)
					{
						const CCommunityIcon *pIcon = m_CommunityIcons.Find(pCommunity->Id());
						if(pIcon != nullptr)
						{
							CUIRect CommunityIcon;
							InfoLabel.VSplitLeft(21.0f, &CommunityIcon, &InfoLabel);
							InfoLabel.VSplitLeft(2.0f, nullptr, &InfoLabel);
							m_CommunityIcons.Render(pIcon, CommunityIcon, true);
							Ui()->DoButtonLogic(Friend.CommunityTooltipId(), 0, &CommunityIcon, BUTTONFLAG_NONE);
							Ui()->DoToolTip(Friend.CommunityTooltipId(), &CommunityIcon, pCommunity->Name());
						}
					}

					// server info text
					char aLatency[16];
					FormatServerbrowserPing(aLatency, Friend.ServerInfo());
					if(aLatency[0] != '\0')
						str_format(aBuf, sizeof(aBuf), "%s | %s | %s", Friend.ServerInfo()->m_aMap, Friend.ServerInfo()->m_aGameType, aLatency);
					else
						str_format(aBuf, sizeof(aBuf), "%s | %s", Friend.ServerInfo()->m_aMap, Friend.ServerInfo()->m_aGameType);
					Ui()->DoLabel(&InfoLabel, aBuf, FontSize - 2.0f, TEXTALIGN_ML);
				}

				// remove button
				if(Inside)
				{
					TextRender()->TextColor(Ui()->HotItem() == Friend.RemoveButtonId() ? TextRender()->DefaultTextColor() : ColorRGBA(0.4f, 0.4f, 0.4f, 1.0f));
					TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
					TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
					Ui()->DoLabel(&RemoveButton, FontIcon::TRASH, RemoveButton.h * CUi::ms_FontmodHeight, TEXTALIGN_MC);
					TextRender()->SetRenderFlags(0);
					TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
					TextRender()->TextColor(TextRender()->DefaultTextColor());
					if(Ui()->DoButtonLogic(Friend.RemoveButtonId(), 0, &RemoveButton, BUTTONFLAG_LEFT))
					{
						m_RemoveFriend = Friend;
						ConfirmRemove = true;
						ButtonResult = 0;
					}
					Ui()->DoToolTip(Friend.RemoveButtonId(), &RemoveButton, Friend.FriendState() == IFriends::FRIEND_PLAYER ? Localize("Click to remove this player from your friends list.") : Localize("Click to remove this clan from your friends list."));
				}

				// handle click and double click on item
				if(ButtonResult && Friend.ServerInfo())
				{
					str_copy(g_Config.m_UiServerAddress, Friend.ServerInfo()->m_aAddress);
					m_ServerBrowserShouldRevealSelection = true;
					if(ButtonResult == 1 && Ui()->DoDoubleClickLogic(Friend.ListItemId()))
					{
						Connect(g_Config.m_UiServerAddress);
					}
				}
			}

			// Render empty description
			const char *pText = nullptr;
			if(FriendType == FRIEND_PLAYER_ON && !HasFriend)
				pText = Localize("Add friends by entering their name below or by clicking their name in the player list.");
			else if(FriendType == FRIEND_CLAN_ON && !HasClan)
				pText = Localize("Add clanmates by entering their clan below and leaving the name blank.");
			if(pText != nullptr)
			{
				const float DescriptionMargin = 2.0f;
				const STextBoundingBox BoundingBox = TextRender()->TextBoundingBox(FontSize, pText, -1, List.w - 2 * DescriptionMargin);
				CUIRect EmptyDescription;
				List.HSplitTop(BoundingBox.m_H + 2 * DescriptionMargin, &EmptyDescription, &List);
				s_ScrollRegion.AddRect(EmptyDescription);
				EmptyDescription.Margin(DescriptionMargin, &EmptyDescription);
				SLabelProperties DescriptionProps;
				DescriptionProps.m_MaxWidth = EmptyDescription.w;
				Ui()->DoLabel(&EmptyDescription, pText, FontSize, TEXTALIGN_ML, DescriptionProps);
			}
		}

		// space
		{
			CUIRect Space;
			List.HSplitTop(SpacingH, &Space, &List);
			s_ScrollRegion.AddRect(Space);
		}
	}
	s_ScrollRegion.End();

	if(ConfirmRemove)
	{
		char aMessage[256];
		str_format(aMessage, sizeof(aMessage),
			m_RemoveFriend->FriendState() == IFriends::FRIEND_PLAYER ? Localize("Are you sure that you want to remove the player '%s' from your friends list?") : Localize("Are you sure that you want to remove the clan '%s' from your friends list?"),
			m_RemoveFriend->FriendState() == IFriends::FRIEND_PLAYER ? m_RemoveFriend->Name() : m_RemoveFriend->Clan());
		PopupConfirm(Localize("Remove friend"), aMessage, Localize("Yes"), Localize("No"), &CMenus::PopupConfirmRemoveFriend);
	}

	// add friend
	if(GameClient()->Friends()->NumFriends() < IFriends::MAX_FRIENDS)
	{
		CUIRect Button;
		if(ReivPage)
			ReivStyle::DrawProfilePanel(ServerFriends, 0.58f, 6.0f);
		ServerFriends.Margin(5.0f, &ServerFriends);

		ServerFriends.HSplitTop(18.0f, &Button, &ServerFriends);
		str_format(aBuf, sizeof(aBuf), "%s:", Localize("Name"));
		Ui()->DoLabel(&Button, aBuf, FontSize + 2.0f, TEXTALIGN_ML);
		Button.VSplitLeft(80.0f, nullptr, &Button);
		static CLineInputBuffered<MAX_NAME_LENGTH> s_NameInput;
		Ui()->DoEditBox(&s_NameInput, &Button, FontSize + 2.0f);

		ServerFriends.HSplitTop(3.0f, nullptr, &ServerFriends);
		ServerFriends.HSplitTop(18.0f, &Button, &ServerFriends);
		str_format(aBuf, sizeof(aBuf), "%s:", Localize("Clan"));
		Ui()->DoLabel(&Button, aBuf, FontSize + 2.0f, TEXTALIGN_ML);
		Button.VSplitLeft(80.0f, nullptr, &Button);
		static CLineInputBuffered<MAX_CLAN_LENGTH> s_ClanInput;
		Ui()->DoEditBox(&s_ClanInput, &Button, FontSize + 2.0f);

		ServerFriends.HSplitTop(3.0f, nullptr, &ServerFriends);
		ServerFriends.HSplitTop(18.0f, &Button, &ServerFriends);
		static CButtonContainer s_AddButton;
		const char *pAdd = s_NameInput.IsEmpty() && !s_ClanInput.IsEmpty() ? Localize("Add clan") : Localize("Add friend");
		if(ReivPage)
		{
			ReivStyle::DrawProfileButton(Button, true, Ui()->ButtonHover(&s_AddButton), 5.0f);
			Ui()->DoLabel(&Button, pAdd, FontSize, TEXTALIGN_MC);
		}
		if(ReivPage ? Ui()->DoButtonLogic(&s_AddButton, 0, &Button, BUTTONFLAG_LEFT) : DoButton_Menu(&s_AddButton, pAdd, 0, &Button))
		{
			GameClient()->Friends()->AddFriend(s_NameInput.GetString(), s_ClanInput.GetString());
			s_NameInput.Clear();
			s_ClanInput.Clear();
			FriendlistOnUpdate();
			Client()->ServerBrowserUpdate();
		}
	}
}

void CMenus::FriendlistOnUpdate()
{
	// TODO: friends are currently updated every frame; optimize and only update friends when necessary
}

void CMenus::PopupConfirmRemoveFriend()
{
	if(!m_RemoveFriend)
		return;
	GameClient()->Friends()->RemoveFriend(m_RemoveFriend->FriendState() == IFriends::FRIEND_PLAYER ? m_RemoveFriend->Name() : "", m_RemoveFriend->Clan());
	FriendlistOnUpdate();
	Client()->ServerBrowserUpdate();
	m_RemoveFriend.reset();
}

void CMenus::OpenFriendsBrowser()
{
	g_Config.m_UiToolboxPage = g_Config.m_ClReivMenus ? UI_TOOLBOX_PAGE_INFO : UI_TOOLBOX_PAGE_FRIENDS;
}

void CMenus::RenderServerbrowserTabBar(CUIRect TabBar)
{
	if(g_Config.m_ClReivMenus)
	{
		ReivStyle::DrawProfilePanel(TabBar, 0.48f, ReivStyle::RADIUS);
		Ui()->DoLabel(&TabBar, Localize("Server info"), 12.0f, TEXTALIGN_MC);
		return;
	}
	CUIRect FilterTabButton, InfoTabButton, FriendsTabButton;
	TabBar.VSplitLeft(TabBar.w / 3.0f, &FilterTabButton, &TabBar);
	TabBar.VSplitMid(&InfoTabButton, &FriendsTabButton);

	const ColorRGBA ColorActive = ColorRGBA(0.0f, 0.0f, 0.0f, 0.3f);
	const ColorRGBA ColorInactive = ColorRGBA(0.0f, 0.0f, 0.0f, 0.15f);

	if(!Ui()->IsPopupOpen() && Ui()->ConsumeHotkey(CUi::HOTKEY_TAB))
	{
		const int Direction = Input()->ShiftIsPressed() ? -1 : 1;
		g_Config.m_UiToolboxPage = (g_Config.m_UiToolboxPage + NUM_UI_TOOLBOX_PAGES + Direction) % NUM_UI_TOOLBOX_PAGES;
	}

	TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
	TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);

	static CButtonContainer s_FilterTabButton;
	if(DoButton_MenuTab(&s_FilterTabButton, FontIcon::LIST_UL, g_Config.m_UiToolboxPage == UI_TOOLBOX_PAGE_FILTERS, &FilterTabButton, IGraphics::CORNER_T, &m_aAnimatorsSmallPage[SMALL_TAB_BROWSER_FILTER], &ColorInactive, &ColorActive))
	{
		g_Config.m_UiToolboxPage = UI_TOOLBOX_PAGE_FILTERS;
	}
	Ui()->DoToolTip(&s_FilterTabButton, &FilterTabButton, Localize("Server filter"));

	static CButtonContainer s_InfoTabButton;
	if(DoButton_MenuTab(&s_InfoTabButton, FontIcon::INFO, g_Config.m_UiToolboxPage == UI_TOOLBOX_PAGE_INFO, &InfoTabButton, IGraphics::CORNER_T, &m_aAnimatorsSmallPage[SMALL_TAB_BROWSER_INFO], &ColorInactive, &ColorActive))
	{
		g_Config.m_UiToolboxPage = UI_TOOLBOX_PAGE_INFO;
	}
	Ui()->DoToolTip(&s_InfoTabButton, &InfoTabButton, Localize("Server info"));

	if(!g_Config.m_ClReivMenus)
	{
		static CButtonContainer s_FriendsTabButton;
		if(DoButton_MenuTab(&s_FriendsTabButton, FontIcon::HEART, g_Config.m_UiToolboxPage == UI_TOOLBOX_PAGE_FRIENDS, &FriendsTabButton, IGraphics::CORNER_T, &m_aAnimatorsSmallPage[SMALL_TAB_BROWSER_FRIENDS], &ColorInactive, &ColorActive))
		{
			g_Config.m_UiToolboxPage = UI_TOOLBOX_PAGE_FRIENDS;
		}
		Ui()->DoToolTip(&s_FriendsTabButton, &FriendsTabButton, Localize("Friends"));

		TextRender()->SetRenderFlags(0);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	}
}

void CMenus::RenderServerbrowserToolBox(CUIRect ToolBox)
{
	if(g_Config.m_ClReivMenus)
	{
		ReivStyle::DrawProfilePanel(ToolBox, 0.43f, ReivStyle::RADIUS);
		CUIRect Heading;
		ToolBox.HSplitTop(24.0f, &Heading, &ToolBox);
		Heading.Margin(3.0f, &Heading);
		if(g_Config.m_UiToolboxPage == UI_TOOLBOX_PAGE_FRIENDS)
			g_Config.m_UiToolboxPage = UI_TOOLBOX_PAGE_INFO;
		static CButtonContainer s_FilterButton, s_InfoButton;
		CUIRect FilterButton, InfoButton;
		Heading.VSplitMid(&InfoButton, &FilterButton, 3.0f);
		if(DoButton_Menu(&s_InfoButton, Localize("Server info"), g_Config.m_UiToolboxPage == UI_TOOLBOX_PAGE_INFO, &InfoButton))
			g_Config.m_UiToolboxPage = UI_TOOLBOX_PAGE_INFO;
		if(DoButton_Menu(&s_FilterButton, Localize("Filter"), g_Config.m_UiToolboxPage == UI_TOOLBOX_PAGE_FILTERS, &FilterButton))
			g_Config.m_UiToolboxPage = UI_TOOLBOX_PAGE_FILTERS;
	}
	else
		ToolBox.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.3f), IGraphics::CORNER_B, 4.0f);

	switch(g_Config.m_UiToolboxPage)
	{
	case UI_TOOLBOX_PAGE_FILTERS:
		RenderServerbrowserFilters(ToolBox);
		return;
	case UI_TOOLBOX_PAGE_INFO:
		RenderServerbrowserInfo(ToolBox);
		return;
	case UI_TOOLBOX_PAGE_FRIENDS:
		RenderServerbrowserFriends(ToolBox);
		return;
	default:
		dbg_assert_failed("ui_toolbox_page invalid");
	}
}

// Компоновка браузера: боковые панели, список и сведения о сервере.
void CMenus::RefreshBrowserFriends(bool UseInternet)
{
	const int64_t Now = time_get();
	const int Type = ServerBrowser()->GetCurrentType();
	const bool SwitchToInternet = UseInternet && Type != IServerBrowser::TYPE_INTERNET;
	if(!SwitchToInternet && (Now < m_NextBrowserFriendRefresh || ServerBrowser()->IsRefreshing() || ServerBrowser()->IsGettingServerlist()))
		return;
	m_NextBrowserFriendRefresh = Now + (Type == IServerBrowser::TYPE_LAN && !SwitchToInternet ? 30 : 15) * time_freq();
	ServerBrowser()->Refresh(SwitchToInternet ? IServerBrowser::TYPE_INTERNET : Type);
}

void CMenus::RenderServerbrowser(CUIRect MainView)
{
	UpdateCommunityCache(false);

	switch(g_Config.m_UiPage)
	{
	case PAGE_INTERNET:
		GameClient()->m_MenuBackground.ChangePosition(CMenuBackground::POS_BROWSER_INTERNET);
		break;
	case PAGE_LAN:
		GameClient()->m_MenuBackground.ChangePosition(CMenuBackground::POS_BROWSER_LAN);
		if(m_ForceRefreshLanPage)
		{
			RefreshBrowserTab(true);
			m_ForceRefreshLanPage = false;
		}
		break;
	case PAGE_FAVORITES:
		GameClient()->m_MenuBackground.ChangePosition(CMenuBackground::POS_BROWSER_FAVORITES);
		break;
	case PAGE_FAVORITE_COMMUNITY_1:
	case PAGE_FAVORITE_COMMUNITY_2:
	case PAGE_FAVORITE_COMMUNITY_3:
	case PAGE_FAVORITE_COMMUNITY_4:
	case PAGE_FAVORITE_COMMUNITY_5:
		GameClient()->m_MenuBackground.ChangePosition(g_Config.m_UiPage - PAGE_FAVORITE_COMMUNITY_1 + CMenuBackground::POS_BROWSER_CUSTOM0);
		break;
	default:
		dbg_assert_failed("ui_page invalid for RenderServerbrowser: %d", g_Config.m_UiPage);
	}

	bool Activated = false;
	if(g_Config.m_ClReivMenus)
	{
		RenderServerbrowserServerList(MainView, Activated);
		return;
	}

	CUIRect ServerList, StatusBox, ToolBox, TabBar;
	MainView.Draw(ms_ColorTabbarActive, IGraphics::CORNER_B, 10.0f);
	MainView.Margin(10.0f, &MainView);
	MainView.VSplitRight(205.0f, &ServerList, &ToolBox);
	ServerList.VSplitRight(5.0f, &ServerList, nullptr);
	if(g_Config.m_UiPage == PAGE_INTERNET || g_Config.m_UiPage == PAGE_FAVORITES)
	{
		CUIRect CommunityFilter;
		ToolBox.HSplitTop(COMMUNITY_TITLE_HEIGHT + COMMUNITY_VISIBLE_ROWS * COMMUNITY_ROW_HEIGHT, &CommunityFilter, &ToolBox);
		ToolBox.HSplitTop(8.0f, nullptr, &ToolBox);
		RenderServerbrowserCommunitiesFilter(CommunityFilter);
	}
	ToolBox.HSplitTop(24.0f, &TabBar, &ToolBox);
	ServerList.HSplitBottom(65.0f, &ServerList, &StatusBox);
	RenderServerbrowserServerList(ServerList, Activated);
	RenderServerbrowserStatusBox(StatusBox, Activated);
	RenderServerbrowserTabBar(TabBar);
	RenderServerbrowserToolBox(ToolBox);
}

template<typename F>
bool CMenus::PrintHighlighted(const char *pName, F &&PrintFn)
{
	const char *pStr = g_Config.m_BrFilterString;
	char aFilterStr[sizeof(g_Config.m_BrFilterString)];
	char aFilterStrTrimmed[sizeof(g_Config.m_BrFilterString)];
	while((pStr = str_next_token(pStr, IServerBrowser::SEARCH_EXCLUDE_TOKEN, aFilterStr, sizeof(aFilterStr))))
	{
		str_copy(aFilterStrTrimmed, str_utf8_skip_whitespaces(aFilterStr));
		str_utf8_trim_right(aFilterStrTrimmed);
		// highlight the parts that matches
		const char *pFilteredStr;
		int FilterLen = str_length(aFilterStrTrimmed);
		if(aFilterStrTrimmed[0] == '"' && aFilterStrTrimmed[FilterLen - 1] == '"')
		{
			aFilterStrTrimmed[FilterLen - 1] = '\0';
			pFilteredStr = str_comp(pName, &aFilterStrTrimmed[1]) == 0 ? pName : nullptr;
			FilterLen -= 2;
		}
		else
		{
			const char *pFilteredStrEnd;
			pFilteredStr = str_utf8_find_nocase(pName, aFilterStrTrimmed, &pFilteredStrEnd);
			if(pFilteredStr != nullptr && pFilteredStrEnd != nullptr)
				FilterLen = pFilteredStrEnd - pFilteredStr;
		}
		if(pFilteredStr && FilterLen > 0)
		{
			PrintFn(pFilteredStr, FilterLen);
			return true;
		}
	}
	return false;
}

CTeeRenderInfo CMenus::GetTeeRenderInfo(vec2 Size, const char *pSkinName, bool CustomSkinColors, int CustomSkinColorBody, int CustomSkinColorFeet) const
{
	CTeeRenderInfo TeeInfo;
	TeeInfo.Apply(GameClient()->m_Skins.Find(pSkinName));
	TeeInfo.ApplyColors(CustomSkinColors, CustomSkinColorBody, CustomSkinColorFeet);
	TeeInfo.m_Size = std::min(Size.x, Size.y);
	return TeeInfo;
}

void CMenus::ConchainFriendlistUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CMenus *pThis = ((CMenus *)pUserData);
	if(pResult->NumArguments() >= 1 && (pThis->Client()->State() == IClient::STATE_OFFLINE || pThis->Client()->State() == IClient::STATE_ONLINE))
	{
		pThis->FriendlistOnUpdate();
		pThis->Client()->ServerBrowserUpdate();
	}
}

void CMenus::ConchainFavoritesUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	if(pResult->NumArguments() >= 1 && g_Config.m_UiPage == PAGE_FAVORITES)
		((CMenus *)pUserData)->ServerBrowser()->Refresh(IServerBrowser::TYPE_FAVORITES);
}

void CMenus::ConchainCommunitiesUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CMenus *pThis = static_cast<CMenus *>(pUserData);
	if(pResult->NumArguments() >= 1 && (g_Config.m_UiPage == PAGE_INTERNET || g_Config.m_UiPage == PAGE_FAVORITES || (g_Config.m_UiPage >= PAGE_FAVORITE_COMMUNITY_1 && g_Config.m_UiPage <= PAGE_FAVORITE_COMMUNITY_5)))
	{
		pThis->UpdateCommunityCache(true);
		pThis->Client()->ServerBrowserUpdate();
	}
}

void CMenus::ConchainUiPageUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CMenus *pThis = static_cast<CMenus *>(pUserData);
	if(pResult->NumArguments() >= 1)
	{
		if(g_Config.m_UiPage >= PAGE_FAVORITE_COMMUNITY_1 && g_Config.m_UiPage <= PAGE_FAVORITE_COMMUNITY_5 &&
			(size_t)(g_Config.m_UiPage - PAGE_FAVORITE_COMMUNITY_1) >= pThis->ServerBrowser()->FavoriteCommunities().size())
		{
			// Reset page to internet when there is no favorite community for this page.
			g_Config.m_UiPage = PAGE_INTERNET;
		}

		pThis->SetMenuPage(g_Config.m_UiPage);
	}
}

void CMenus::UpdateCommunityCache(bool Force)
{
	if(g_Config.m_UiPage >= PAGE_FAVORITE_COMMUNITY_1 && g_Config.m_UiPage <= PAGE_FAVORITE_COMMUNITY_5 &&
		(size_t)(g_Config.m_UiPage - PAGE_FAVORITE_COMMUNITY_1) >= ServerBrowser()->FavoriteCommunities().size())
	{
		// Reset page to internet when there is no favorite community for this page,
		// i.e. when favorite community is removed via console while the page is open.
		// This also updates the community cache because the page is changed.
		SetMenuPage(PAGE_INTERNET);
	}
	else
	{
		ServerBrowser()->CommunityCache().Update(Force);
	}
}
