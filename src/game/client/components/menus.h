/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_CLIENT_COMPONENTS_MENUS_H
#define GAME_CLIENT_COMPONENTS_MENUS_H

#include <base/bytes.h>
#include <base/str.h>
#include <base/types.h>
#include <base/vmath.h>

#include <engine/console.h>
#include <engine/demo.h>
#include <engine/friends.h>
#include <engine/serverbrowser.h>
#include <engine/shared/config.h>
#include <engine/textrender.h>

#include <game/client/component.h>
#include <game/client/components/community_icons.h>
#include <game/client/components/mapimages.h>
#include <game/client/components/menus_ingame_touch_controls.h>
#include <game/client/components/menus_settings_controls.h>
#include <game/client/components/menus_start.h>
#include <game/client/components/skins7.h>
#include <game/client/lineinput.h>
#include <game/client/ui.h>
#include <game/client/ui_animation.h>
#include <game/voting.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class CMenus : public CComponent
{
	friend class CChat;
	std::shared_ptr<class IHttpRequest> m_pReivUpdateCheck;
	std::string m_ReivUpdateBuild, m_ReivUpdateHash, m_ReivObservedRelease;
	int64_t m_ReivUpdateNextCheck = 0;
	int64_t m_ReivOnlineSince = 0, m_ReivUpdateUntil = 0;
	std::shared_ptr<IHttpRequest> m_pTestNotice;
	std::string m_TestNoticeId, m_TestNoticeText;
	int64_t m_TestNoticeNextPoll = 0;
	int64_t m_TestNoticeUntil = 0;
	int64_t m_TestNoticeStarted = 0;
	void PollTestNotice();
	int64_t m_TestNoticeGameUntil = 0;
	bool m_TestNoticeUpdate = false;
	float m_NoticeIslandVisibility = 0.0f;
	void RenderNoticeIsland(bool Interactive);
	void PollReivUpdate();
	struct SMessengerConversation
	{
		std::string m_Id, m_Name, m_Body, m_Kind, m_Time;
		std::string m_Skin;
		int64_t m_Newest = 0, m_Unread = 0, m_LastSeen = 0;
		int m_SkinBody = 0, m_SkinFeet = 0;
		bool m_Online = false, m_Deleted = false, m_CustomSkinColors = false;
	};
	struct SMessengerMessage
	{
		struct SReaction
		{
			std::string m_Emoji, m_AccountId, m_Name;
		};
		std::string m_Body, m_Kind, m_Time, m_Author, m_AuthorId, m_Quote, m_QuoteAuthor, m_ForwardedAuthor;
		std::string m_TeeSkin, m_PetSkin;
		std::vector<SReaction> m_vReactions;
		int64_t m_Id = 0, m_Reply = 0;
		int m_TeeBody = 0, m_TeeFeet = 0, m_PetBody = 0, m_PetFeet = 0;
		bool m_Mine = false, m_Delivered = false, m_Read = false, m_Edited = false, m_Deleted = false, m_QuoteDeleted = false;
		bool m_TeeCustom = false, m_PetCustom = false, m_HasMeta = false, m_HasAppearance = false, m_Failed = false;
	};
	enum class EMessengerRequest
	{
		LIST,
		HISTORY,
		SEND,
		RECEIPT,
		TYPING,
		REACTION,
		PRIVACY,
		BLOCK,
		EDIT,
		DELETE_MSG
	};
	std::shared_ptr<IHttpRequest> m_pMessengerRead, m_pMessengerWrite, m_pMessengerDelivery;
	std::shared_ptr<IHttpRequest> m_pMessengerTranslation;
	std::unordered_map<int64_t, std::string> m_MessengerTranslations;
	std::unordered_map<std::string, std::string> m_MessengerDrafts;
	std::unordered_map<std::string, int> m_MessengerStickerUsage;
	std::unordered_map<std::string, int64_t> m_MessengerUnreadCache;
	bool m_MessengerUnreadCacheDirty = true;
	int64_t m_MessengerTranslationId = 0, m_MessengerNextTranslation = 0;
	int m_MessengerTranslationLanguage = -1;
	EMessengerRequest m_MessengerReadKind = EMessengerRequest::LIST, m_MessengerWriteKind = EMessengerRequest::SEND;
	std::vector<SMessengerConversation> m_vMessengerConversations;
	std::vector<SMessengerMessage> m_vMessengerMessages;
	SMessengerMessage m_MessengerForwardPreview;
	std::string m_MessengerAccount, m_MessengerPeer, m_MessengerPeerName, m_MessengerFetchPeer;
	std::string m_MessengerSearch, m_MessengerFetchSearch, m_MessengerWritePeer, m_MessengerNotice;
	int64_t m_MessengerReactionMessage = 0;
	std::string m_MessengerReactionEmoji;
	std::string m_MessengerNonce, m_MessengerAttempt, m_MessengerDraftAtSend;
	std::string m_MessengerLastNotifiedPeer;
	int64_t m_MessengerLastNotifiedId = 0;
	int64_t m_MessengerClearedThrough = 0;
	CLineInputBuffered<2001> m_MessengerInput;
	CLineInputBuffered<121> m_MessengerSearchInput;
	CLineInputBuffered<121> m_MessengerChatSearchInput;
	CScrollRegion m_MessengerScroll, m_MessengerListScroll;
	int64_t m_MessengerNextList = 0, m_MessengerNextHistory = 0, m_MessengerNextTyping = 0, m_MessengerPauseUntil = 0;
	int64_t m_MessengerBefore = 0, m_MessengerFetchBefore = 0, m_MessengerReply = 0, m_MessengerEditId = 0, m_MessengerJump = 0;
	int64_t m_MessengerHighlightId = 0, m_MessengerHighlightUntil = 0;
	int64_t m_MessengerReadThrough = 0, m_MessengerAcknowledging = 0, m_MessengerVisibleThrough = 0;
	int64_t m_MessengerPeerLastSeen = 0;
	int m_MessengerNewBelowCount = 0;
	int m_MessengerSearchMatchIndex = 0;
	bool m_MessengerVisible = false, m_MessengerTyping = false, m_MessengerBlocked = false, m_MessengerScrollEnd = false;
	bool m_MessengerPeerOnline = false, m_MessengerAtBottom = true, m_MessengerPreserveScroll = false;
	bool m_MessengerSearchOpen = false, m_MessengerSearchFocus = false;
	float m_MessengerSearchAnim = 0.0f;
	float m_MessengerScrollPrevMax = 0.0f;
	bool m_MessengerPrivacyOpen = false;
	bool m_MessengerSending = false;
	const char *m_pMessengerStatus = "";
	IGraphics::CTextureHandle m_aEmojiTextures[13];
	bool m_aEmojiTextureLoaded[13]{};
	std::vector<const char *> FindReivEmoji(const char *pQuery) const;
	void DrawEmojiIcon(const CUIRect &Rect, const char *pEmoji, float Alpha = 1.0f);
	void LoadMessengerPersistence();
	void SaveMessengerUnreadCache();
	void SaveStickerUsage() const;
	void RenderReivCommunityLayout(CUIRect View, bool Chat, CUIRect &Sidebar, CUIRect &Main);
	void RenderReivMessenger(CUIRect View);
	void TickReivMessenger();
	std::string MessengerClearPath() const;
	void SelectMessengerPeer(const std::string &Id, const std::string &Name);
	bool MessengerIsGlobal() const { return m_MessengerPeer == "global"; }
	std::string MessengerConversationPath() const;
	bool RequestMessenger(EMessengerRequest Kind, const std::string &Path, const std::string *pBody = nullptr);
	void SendMessenger(const char *pKind, const char *pBody, const char *pForwardedAuthor = nullptr);
	void EditMessengerMessage(int64_t MessageId, const char *pBody);
	void DeleteMessengerMessage(int64_t MessageId);
	void ToggleMessengerReaction(int64_t MessageId, const char *pEmoji);
	static CUi::EPopupMenuFunctionResult PopupReactionCatalog(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupForwardTarget(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupDeleteConfirm(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupBlockConfirm(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupUserContext(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupMessageContext(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupHeaderActions(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupStickerEmojiPanel(void *pContext, CUIRect View, bool Active);
	static CUi::EPopupMenuFunctionResult PopupPetSkinPicker(void *pContext, CUIRect View, bool Active);

	static ColorRGBA ms_GuiColor;
	static ColorRGBA ms_ColorTabbarInactiveOutgame;
	static ColorRGBA ms_ColorTabbarActiveOutgame;
	static ColorRGBA ms_ColorTabbarHoverOutgame;
	static ColorRGBA ms_ColorTabbarInactiveIngame;
	static ColorRGBA ms_ColorTabbarActiveIngame;
	static ColorRGBA ms_ColorTabbarHoverIngame;
	static ColorRGBA ms_ColorTabbarInactive;
	static ColorRGBA ms_ColorTabbarActive;
	static ColorRGBA ms_ColorTabbarHover;

public:
	const char *OnlineNoticeIslandText() const;
	// Width of the image in DoButton_Menu, relative to the button height
	static constexpr float BUTTON_IMAGE_WIDTH_FACTOR = 4.0f;

	int DoButton_Toggle(const void *pId, int Checked, const CUIRect *pRect, bool Active, unsigned Flags = BUTTONFLAG_LEFT);
	int DoButton_Menu(CButtonContainer *pButtonContainer, const char *pText, int Checked, const CUIRect *pRect, unsigned Flags = BUTTONFLAG_LEFT, const char *pImageName = nullptr, int Corners = IGraphics::CORNER_ALL, float Rounding = 5.0f, float FontFactor = 0.0f, ColorRGBA Color = ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), const void *pImageHotId = nullptr);
	int DoButton_MenuTab(CButtonContainer *pButtonContainer, const char *pText, int Checked, const CUIRect *pRect, int Corners, SUIAnimator *pAnimator = nullptr, const ColorRGBA *pDefaultColor = nullptr, const ColorRGBA *pActiveColor = nullptr, const ColorRGBA *pHoverColor = nullptr, float EdgeRounding = 10.0f, const CCommunityIcon *pCommunityIcon = nullptr);

	int DoButton_CheckBox_Common(const void *pId, const char *pText, const char *pBoxText, const CUIRect *pRect, unsigned Flags);
	int DoButton_CheckBox(const void *pId, const char *pText, int Checked, const CUIRect *pRect);
	int DoButton_CheckBoxAutoVMarginAndSet(const void *pId, const char *pText, int *pValue, CUIRect *pRect, float VMargin);
	int DoButton_CheckBox_Number(const void *pId, const char *pText, int Checked, const CUIRect *pRect);

	bool DoLine_RadioMenu(CUIRect &View, const char *pLabel, std::vector<CButtonContainer> &vButtonContainers, const std::vector<const char *> &vLabels, const std::vector<int> &vValues, int &Value);

private:
	CUi::SColorPickerPopupContext m_ColorPickerPopupContext;
	ColorHSLA DoLine_ColorPicker(CButtonContainer *pResetId, float LineSize, float LabelSize, float BottomMargin, CUIRect *pMainRect, const char *pText, unsigned int *pColorValue, ColorRGBA DefaultColor, bool CheckBoxSpacing = true, int *pCheckBoxValue = nullptr, bool Alpha = false);
	ColorHSLA DoButton_ColorPicker(const CUIRect *pRect, unsigned int *pHslaColor, bool Alpha);

	int DoButton_GridHeader(const void *pId, const char *pText, int Checked, const CUIRect *pRect, int Align = TEXTALIGN_ML);
	int DoButton_Favorite(const void *pButtonId, const void *pParentId, bool Checked, const CUIRect *pRect);

	std::optional<std::chrono::nanoseconds> m_SkinList7LastRefreshTime;
	std::optional<std::chrono::nanoseconds> m_SkinPartsList7LastRefreshTime;

	int m_DirectionQuadContainerIndex;

	// menus_settings_assets.cpp
public:
	struct SCustomItem
	{
		IGraphics::CTextureHandle m_RenderTexture;

		char m_aName[50];

		bool operator<(const SCustomItem &Other) const { return str_comp(m_aName, Other.m_aName) < 0; }
	};

	struct SCustomEntities : public SCustomItem
	{
		struct SEntitiesImage
		{
			IGraphics::CTextureHandle m_Texture;
		};
		SEntitiesImage m_aImages[MAP_IMAGE_MOD_TYPE_COUNT];
	};

	struct SCustomGame : public SCustomItem
	{
	};

	struct SCustomEmoticon : public SCustomItem
	{
	};

	struct SCustomParticle : public SCustomItem
	{
	};

	struct SCustomHud : public SCustomItem
	{
	};

	struct SCustomExtras : public SCustomItem
	{
	};

protected:
	std::vector<SCustomEntities> m_vEntitiesList;
	std::vector<SCustomGame> m_vGameList;
	std::vector<SCustomEmoticon> m_vEmoticonList;
	std::vector<SCustomParticle> m_vParticlesList;
	std::vector<SCustomHud> m_vHudList;
	std::vector<SCustomExtras> m_vExtrasList;

	bool m_IsInit = false;

	static void LoadEntities(struct SCustomEntities *pEntitiesItem, void *pUser);
	static int EntitiesScan(const char *pName, int IsDir, int DirType, void *pUser);

	static int GameScan(const char *pName, int IsDir, int DirType, void *pUser);
	static int EmoticonsScan(const char *pName, int IsDir, int DirType, void *pUser);
	static int ParticlesScan(const char *pName, int IsDir, int DirType, void *pUser);
	static int HudScan(const char *pName, int IsDir, int DirType, void *pUser);
	static int ExtrasScan(const char *pName, int IsDir, int DirType, void *pUser);

	static void ConchainAssetsEntities(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainAssetGame(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainAssetParticles(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainAssetEmoticons(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainAssetHud(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainAssetExtras(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);

	void ClearCustomItems(int CurTab);

	int m_MenuPage;
	int m_GamePage;
	int m_TransitionWindow = -1;
	int64_t m_WindowTransition = 0;
	int64_t m_IslandMenuOpened = 0;
	bool m_MenuOpenedFromIsland = false;
	int64_t m_IslandMenuClosed = 0;
	int64_t m_QuitClosingAt = 0;
	IGraphics::CTextureHandle m_aMenuCursorTextures[1];
	int64_t m_MenuClickAt = 0;
	vec2 m_MenuClickPosition = vec2(0, 0);
	int m_Popup;
	bool m_ShowStart;
	bool m_MenuActive;

	bool m_DummyNamePlatePreview = false;

	class CJoinTutorial
	{
	public:
		bool m_Queued = false;
		enum class EStatus
		{
			REFRESHING,
			SERVER_LIST_ERROR,
			NO_TUTORIAL_AVAILABLE,
		};
		EStatus m_Status = EStatus::REFRESHING;
		bool m_TryRefresh = false;
		bool m_TriedRefresh = false;
		enum class ELocalServerState
		{
			NOT_TRIED,
			TRY,
			WAITING_STOP,
			WAITING_START,
		};
		ELocalServerState m_LocalServerState = ELocalServerState::NOT_TRIED;
		std::chrono::nanoseconds m_StateChange = std::chrono::nanoseconds(0);
	};
	CJoinTutorial m_JoinTutorial;

	bool m_CreateDefaultFavoriteCommunities = false;
	bool m_ForceRefreshLanPage = false;

	char m_aNextServer[256];

	// images
	struct CMenuImage
	{
		char m_aName[64];
		IGraphics::CTextureHandle m_OrgTexture;
		IGraphics::CTextureHandle m_GreyTexture;
	};
	std::vector<CMenuImage> m_vMenuImages;
	static int MenuImageScan(const char *pName, int IsDir, int DirType, void *pUser);
	const CMenuImage *FindMenuImage(const char *pName);

	// loading
	class CLoadingState
	{
	public:
		std::chrono::nanoseconds m_LastRender{0};
		int m_Current;
		int m_Total;
	};
	CLoadingState m_LoadingState;

	//
	char m_aMessageTopic[512];
	char m_aMessageBody[512];
	char m_aMessageButton[512];

	CUIElement m_RefreshButton;
	CUIElement m_ConnectButton;

	// generic popups
	typedef void (CMenus::*FPopupButtonCallback)();
	void DefaultButtonCallback()
	{
		// do nothing
	}
	enum
	{
		BUTTON_CONFIRM = 0, // confirm / yes / close / ok
		BUTTON_CANCEL, // cancel / no
		NUM_BUTTONS
	};
	char m_aPopupTitle[128];
	char m_aPopupMessage[IO_MAX_PATH_LENGTH + 256];
	struct
	{
		char m_aLabel[64];
		int m_NextPopup;
		FPopupButtonCallback m_pfnCallback;
	} m_aPopupButtons[NUM_BUTTONS];

	void PopupMessage(const char *pTitle, const char *pMessage,
		const char *pButtonLabel, int NextPopup = POPUP_NONE, FPopupButtonCallback pfnButtonCallback = &CMenus::DefaultButtonCallback);
	void PopupConfirm(const char *pTitle, const char *pMessage,
		const char *pConfirmButtonLabel, const char *pCancelButtonLabel,
		FPopupButtonCallback pfnConfirmButtonCallback = &CMenus::DefaultButtonCallback, int ConfirmNextPopup = POPUP_NONE,
		FPopupButtonCallback pfnCancelButtonCallback = &CMenus::DefaultButtonCallback, int CancelNextPopup = POPUP_NONE);

	// some settings
	static float ms_ButtonHeight;
	static float ms_ListheaderHeight;
	static float ms_ListitemAdditionalHeight;

	// for settings
	bool m_NeedRestartGraphics;
	bool m_NeedRestartSound;
	bool m_NeedRestartUpdate;
	bool m_NeedSendinfo;
	bool m_NeedSendDummyinfo;

	// for map download popup
	struct SConnectionVisual
	{
		char m_aStage[256]{};
		std::chrono::nanoseconds m_SampleAt{};
		int m_Total = 0;
		int m_SampleBytes = 0;
		float m_BytesPerSecond = -1.0f;
		UiAnimation::CFloat m_CancelSpace, m_Fill, m_Known, m_StageOpacity;
	};
	SConnectionVisual m_ConnectionVisual;

	// for password popup
	CLineInput m_PasswordInput;

	// for call vote
	int m_CallvoteSelectedOption;
	int m_CallvoteSelectedPlayer;
	CLineInputBuffered<VOTE_REASON_LENGTH> m_CallvoteReasonInput;
	CLineInputBuffered<64> m_FilterInput;
	bool m_ControlPageOpening;

	// demo
	enum
	{
		SORT_DEMONAME = 0,
		SORT_MARKERS,
		SORT_LENGTH,
		SORT_DATE,
	};

	class CDemoItem
	{
	public:
		char m_aFilename[IO_MAX_PATH_LENGTH];
		char m_aName[IO_MAX_PATH_LENGTH];
		bool m_IsDir;
		bool m_IsLink;
		int m_StorageType;
		time_t m_Date;
		int64_t m_Size;

		bool m_InfosLoaded;
		bool m_Valid;
		CDemoHeader m_Info;
		CTimelineMarkers m_TimelineMarkers;
		CMapInfo m_MapInfo;

		int NumMarkers() const
		{
			return std::clamp<int>(bytes_be_to_uint(m_TimelineMarkers.m_aNumTimelineMarkers), 0, MAX_TIMELINE_MARKERS);
		}

		int Length() const
		{
			return bytes_be_to_uint(m_Info.m_aLength);
		}

		unsigned MapSize() const
		{
			return bytes_be_to_uint(m_Info.m_aMapSize);
		}

		bool operator<(const CDemoItem &Other) const
		{
			if(!str_comp(Other.m_aFilename, ".."))
				return false;
			if(!str_comp(m_aFilename, ".."))
				return true;
			if(m_IsDir && !Other.m_IsDir)
				return true;
			if(!m_IsDir && Other.m_IsDir)
				return false;

			const CDemoItem &Left = g_Config.m_BrDemoSortOrder ? Other : *this;
			const CDemoItem &Right = g_Config.m_BrDemoSortOrder ? *this : Other;

			if(g_Config.m_BrDemoSort == SORT_DEMONAME)
				return str_comp_filenames(Left.m_aFilename, Right.m_aFilename) < 0;
			if(g_Config.m_BrDemoSort == SORT_DATE)
				return Left.m_Date < Right.m_Date;

			if(!Other.m_InfosLoaded)
				return m_InfosLoaded;
			if(!m_InfosLoaded)
				return !Other.m_InfosLoaded;

			if(g_Config.m_BrDemoSort == SORT_MARKERS)
				return Left.NumMarkers() < Right.NumMarkers();
			if(g_Config.m_BrDemoSort == SORT_LENGTH)
				return Left.Length() < Right.Length();

			// Unknown sort
			return true;
		}
	};

	char m_aCurrentDemoFolder[IO_MAX_PATH_LENGTH];
	char m_aCurrentDemoSelectionName[IO_MAX_PATH_LENGTH];
	CLineInputBuffered<IO_MAX_PATH_LENGTH> m_DemoRenameInput;
	CLineInputBuffered<IO_MAX_PATH_LENGTH> m_DemoSliceInput;
	CLineInputBuffered<IO_MAX_PATH_LENGTH> m_DemoSearchInput;
	int m_ReivDemoFilter = 0;
#if defined(CONF_VIDEORECORDER)
	CLineInputBuffered<IO_MAX_PATH_LENGTH> m_DemoRenderInput;
#endif
	int m_DemolistSelectedIndex;
	bool m_DemolistSelectedReveal = false;
	int m_DemolistStorageType;
	bool m_DemolistMultipleStorages = false;
	int m_Speed = 4;
	bool m_StartPaused = false;

	std::chrono::nanoseconds m_DemoPopulateStartTime{0};

	void DemolistOnUpdate(bool Reset);
	void DemolistSelectNeighbor();
	static int DemolistFetchCallback(const CFsFileInfo *pInfo, int IsDir, int StorageType, void *pUser);

	// friends
	class CFriendItem
	{
		char m_aName[MAX_NAME_LENGTH];
		char m_aClan[MAX_CLAN_LENGTH];
		const CServerInfo *m_pServerInfo;
		int m_FriendState;
		bool m_IsPlayer;
		bool m_IsAfk;
		// skin info 0.6
		char m_aSkin[MAX_SKIN_LENGTH];
		bool m_CustomSkinColors;
		int m_CustomSkinColorBody;
		int m_CustomSkinColorFeet;
		// skin info 0.7
		char m_aaSkin7[protocol7::NUM_SKINPARTS][protocol7::MAX_SKIN_LENGTH];
		bool m_aUseCustomSkinColor7[protocol7::NUM_SKINPARTS];
		int m_aCustomSkinColor7[protocol7::NUM_SKINPARTS];

	public:
		CFriendItem(const CFriendInfo *pFriendInfo) :
			m_pServerInfo(nullptr),
			m_IsPlayer(false),
			m_IsAfk(false),
			m_CustomSkinColors(false),
			m_CustomSkinColorBody(0),
			m_CustomSkinColorFeet(0)
		{
			str_copy(m_aName, pFriendInfo->m_aName);
			str_copy(m_aClan, pFriendInfo->m_aClan);
			m_FriendState = m_aName[0] == '\0' ? IFriends::FRIEND_CLAN : IFriends::FRIEND_PLAYER;
			m_aSkin[0] = '\0';
			for(int Part = 0; Part < protocol7::NUM_SKINPARTS; Part++)
			{
				m_aaSkin7[Part][0] = '\0';
				m_aUseCustomSkinColor7[Part] = false;
				m_aCustomSkinColor7[Part] = 0;
			}
		}
		CFriendItem(const CServerInfo::CClient &CurrentClient, const CServerInfo *pServerInfo) :
			m_pServerInfo(pServerInfo),
			m_FriendState(CurrentClient.m_FriendState),
			m_IsPlayer(CurrentClient.m_Player),
			m_IsAfk(CurrentClient.m_Afk),
			m_CustomSkinColors(CurrentClient.m_CustomSkinColors),
			m_CustomSkinColorBody(CurrentClient.m_CustomSkinColorBody),
			m_CustomSkinColorFeet(CurrentClient.m_CustomSkinColorFeet)
		{
			str_copy(m_aName, CurrentClient.m_aName);
			str_copy(m_aClan, CurrentClient.m_aClan);
			str_copy(m_aSkin, CurrentClient.m_aSkin);
			for(int Part = 0; Part < protocol7::NUM_SKINPARTS; Part++)
			{
				str_copy(m_aaSkin7[Part], CurrentClient.m_aaSkin7[Part]);
				m_aUseCustomSkinColor7[Part] = CurrentClient.m_aUseCustomSkinColor7[Part];
				m_aCustomSkinColor7[Part] = CurrentClient.m_aCustomSkinColor7[Part];
			}
		}

		const char *Name() const { return m_aName; }
		const char *Clan() const { return m_aClan; }
		const CServerInfo *ServerInfo() const { return m_pServerInfo; }
		int FriendState() const { return m_FriendState; }
		bool IsPlayer() const { return m_IsPlayer; }
		bool IsAfk() const { return m_IsAfk; }
		// 0.6 skin
		const char *Skin() const { return m_aSkin; }
		bool CustomSkinColors() const { return m_CustomSkinColors; }
		int CustomSkinColorBody() const { return m_CustomSkinColorBody; }
		int CustomSkinColorFeet() const { return m_CustomSkinColorFeet; }
		// 0.7 skin
		const char *Skin7(int Part) const { return m_aaSkin7[Part]; }
		bool UseCustomSkinColor7(int Part) const { return m_aUseCustomSkinColor7[Part]; }
		int CustomSkinColor7(int Part) const { return m_aCustomSkinColor7[Part]; }

		const void *ListItemId() const { return &m_aName; }
		const void *RemoveButtonId() const { return &m_FriendState; }
		const void *CommunityTooltipId() const { return &m_IsPlayer; }
		const void *SkinTooltipId() const { return &m_aSkin; }

		bool operator<(const CFriendItem &Other) const
		{
			const int Result = str_comp_nocase(m_aName, Other.m_aName);
			return Result < 0 || (Result == 0 && str_comp_nocase(m_aClan, Other.m_aClan) < 0);
		}
	};

	enum
	{
		FRIEND_PLAYER_ON = 0,
		FRIEND_CLAN_ON,
		FRIEND_OFF,
		NUM_FRIEND_TYPES
	};
	std::vector<CFriendItem> m_avFriends[NUM_FRIEND_TYPES];
	std::optional<CFriendItem> m_RemoveFriend;

	// found in menus.cpp
	void Render();
	void RenderPopupFullscreen(CUIRect Screen);
	void RenderReivOnboarding(CUIRect Screen);
	void RenderReivConnection(const char *pDirectStage = nullptr);
	void RenderDemoLoading(CUIRect Screen);
#if defined(CONF_VIDEORECORDER)
	void PopupConfirmDemoReplaceVideo();
#endif
	enum class ELoginProvider
	{
		STEAM,
		DISCORD,
		TELEGRAM,
		GUEST
	};
	bool DoReivProviderButton(CButtonContainer &Id, const CUIRect &Rect, ELoginProvider Provider, const char *pLabel, bool Interactive = true, bool Linked = false);
	bool DoReivGameButton(CButtonContainer &Id, const CUIRect &Rect, const char *pText, const char *pIcon, bool Active = false, bool Primary = false, bool Danger = false);
	void RenderMenubar(CUIRect Box, IClient::EClientState ClientState);
	void RenderNews(CUIRect MainView);
	static void ConchainBackgroundEntities(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainUpdateMusicState(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	void UpdateMusicState();

	// found in menus_demo.cpp
	vec2 m_DemoControlsPositionOffset = vec2(0.0f, 0.0f);
	bool m_PausedBeforeSeeking;
	float m_PrevSeekAmount;
	float m_LastPauseChange = -1.0f;
	float m_LastSpeedChange = -1.0f;
	static constexpr int DEFAULT_SKIP_DURATION_INDEX = 3;
	int m_SkipDurationIndex = DEFAULT_SKIP_DURATION_INDEX;
	static bool DemoFilterChat(const void *pData, int Size, void *pUser);
	bool FetchHeader(CDemoItem &Item);
	void FetchAllHeaders();
	void HandleDemoSeeking(float PositionToSeek, float TimeToSeek);
	void RenderDemoPlayer(CUIRect MainView);
	void RenderDemoPlayerSliceSavePopup(CUIRect MainView);
	bool m_DemoBrowserListInitialized = false;
	void RenderDemoBrowser(CUIRect MainView);
	void RenderDemoBrowserList(CUIRect ListView, bool &WasListboxItemActivated);
	void RenderDemoBrowserDetails(CUIRect DetailsView);
	void RenderDemoBrowserButtons(CUIRect ButtonsView, bool WasListboxItemActivated);
	void PopupConfirmPlayDemo();
	void PopupConfirmDeleteDemo();
	void PopupConfirmDeleteFolder();
	static void ConchainDemoPlay(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainDemoSpeed(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);

	// found in menus_ingame.cpp
	STextContainerIndex m_MotdTextContainerIndex;
	void RenderGame(CUIRect MainView);
	void PopupConfirmDisconnect();
	void PopupConfirmDisconnectDummy();
	void PopupConfirmDiscardTouchControlsChanges();
	void PopupConfirmResetTouchControls();
	void PopupConfirmImportTouchControlsClipboard();
	void PopupConfirmDeleteButton();
	void PopupCancelDeselectButton();
	void PopupConfirmSelectedNotVisible();
	void PopupConfirmChangeSelectedButton();
	void PopupCancelChangeSelectedButton();
	void PopupConfirmTurnOffEditor();
	void PopupConfirmOpenWiki();
	void RenderPlayers(CUIRect MainView);
	void RenderServerInfo(CUIRect MainView);
	void RenderServerInfoMotd(CUIRect Motd);
	void RenderServerControl(CUIRect MainView);
	bool RenderServerControlKick(CUIRect MainView, bool FilterSpectators, bool UpdateScroll);
	bool RenderServerControlServer(CUIRect MainView, bool UpdateScroll);
	void RenderIngameHint();

	// found in menus_browser.cpp
	int m_SelectedIndex;
	bool m_ServerBrowserShouldRevealSelection;
	std::vector<CUIElement *> m_avpServerBrowserUiElements[IServerBrowser::NUM_TYPES];
	std::vector<char> m_vServerbrowserElementIds[IServerBrowser::NUM_TYPES];
	void RenderServerbrowserServerList(CUIRect View, bool &WasListboxItemActivated);
	void RenderServerbrowserStatusBox(CUIRect StatusBox, bool WasListboxItemActivated);
	void PopupConfirmSwitchServer();
	void RenderServerbrowserFilters(CUIRect View);
	void ResetServerbrowserFilters();
	void RenderServerbrowserDDNetFilter(CUIRect View,
		IFilterList &Filter,
		float ItemHeight, int MaxItems, int ItemsPerRow,
		CScrollRegion &ScrollRegion, std::vector<unsigned char> &vItemIds,
		bool UpdateCommunityCacheOnChange,
		const std::function<const char *(int ItemIndex)> &GetItemName,
		const std::function<void(int ItemIndex, CUIRect Item, const void *pItemId, bool Active)> &RenderItem);
	void RenderServerbrowserCommunitiesFilter(CUIRect View);
	void RenderServerbrowserCountriesFilter(CUIRect View);
	void RenderServerbrowserTypesFilter(CUIRect View);
	struct SPopupCountrySelectionContext
	{
		CMenus *m_pMenus;
		int m_Selection;
		bool m_New;
	};
	static CUi::EPopupMenuFunctionResult PopupCountrySelection(void *pContext, CUIRect View, bool Active);
	void RenderServerbrowserInfo(CUIRect View);
	void RenderServerbrowserInfoScoreboard(CUIRect View, const CServerInfo *pSelectedServer);
	void RenderServerbrowserFriends(CUIRect View, bool ReivPage = false);
	void RefreshBrowserFriends(bool UseInternet = false);
	int64_t m_NextBrowserFriendRefresh = 0;
	void FriendlistOnUpdate();
	void PopupConfirmRemoveFriend();
	void RenderServerbrowserTabBar(CUIRect TabBar);
	void RenderServerbrowserToolBox(CUIRect ToolBox);
	void RenderServerbrowser(CUIRect MainView);
	template<typename F>
	bool PrintHighlighted(const char *pName, F &&PrintFn);
	CTeeRenderInfo GetTeeRenderInfo(vec2 Size, const char *pSkinName, bool CustomSkinColors, int CustomSkinColorBody, int CustomSkinColorFeet) const;
	static void ConchainFriendlistUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainFavoritesUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainCommunitiesUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	static void ConchainUiPageUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData);
	void UpdateCommunityCache(bool Force);

	// found in menus_settings.cpp
	void RenderSettings(CUIRect MainView);
	bool m_ProfileShowReiv = true;
	bool m_FriendProfileShowReiv = true;
	std::string m_FriendProfileId;
	std::string m_EditingAliasId;
	CLineInputBuffered<61, 15> m_FriendAliasInput;
	std::string m_FriendProfileFallbackName;
	// A scoreboard guest has a DDStats nickname, but no Reiv account ID.
	static constexpr const char *DDSTATS_PROFILE = "@ddstats";
	int m_DDStatsClientId = -1;
	std::string m_DDStatsSkin;
	bool m_DDStatsCustomColors = false;
	int m_DDStatsBody = 0;
	int m_DDStatsFeet = 0;
	bool m_ProfileReturnToMessenger = false;
	void OpenMessengerProfile(const char *pId, const char *pName);
	bool ReturnToMessengerFromProfile();
	int m_FriendProfileReturnTab = -1;
	void RenderProfileSourceSwitch(CUIRect View, bool *pShowReiv = nullptr);
	void RenderLocalProfile(CUIRect View, const char *pFriendId = nullptr);
	void RenderReivFriends(CUIRect View);
	int m_ReivServerView = 0;
	int m_ReivServerSort = -1;
	int m_ReivServerSecondarySort = -1;
	UiAnimation::CFloat m_GamePageHeight;
	bool m_OpenPetTab = false;
	void RenderReivKeyBind(CUIRect &Column, CButtonContainer &Button, CButtonContainer &Clear, const char *pLabel, int &KeyCode, int &Modifiers);
	void RenderReivSettings(CUIRect View);
	void RenderQuickMessageSettings(CUIRect View);
	void RenderWarSettings(CUIRect View);
	void RenderIslandSettings(CUIRect View);
	void RenderPetSettings(CUIRect View);
	bool RenderHslaScrollbars(CUIRect *pRect, unsigned int *pColor, bool Alpha, float DarkestLight);

	// found in menus_settings_assets.cpp
	void RenderSettingsAssets(CUIRect MainView);

	// found in menus_settings_appearance.cpp
	void RenderSettingsAppearance(CUIRect MainView);
	void DoLaserPreview(const CUIRect *pRect, ColorHSLA OutlineColor, ColorHSLA InnerColor, int LaserType);

	// found in menus_settings_controls.cpp
	// TODO: Change PopupConfirm to avoid using a function pointer to a CMenus
	//       member function, to move this function to CMenusSettingsControls
	void ResetSettingsControls();

	// found in menus_settings_credits.cpp
	void RenderSettingsCredits(CUIRect MainView);

	// found in menus_settings_ddnet.cpp
	void RenderSettingsDDNet(CUIRect MainView);

	// found in menus_settings_general.cpp
	void RenderSettingsGeneral(CUIRect MainView);
	void RenderSettingsGeneralClassic(CUIRect MainView);
	void RenderThemeSelection(CUIRect MainView);

	// found in menus_settings_graphics.cpp
	void RenderSettingsGraphics(CUIRect MainView);

	// found in menus_settings_language.cpp
	void RenderLanguageSettings(CUIRect MainView);
	bool RenderLanguageSelection(CUIRect MainView);

	// found in menus_settings_player.cpp
	void RenderSettingsPlayer(CUIRect MainView);

	// found in menus_settings_sound.cpp
	void RenderSettingsSound(CUIRect MainView);

	// found in menus_settings_tee.cpp
	void RenderSettingsTee(CUIRect MainView);
	bool m_SkinListScrollToSelected = false;

	// found in menus_settings_tee7.cpp
	void RenderSettingsTee7(CUIRect MainView);
	void PopupConfirmDeleteSkin7();
	void RenderSettingsTeeCustom7(CUIRect MainView);
	void RenderSkinSelection7(CUIRect MainView);
	void RenderSkinPartSelection7(CUIRect MainView);
	bool m_CustomSkinMenu = false;
	int m_TeePartSelected = protocol7::SKINPART_BODY;
	const CSkins7::CSkin *m_pSelectedSkin = nullptr;
	int m_SelectedSkinIndex7 = -1;
	int m_DeletedSkinIndex7 = -1;
	CLineInputBuffered<protocol7::MAX_SKIN_ARRAY_SIZE, protocol7::MAX_SKIN_LENGTH> m_SkinNameInput;
	bool m_SkinPartListNeedsUpdate = false;

	std::vector<CButtonContainer> m_vButtonContainersNamePlateShow = {{}, {}, {}, {}};
	std::vector<CButtonContainer> m_vButtonContainersNamePlateKeyPresses = {{}, {}, {}, {}};
	std::vector<CButtonContainer> m_vButtonContainersAntiPingPlayers = {{}, {}, {}};

	class CMapListItem
	{
	public:
		char m_aFilename[IO_MAX_PATH_LENGTH];
		bool m_IsDirectory;
	};
	class CPopupMapPickerContext
	{
	public:
		std::vector<CMapListItem> m_vMaps;
		char m_aCurrentMapFolder[IO_MAX_PATH_LENGTH] = "";
		static int MapListFetchCallback(const CFsFileInfo *pInfo, int IsDir, int StorageType, void *pUser);
		void MapListPopulate();
		CMenus *m_pMenus;
		int m_Selection;
	};

	static bool CompareFilenameAscending(const CMapListItem Lhs, const CMapListItem Rhs)
	{
		if(str_comp(Rhs.m_aFilename, "..") == 0)
			return false;
		if(str_comp(Lhs.m_aFilename, "..") == 0)
			return true;
		if(Lhs.m_IsDirectory != Rhs.m_IsDirectory)
			return Lhs.m_IsDirectory;
		return str_comp_filenames(Lhs.m_aFilename, Rhs.m_aFilename) < 0;
	}

	static CUi::EPopupMenuFunctionResult PopupMapPicker(void *pContext, CUIRect View, bool Active);

	void SetNeedSendInfo();
	void UpdateColors();

	IGraphics::CTextureHandle m_TextureBlob;

public:
	void RenderBackground();

	CMenus();
	int Sizeof() const override { return sizeof(*this); }

	void RenderLoadingDirect(const char *pCaption, const char *pContent, std::optional<float> Progress);
	void RenderLoading(const char *pCaption, const char *pContent, int IncreaseCounter);
	void FinishLoading();

	bool IsInit() const { return m_IsInit; }

	bool IsActive() const { return m_MenuActive; }
	int64_t IslandMenuClosed() const { return m_IslandMenuClosed; }
	bool MenuOpenedFromIsland() const { return m_MenuOpenedFromIsland; }
	bool IsGameTab() const { return m_GamePage == PAGE_GAME; }
	void SetActive(bool Active);
	void OpenScoreboardProfile(const char *pId, const char *pName = nullptr);
	void OpenScoreboardDDNetProfile(int ClientId);
	std::string TakeMessengerNotice() { return std::exchange(m_MessengerNotice, {}); }
	int FriendsNotificationCount() const;
	int MessengerUnreadCount() const;
	void RenderNotificationBadge(const CUIRect &Rect, int Count, float &Anim, float Scale = 1.0f, float Alpha = 1.0f);

	void OnInterfacesInit(CGameClient *pClient) override;
	void OnInit() override;

	void OnStateChange(int NewState, int OldState) override;
	void OnWindowResize() override;
	void OnRender() override;
	void RenderMenuCursor(vec2 Mouse, float Scale = 1.0f);
	bool OnInput(const IInput::CEvent &Event) override;
	bool OnCursorMove(float x, float y, IInput::ECursorType CursorType) override;
	void OnShutdown() override;

	enum
	{
		PAGE_NEWS = 1,
		PAGE_GAME,
		PAGE_PLAYERS,
		PAGE_SERVER_INFO,
		PAGE_CALLVOTE,
		PAGE_INTERNET,
		PAGE_LAN,
		PAGE_FAVORITES,
		PAGE_FAVORITE_COMMUNITY_1,
		PAGE_FAVORITE_COMMUNITY_2,
		PAGE_FAVORITE_COMMUNITY_3,
		PAGE_FAVORITE_COMMUNITY_4,
		PAGE_FAVORITE_COMMUNITY_5,
		PAGE_DEMOS,
		PAGE_SETTINGS,
		PAGE_NETWORK,
		PAGE_GHOST,
		PAGE_PROFILE,
		PAGE_REIV_FRIENDS,
		PAGE_REIV_WORKSHOP,
		PAGE_REIV_MESSENGER,

		PAGE_LENGTH,
	};

	enum
	{
		SETTINGS_LANGUAGE = 0,
		SETTINGS_GENERAL,
		SETTINGS_PLAYER,
		SETTINGS_TEE,
		SETTINGS_APPEARANCE,
		SETTINGS_CONTROLS,
		SETTINGS_GRAPHICS,
		SETTINGS_SOUND,
		SETTINGS_DDNET,
		SETTINGS_ASSETS,
		SETTINGS_CREDITS,
		SETTINGS_INTEGRATIONS,
		SETTINGS_WAR,
		SETTINGS_ISLAND,
		SETTINGS_REIV_SOUND,
		SETTINGS_QUICK_MESSAGES,
		SETTINGS_REIV_CHAT,
		SETTINGS_INTERFACE,
		SETTINGS_EFFECTS,
		SETTINGS_GAME,
		SETTINGS_CAMERA,
		SETTINGS_LENGTH,
		PROFILE_PET,
	};

	enum
	{
		BIG_TAB_NEWS = 0,
		BIG_TAB_INTERNET,
		BIG_TAB_LAN,
		BIG_TAB_FAVORITES,
		BIT_TAB_FAVORITE_COMMUNITY_1,
		BIT_TAB_FAVORITE_COMMUNITY_2,
		BIT_TAB_FAVORITE_COMMUNITY_3,
		BIT_TAB_FAVORITE_COMMUNITY_4,
		BIT_TAB_FAVORITE_COMMUNITY_5,
		BIG_TAB_DEMOS,

		BIG_TAB_LENGTH,
	};

	enum
	{
		SMALL_TAB_HOME = 0,
		SMALL_TAB_QUIT,
		SMALL_TAB_SETTINGS,
		SMALL_TAB_EDITOR,
		SMALL_TAB_DEMOBUTTON,
		SMALL_TAB_SERVER,
		SMALL_TAB_BROWSER_FILTER,
		SMALL_TAB_BROWSER_INFO,
		SMALL_TAB_BROWSER_FRIENDS,

		SMALL_TAB_LENGTH,
	};

	SUIAnimator m_aAnimatorsBigPage[BIG_TAB_LENGTH];
	SUIAnimator m_aAnimatorsSmallPage[SMALL_TAB_LENGTH];
	SUIAnimator m_aAnimatorsSettingsTab[SETTINGS_LENGTH];

	// DDRace
	int DoButton_CheckBox_Tristate(const void *pId, const char *pText, TRISTATE Checked, const CUIRect *pRect);
	std::vector<CDemoItem> m_vDemos;
	std::vector<CDemoItem *> m_vpFilteredDemos;
	void DemolistPopulate();
	void RefreshFilteredDemos();
	void DemoSeekTick(IDemoPlayer::ETickOffset TickOffset);
	bool m_Dummy;

	const char *GetCurrentDemoFolder() const { return m_aCurrentDemoFolder; }

	// Ghost
	struct CGhostItem
	{
		char m_aFilename[IO_MAX_PATH_LENGTH];
		char m_aPlayer[MAX_NAME_LENGTH];

		bool m_Failed;
		int m_Time;
		int m_NumTicks = 0;
		int m_Slot;
		bool m_Own;
		time_t m_Date;

		CGhostItem() :
			m_Slot(-1), m_Own(false) { m_aFilename[0] = 0; }

		bool Active() const { return m_Slot != -1; }
		bool HasFile() const { return m_aFilename[0]; }
	};

	enum
	{
		GHOST_SORT_NONE = -1,
		GHOST_SORT_NAME,
		GHOST_SORT_TIME,
		GHOST_SORT_DATE,
	};

	std::vector<CGhostItem> m_vGhosts;

	std::chrono::nanoseconds m_GhostPopulateStartTime{0};

	void GhostlistPopulate(bool LoadOwn = true);
	CGhostItem *GetOwnGhost();
	void MarkCloudGhostsChanged() { m_CloudGhostChanged = true; }
	void UpdateOwnGhost(CGhostItem Item);
	void DeleteGhostItem(int Index);
	void SortGhostlist();

	bool CanDisplayWarning() const;

	void PopupWarning(const char *pTopic, const char *pBody, const char *pButton, std::chrono::nanoseconds Duration);

	std::chrono::nanoseconds m_PopupWarningLastTime;
	std::chrono::nanoseconds m_PopupWarningDuration;

	int m_DemoPlayerState;

	enum
	{
		POPUP_NONE = 0,
		POPUP_MESSAGE, // generic message popup (one button)
		POPUP_CONFIRM, // generic confirmation popup (two buttons)
		POPUP_FIRST_LAUNCH,
		POPUP_REIV_NAME,
		POPUP_REIV_ACCOUNT,
		POPUP_REIV_GUEST,
		POPUP_JOIN_TUTORIAL,
		POPUP_POINTS,
		POPUP_DISCONNECTED,
		POPUP_LANGUAGE,
		POPUP_RENAME_DEMO,
		POPUP_RENDER_DEMO,
		POPUP_RENDER_DONE,
		POPUP_PASSWORD,
		POPUP_QUIT,
		POPUP_RESTART,
		POPUP_WARNING,
		POPUP_SAVE_SKIN,
	};

	enum
	{
		// demo player states
		DEMOPLAYER_NONE = 0,
		DEMOPLAYER_SLICE_SAVE,
	};

	void SetMenuPage(int NewPage);
	void OpenFriendsBrowser();
	void RefreshBrowserTab(bool Force);
	void ForceRefreshLanPage();
	void SetShowStart(bool ShowStart);
	void ShowQuitPopup();
	void JoinTutorial();
	void Connect(const char *pAddress);

private:
	CCommunityIcons m_CommunityIcons;
	CMenusIngameTouchControls m_MenusIngameTouchControls;
	friend CMenusIngameTouchControls;
	CMenusSettingsControls m_MenusSettingsControls;
	friend CMenusSettingsControls;
	CMenusStart m_MenusStart;

	static int GhostlistFetchCallback(const CFsFileInfo *pInfo, int IsDir, int StorageType, void *pUser);

	// found in menus_ingame.cpp
	void RenderInGameNetwork(CUIRect MainView);
	void RenderGhost(CUIRect MainView);
	bool m_CloudGhostChanged = false;
};
#endif
