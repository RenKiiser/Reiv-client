// Игровой чат: ввод, отправка, отображение и перевод сообщений.

/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */

#include "chat.h"

#include <base/color.h>
#include <base/hash.h>
#include <base/io.h>
#include <base/log.h>
#include <base/log_color.h>
#include <base/secure.h>
#include <base/time.h>

#include <engine/editor.h>
#include <engine/external/json-parser/json.h>
#include <engine/font_icons.h>
#include <engine/graphics.h>
#include <engine/http.h>
#include <engine/keys.h>
#include <engine/serverbrowser.h>
#include <engine/shared/config.h>
#include <engine/shared/csv.h>
#include <engine/shared/json.h>
#include <engine/shared/jsonwriter.h>
#include <engine/storage.h>
#include <engine/textrender.h>

#include <generated/protocol.h>
#include <generated/protocol7.h>

#include <game/client/animstate.h>
#include <game/client/components/censor.h>
#include <game/client/components/scoreboard.h>
#include <game/client/components/skins.h>
#include <game/client/components/sounds.h>
#include <game/client/gameclient.h>
#include <game/client/reiv_style.h>
#include <game/client/reiv_sync.h>
#include <game/client/reiv_system_chat.h>
#include <game/client/ui.h>
#include <game/client/ui_scrollregion.h>
#include <game/localization.h>

#include <sstream>
#include <string_view>
#include <unordered_map>

namespace
{
	void AppendChatText(ITextRender *pTextRender, STextContainerIndex *pIndex, CTextCursor &Cursor, const char *pText, bool Translated)
	{
		const auto Append = [&](const char *pPart) {
			if(pIndex)
				pTextRender->CreateOrAppendTextContainer(*pIndex, &Cursor, pPart);
			else
				pTextRender->TextEx(&Cursor, pPart);
		};
		if(Translated)
		{
			pTextRender->SetFontPreset(EFontPreset::ICON_FONT);
			Append("\uF1AB");
			pTextRender->SetFontPreset(EFontPreset::DEFAULT_FONT);
			Append(" ");
		}
		std::string Plain;
		for(const char *pNext = pText; *pNext;)
		{
			const char *pFirst = pNext;
			const int Code = str_utf8_decode(&pNext);
			if(Code == 0xfe0e || Code == 0xfe0f || Code == 0x200d || Code == 0x200b)
				continue;
			const char *pIcon = nullptr;
			switch(Code)
			{
			case 0x1f30d:
			case 0x1f30e:
			case 0x1f30f:
			case 0x1f310: pIcon = FontIcon::EARTH_AMERICAS; break;
			case 0x1f5a4:
			case 0x2665:
			case 0x2764: pIcon = FontIcon::HEART; break;
			default: break;
			}
			if(!pIcon)
			{
				Plain.append(pFirst, pNext);
				continue;
			}
			if(!Plain.empty())
			{
				Append(Plain.c_str());
				Plain.clear();
			}
			pTextRender->SetFontPreset(EFontPreset::ICON_FONT);
			Append(pIcon);
			pTextRender->SetFontPreset(EFontPreset::DEFAULT_FONT);
		}
		if(!Plain.empty())
			Append(Plain.c_str());
	}

	// Chat sequence numbers are assigned consecutively when appending to the deque.
	// Clearing history removes all entries; coalescing messages keeps their sequence.
	template<typename T>
	auto FindChatLineBySequence(T &Lines, uint64_t Sequence)
	{
		if(Lines.empty())
			return Lines.end();
		const uint64_t Offset = Sequence - Lines.front().m_Sequence;
		if(Offset >= Lines.size())
			return Lines.end();
		auto It = Lines.begin() + static_cast<typename T::difference_type>(Offset);
		return It->m_Sequence == Sequence ? It : Lines.end();
	}

	struct SGameChatPopup
	{
		uint64_t m_Sequence = 0;
		int m_ClientId = -1;
		int64_t m_Tick = 0;
		std::string m_Name, m_Text, m_Hash, m_Address;
	} g_GameChatPopup;
	SPopupMenuId s_GameChatPopupId, s_GameChatReactionPickerId;
	CLineInputBuffered<64> s_GameChatEmojiQuery;
	CButtonContainer s_GameChatReplyButton;
	CButtonContainer s_aGameChatReactionButtons[4];
}

char CChat::ms_aDisplayText[MAX_CHAT_LENGTH] = "";

CChat::CLine::CLine()
{
	m_Friend = false;
	m_TextContainerIndex.Reset();
	m_QuadContainerIndex = -1;
}

void CChat::CLine::Reset(CChat &This)
{
	for(auto *pRequest : {&m_pGameChatObserve, &m_pGameChatResolve, &m_pGameChatAction, &m_pGameChatReply})
	{
		if(*pRequest)
			(*pRequest)->Abort();
		pRequest->reset();
	}
	This.TextRender()->DeleteTextContainer(m_TextContainerIndex);
	This.Graphics()->DeleteQuadContainer(m_QuadContainerIndex);
	m_Initialized = false;
	m_Time = 0;
	m_aText[0] = '\0';
	m_aOriginalText[0] = '\0';
	m_aCachedTranslation[0] = '\0';
	m_Sequence = 0;
	m_CachedTranslationLanguage = -1;
	m_TranslationAttempted = false;
	m_TranslationPending = false;
	m_aName[0] = '\0';
	m_Friend = false;
	m_pManagedTeeRenderInfo = nullptr;
	m_GameTick = 0;
	m_aGameChatHash[0] = '\0';
	m_aGameChatObservationId[0] = '\0';
	m_GameChatObserveRetryAt = 0;
	m_GameChatEligible = m_GameChatObserved = m_GameChatResolved = false;
	m_GameChatLocalServer = false;
	m_GameChatQueuedReaction.clear();
	m_GameChatActionRetryAt = 0;
	m_GameChatActionEmoji.clear();
	m_GameChatOwnReaction.clear();
	m_GameChatPendingReplyTargetSequence = 0;
	m_GameChatReplyRetryAt = 0;
	m_GameChatLocalReply = false;
	m_GameChatResolvedAt = 0;
	m_vGameChatReactions.clear();
	m_GameChatReplyClientId = -1;
	m_GameChatReplyTick = 0;
	m_GameChatReplyName.clear();
	m_GameChatReplyHash.clear();
	m_GameChatReplyQuote.clear();
}

CChat::CChat()
{
	m_Mode = MODE_NONE;

	m_Input.SetCalculateOffsetCallback([this]() { return m_IsInputCensored; });
	m_Input.SetDisplayTextCallback([this](char *pStr, size_t NumChars) {
		m_IsInputCensored = false;
		if(
			g_Config.m_ClStreamerMode &&
			(str_startswith(pStr, "/login ") ||
				str_startswith(pStr, "/register ") ||
				str_startswith(pStr, "/code ") ||
				str_startswith(pStr, "/timeout ") ||
				str_startswith(pStr, "/save ") ||
				str_startswith(pStr, "/load ")))
		{
			bool Censor = false;
			const size_t NumLetters = std::min(NumChars, sizeof(ms_aDisplayText) - 1);
			for(size_t i = 0; i < NumLetters; ++i)
			{
				if(Censor)
					ms_aDisplayText[i] = '*';
				else
					ms_aDisplayText[i] = pStr[i];
				if(pStr[i] == ' ')
				{
					Censor = true;
					m_IsInputCensored = true;
				}
			}
			ms_aDisplayText[NumLetters] = '\0';
			return ms_aDisplayText;
		}
		return pStr;
	});
}

void CChat::RegisterCommand(const char *pName, const char *pParams, const char *pHelpText)
{
	// Don't allow duplicate commands.
	for(const auto &Command : m_vServerCommands)
		if(str_comp(Command.m_aName, pName) == 0)
			return;

	m_vServerCommands.emplace_back(pName, pParams, pHelpText);
	m_ServerCommandsNeedSorting = true;
}

void CChat::UnregisterCommand(const char *pName)
{
	m_vServerCommands.erase(std::remove_if(m_vServerCommands.begin(), m_vServerCommands.end(), [pName](const CCommand &Command) { return str_comp(Command.m_aName, pName) == 0; }), m_vServerCommands.end());
}

void CChat::RebuildChat()
{
	m_vPreparedLines.clear();
	for(auto &Line : m_aLines)
	{
		if(!Line.m_Initialized)
			continue;
		TextRender()->DeleteTextContainer(Line.m_TextContainerIndex);
		Graphics()->DeleteQuadContainer(Line.m_QuadContainerIndex);
		// recalculate sizes
		Line.m_aYOffset[0] = -1.0f;
		Line.m_aYOffset[1] = -1.0f;
	}
}

void CChat::ClearLines()
{
	for(auto &Line : m_aLines)
		Line.Reset(*this);
	m_aLines.clear();
	m_vPreparedLines.clear();
	m_ChatScroll = 0;
	m_PrevScoreBoardShowed = false;
	m_PrevShowChat = false;
}

void CChat::OnWindowResize()
{
	RebuildChat();
}

void CChat::Reset()
{
	for(auto &Bubble : m_aBubbles)
		Bubble = SBubble{};
	for(auto &Bubble : m_aOutgoingBubbles)
		Bubble = SBubble{};
	m_ExpandedSince = 0;
	ClearLines();

	m_Show = false;
	m_CompletionUsed = false;
	m_CompletionChosen = -1;
	m_aCompletionBuffer[0] = 0;
	m_PlaceholderOffset = 0;
	m_PlaceholderLength = 0;
	m_pHistoryEntry = nullptr;
	m_PendingChatCounter = 0;
	m_LastChatSend = 0;
	m_IsInputCensored = false;
	m_EditingNewLine = true;
	m_ServerSupportsCommandInfo = false;
	m_ServerCommandsNeedSorting = false;
	m_aCurrentInputText[0] = '\0';
	DisableMode();
	m_vServerCommands.clear();
	std::fill(std::begin(m_aLastSoundPlayed), std::end(m_aLastSoundPlayed), 0);
}

void CChat::OnRelease()
{
	m_Show = false;
}

void CChat::ClearTranslations()
{
	for(auto *pQueue : {&m_Translations, &m_OutgoingTranslations})
	{
		for(auto &Translation : *pQueue)
			if(Translation.m_pRequest)
				Translation.m_pRequest->Abort();
		pQueue->clear();
	}
}

void CChat::OnStateChange(int NewState, int OldState)
{
	ClearTranslations();
	if(OldState <= IClient::STATE_CONNECTING || NewState <= IClient::STATE_CONNECTING)
		Reset();
}

void CChat::ConSay(IConsole::IResult *pResult, void *pUserData)
{
	((CChat *)pUserData)->SendChat(0, pResult->GetString(0));
}

void CChat::ConSayTeam(IConsole::IResult *pResult, void *pUserData)
{
	((CChat *)pUserData)->SendChat(1, pResult->GetString(0));
}

void CChat::ConChat(IConsole::IResult *pResult, void *pUserData)
{
	const char *pMode = pResult->GetString(0);
	if(str_comp(pMode, "all") == 0)
		((CChat *)pUserData)->EnableMode(0);
	else if(str_comp(pMode, "team") == 0)
		((CChat *)pUserData)->EnableMode(1);
	else
		log_error("chat", "expected all or team as mode");

	if(pResult->GetString(1)[0] || g_Config.m_ClChatReset)
		((CChat *)pUserData)->m_Input.Set(pResult->GetString(1));
}

void CChat::ConShowChat(IConsole::IResult *pResult, void *pUserData)
{
	((CChat *)pUserData)->m_Show = pResult->GetInteger(0) != 0;
}

void CChat::ConEcho(IConsole::IResult *pResult, void *pUserData)
{
	((CChat *)pUserData)->Echo(pResult->GetString(0));
}

void CChat::ConEchoConfig(IConsole::IResult *pResult, void *pUserData)
{
	((CChat *)pUserData)->EchoConfig(pResult->GetString(0));
}

void CChat::ConClearChat(IConsole::IResult *pResult, void *pUserData)
{
	((CChat *)pUserData)->ClearLines();
}

void CChat::ConchainChatOld(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	((CChat *)pUserData)->RebuildChat();
}

void CChat::ConchainChatFontSize(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CChat *pChat = (CChat *)pUserData;
	pChat->EnsureCoherentWidth();
	pChat->RebuildChat();
}

void CChat::ConchainChatWidth(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CChat *pChat = (CChat *)pUserData;
	pChat->EnsureCoherentFontSize();
	pChat->RebuildChat();
}

void CChat::Echo(const char *pString)
{
	AddLine(CLIENT_MSG, 0, pString);
}

void CChat::EchoConfig(const char *pName)
{
	char aBuf[2048];
	const SConfigVariable *pVariable = GameClient()->ConfigManager()->FindVariable(pName);
	if(pVariable == nullptr)
	{
		str_format(aBuf, sizeof(aBuf), "Invalid config variable: %s", pName);
	}
	else
	{
		pVariable->SerializeHumanReadable(aBuf, sizeof(aBuf));
	}
	Echo(aBuf);
}

void CChat::OnConsoleInit()
{
	Console()->Register("say", "r[message]", CFGFLAG_CLIENT, ConSay, this, "Say in chat");
	Console()->Register("say_team", "r[message]", CFGFLAG_CLIENT, ConSayTeam, this, "Say in team chat");
	Console()->Register("chat", "s['team'|'all'] ?r[message]", CFGFLAG_CLIENT, ConChat, this, "Enable chat with all/team mode");
	Console()->Register("+show_chat", "", CFGFLAG_CLIENT, ConShowChat, this, "Show chat");
	Console()->Register("echo", "r[message]", CFGFLAG_CLIENT | CFGFLAG_STORE, ConEcho, this, "Echo the text in chat window");
	Console()->Register("echo_config", "r[config]", CFGFLAG_CLIENT | CFGFLAG_STORE, ConEchoConfig, this, "Echo the config value in chat window");
	Console()->Register("clear_chat", "", CFGFLAG_CLIENT | CFGFLAG_STORE, ConClearChat, this, "Clear chat messages");
}

void CChat::OnInit()
{
	Reset();
	Console()->Chain("cl_chat_old", ConchainChatOld, this);
	Console()->Chain("cl_chat_size", ConchainChatFontSize, this);
	Console()->Chain("cl_chat_width", ConchainChatWidth, this);
}

bool CChat::OnInput(const IInput::CEvent &Event)
{
	if(m_Mode == MODE_NONE)
		return false;
	if(Ui()->IsPopupOpen(&s_GameChatReactionPickerId))
	{
		if((Event.m_Flags & IInput::FLAG_PRESS) && Event.m_Key == KEY_ESCAPE)
		{
			Ui()->ClosePopupMenu(&s_GameChatReactionPickerId);
			return true;
		}
		if(s_GameChatEmojiQuery.ProcessInput(Event))
			return true;
	}
	if((Event.m_Flags & IInput::FLAG_PRESS) && !(Event.m_Flags & IInput::FLAG_REPEAT) && Event.m_Key > 0 && Event.m_Key < KEY_LAST)
	{
		const int Mask = CBinds::GetModifierMask(Input()) & ~CBinds::GetModifierMaskOfKey(Event.m_Key);
		const auto &Binds = GameClient()->m_Binds;
		const char *pBind = Binds.Get(Event.m_Key, Mask);
		if(!*pBind)
			pBind = Binds.Get(Event.m_Key, 0);
		if(str_comp(pBind, "toggle cl_reiv_chat_translate_outgoing 0 1") == 0)
		{
			g_Config.m_ClReivChatTranslateOutgoing ^= 1;
			return true;
		}
	}

	if(Event.m_Key == KEY_MOUSE_2 && (Event.m_Flags & IInput::FLAG_PRESS))
	{
		m_GameChatContextPressed = true;
		return true;
	}
	if(Event.m_Flags & IInput::FLAG_PRESS && (Event.m_Key == KEY_MOUSE_WHEEL_UP || Event.m_Key == KEY_MOUSE_WHEEL_DOWN))
	{
		const int MaxScroll = m_aLines.empty() ? 0 : static_cast<int>(m_aLines.size() - 1);
		m_ChatScroll = std::clamp(m_ChatScroll + (Event.m_Key == KEY_MOUSE_WHEEL_UP ? 3 : -3), 0, MaxScroll);
		for(size_t Index : m_vPreparedLines)
		{
			TextRender()->DeleteTextContainer(m_aLines[Index].m_TextContainerIndex);
			Graphics()->DeleteQuadContainer(m_aLines[Index].m_QuadContainerIndex);
		}
		m_vPreparedLines.clear();
		return true;
	}
	if(Event.m_Flags & IInput::FLAG_PRESS && Event.m_Key == KEY_ESCAPE)
	{
		m_GameChatReplySequence = 0;
		DisableMode();
		GameClient()->OnRelease();
		if(g_Config.m_ClChatReset)
		{
			m_Input.Clear();
			m_pHistoryEntry = nullptr;
			m_EditingNewLine = true;
		}
	}
	else if(Event.m_Flags & IInput::FLAG_PRESS && (Event.m_Key == KEY_RETURN || Event.m_Key == KEY_KP_ENTER))
	{
		if(m_ServerCommandsNeedSorting)
		{
			std::sort(m_vServerCommands.begin(), m_vServerCommands.end());
			m_ServerCommandsNeedSorting = false;
		}

		const std::string Input = m_Input.GetString();
		const std::string ReplyPrefix = m_GameChatReplyName.empty() ? std::string{} : m_GameChatReplyName + ": ";
		const bool EmptyReply = m_GameChatReplySequence && str_startswith(Input.c_str(), ReplyPrefix.c_str()) &&
					!*str_utf8_skip_whitespaces(Input.c_str() + ReplyPrefix.size());
		if(!EmptyReply)
			SendChatQueued(Input.c_str());
		m_GameChatReplySequence = 0;
		m_pHistoryEntry = nullptr;
		m_EditingNewLine = true;
		DisableMode();
		GameClient()->OnRelease();
		m_Input.Clear();
	}
	if(Event.m_Flags & IInput::FLAG_PRESS && Event.m_Key == KEY_TAB)
	{
		const bool ShiftPressed = Input()->ShiftIsPressed();

		// fill the completion buffer
		if(!m_CompletionUsed)
		{
			const char *pCursor = m_Input.GetString() + m_Input.GetCursorOffset();
			for(size_t Count = 0; Count < m_Input.GetCursorOffset() && *(pCursor - 1) != ' '; --pCursor, ++Count)
				;
			m_PlaceholderOffset = pCursor - m_Input.GetString();

			for(m_PlaceholderLength = 0; *pCursor && *pCursor != ' '; ++pCursor)
				++m_PlaceholderLength;

			str_truncate(m_aCompletionBuffer, sizeof(m_aCompletionBuffer), m_Input.GetString() + m_PlaceholderOffset, m_PlaceholderLength);
		}

		if(!m_CompletionUsed && m_aCompletionBuffer[0] != '/')
		{
			// Create the completion list of player names through which the player can iterate
			const char *PlayerName, *FoundInput;
			m_PlayerCompletionListLength = 0;
			for(auto &PlayerInfo : GameClient()->m_Snap.m_apInfoByName)
			{
				if(PlayerInfo)
				{
					PlayerName = GameClient()->m_aClients[PlayerInfo->m_ClientId].m_aName;
					FoundInput = str_utf8_find_nocase(PlayerName, m_aCompletionBuffer);
					if(FoundInput != nullptr)
					{
						m_aPlayerCompletionList[m_PlayerCompletionListLength].m_ClientId = PlayerInfo->m_ClientId;
						// The score for suggesting a player name is determined by the distance of the search input to the beginning of the player name
						m_aPlayerCompletionList[m_PlayerCompletionListLength].m_Score = (int)(FoundInput - PlayerName);
						m_PlayerCompletionListLength++;
					}
				}
			}
			std::stable_sort(m_aPlayerCompletionList, m_aPlayerCompletionList + m_PlayerCompletionListLength,
				[](const CRateablePlayer &Player1, const CRateablePlayer &Player2) -> bool {
					return Player1.m_Score < Player2.m_Score;
				});
		}

		if(m_aCompletionBuffer[0] == '/' && !m_vServerCommands.empty())
		{
			CCommand *pCompletionCommand = nullptr;

			const size_t NumCommands = m_vServerCommands.size();

			if(ShiftPressed && m_CompletionUsed)
				m_CompletionChosen--;
			else if(!ShiftPressed)
				m_CompletionChosen++;
			m_CompletionChosen = (m_CompletionChosen + 2 * NumCommands) % (2 * NumCommands);

			m_CompletionUsed = true;

			const char *pCommandStart = m_aCompletionBuffer + 1;
			for(size_t i = 0; i < 2 * NumCommands; ++i)
			{
				int SearchType;
				int Index;

				if(ShiftPressed)
				{
					SearchType = ((m_CompletionChosen - i + 2 * NumCommands) % (2 * NumCommands)) / NumCommands;
					Index = (m_CompletionChosen - i + NumCommands) % NumCommands;
				}
				else
				{
					SearchType = ((m_CompletionChosen + i) % (2 * NumCommands)) / NumCommands;
					Index = (m_CompletionChosen + i) % NumCommands;
				}

				auto &Command = m_vServerCommands[Index];

				if(str_startswith_nocase(Command.m_aName, pCommandStart))
				{
					pCompletionCommand = &Command;
					m_CompletionChosen = Index + SearchType * NumCommands;
					break;
				}
			}

			// insert the command
			if(pCompletionCommand)
			{
				char aBuf[MAX_CHAT_LENGTH];
				// add part before the name
				str_truncate(aBuf, sizeof(aBuf), m_Input.GetString(), m_PlaceholderOffset);

				// add the command
				str_append(aBuf, "/");
				str_append(aBuf, pCompletionCommand->m_aName);

				// add separator
				const char *pSeparator = pCompletionCommand->m_aParams[0] == '\0' ? "" : " ";
				str_append(aBuf, pSeparator);

				// add part after the name
				str_append(aBuf, m_Input.GetString() + m_PlaceholderOffset + m_PlaceholderLength);

				m_PlaceholderLength = str_length(pSeparator) + str_length(pCompletionCommand->m_aName) + 1;
				m_Input.Set(aBuf);
				m_Input.SetCursorOffset(m_PlaceholderOffset + m_PlaceholderLength);
			}
		}
		else
		{
			// find next possible name
			const char *pCompletionString = nullptr;
			if(m_PlayerCompletionListLength > 0)
			{
				// We do this in a loop, if a player left the game during the repeated pressing of Tab, they are skipped
				CGameClient::CClientData *pCompletionClientData;
				for(int i = 0; i < m_PlayerCompletionListLength; ++i)
				{
					if(ShiftPressed && m_CompletionUsed)
					{
						m_CompletionChosen--;
					}
					else if(!ShiftPressed)
					{
						m_CompletionChosen++;
					}
					if(m_CompletionChosen < 0)
					{
						m_CompletionChosen += m_PlayerCompletionListLength;
					}
					m_CompletionChosen %= m_PlayerCompletionListLength;
					m_CompletionUsed = true;

					pCompletionClientData = &GameClient()->m_aClients[m_aPlayerCompletionList[m_CompletionChosen].m_ClientId];
					if(!pCompletionClientData->m_Active)
					{
						continue;
					}

					pCompletionString = pCompletionClientData->m_aName;
					break;
				}
			}

			// insert the name
			if(pCompletionString)
			{
				char aBuf[MAX_CHAT_LENGTH];
				// add part before the name
				str_truncate(aBuf, sizeof(aBuf), m_Input.GetString(), m_PlaceholderOffset);

				// quote the name
				char aQuoted[128];
				if(m_Input.GetString()[0] == '/' && (str_find(pCompletionString, " ") || str_find(pCompletionString, "\"")))
				{
					// escape the name
					str_copy(aQuoted, "\"");
					char *pDst = aQuoted + str_length(aQuoted);
					str_escape(&pDst, pCompletionString, aQuoted + sizeof(aQuoted));
					str_append(aQuoted, "\"");

					pCompletionString = aQuoted;
				}

				// add the name
				str_append(aBuf, pCompletionString);

				// add separator
				const char *pSeparator = "";
				if(*(m_Input.GetString() + m_PlaceholderOffset + m_PlaceholderLength) != ' ')
					pSeparator = m_PlaceholderOffset == 0 ? ": " : " ";
				else if(m_PlaceholderOffset == 0)
					pSeparator = ":";
				if(*pSeparator)
					str_append(aBuf, pSeparator);

				// add part after the name
				str_append(aBuf, m_Input.GetString() + m_PlaceholderOffset + m_PlaceholderLength);

				m_PlaceholderLength = str_length(pSeparator) + str_length(pCompletionString);
				m_Input.Set(aBuf);
				m_Input.SetCursorOffset(m_PlaceholderOffset + m_PlaceholderLength);
			}
		}
	}
	else
	{
		// reset name completion process
		if(Event.m_Flags & IInput::FLAG_PRESS && Event.m_Key != KEY_TAB && Event.m_Key != KEY_LSHIFT && Event.m_Key != KEY_RSHIFT)
		{
			m_CompletionChosen = -1;
			m_CompletionUsed = false;
		}

		m_Input.ProcessInput(Event);
	}

	if(Event.m_Flags & IInput::FLAG_PRESS && Event.m_Key == KEY_UP)
	{
		if(m_EditingNewLine)
		{
			str_copy(m_aCurrentInputText, m_Input.GetString());
			m_EditingNewLine = false;
		}

		if(m_pHistoryEntry)
		{
			CHistoryEntry *pTest = m_History.Prev(m_pHistoryEntry);

			if(pTest)
				m_pHistoryEntry = pTest;
		}
		else
		{
			m_pHistoryEntry = m_History.Last();
		}

		if(m_pHistoryEntry)
			m_Input.Set(m_pHistoryEntry->m_aText);
	}
	else if(Event.m_Flags & IInput::FLAG_PRESS && Event.m_Key == KEY_DOWN)
	{
		if(m_pHistoryEntry)
			m_pHistoryEntry = m_History.Next(m_pHistoryEntry);

		if(m_pHistoryEntry)
		{
			m_Input.Set(m_pHistoryEntry->m_aText);
		}
		else if(!m_EditingNewLine)
		{
			m_Input.Set(m_aCurrentInputText);
			m_EditingNewLine = true;
		}
	}

	return true;
}

void CChat::OpenWhisper(const char *pName)
{
	EnableMode(0);
	char aMessage[MAX_CHAT_LENGTH];
	str_format(aMessage, sizeof(aMessage), "/w \"%s\" ", pName);
	m_Input.Set(aMessage);
	Ui()->SetActiveItem(&m_Input);
}

void CChat::EnableMode(int Team)
{
	if(Client()->State() == IClient::STATE_DEMOPLAYBACK)
		return;

	if(m_Mode == MODE_NONE)
	{
		if(Team)
			m_Mode = MODE_TEAM;
		else
			m_Mode = MODE_ALL;

		m_CompletionChosen = -1;
		m_CompletionUsed = false;
		m_Input.Activate(EInputPriority::CHAT);
	}
}

void CChat::DisableMode()
{
	if(m_Mode != MODE_NONE)
	{
		m_GameChatContextPressed = false;
		Ui()->ClosePopupMenu(&s_GameChatPopupId, true);
		m_Mode = MODE_NONE;
		m_Input.Deactivate();
	}
}

void CChat::OnMessage(int MsgType, void *pRawMsg)
{
	if(GameClient()->m_SuppressEvents)
		return;

	if(MsgType == NETMSGTYPE_SV_CHAT)
	{
		CNetMsg_Sv_Chat *pMsg = (CNetMsg_Sv_Chat *)pRawMsg;

		/*
		if(g_Config.m_ClCensorChat)
		{
			char aMessage[MAX_CHAT_LENGTH];
			str_copy(aMessage, pMsg->m_pMessage);
			GameClient()->m_Censor.CensorMessage(aMessage);
			AddLine(pMsg->m_ClientId, pMsg->m_Team, aMessage);
		}
		else
			AddLine(pMsg->m_ClientId, pMsg->m_Team, pMsg->m_pMessage);
		*/

		AddLine(pMsg->m_ClientId, pMsg->m_Team, pMsg->m_pMessage);

		if(Client()->State() != IClient::STATE_DEMOPLAYBACK &&
			pMsg->m_ClientId == SERVER_MSG)
		{
			StoreSave(pMsg->m_pMessage);
		}
	}
	else if(MsgType == NETMSGTYPE_SV_COMMANDINFO)
	{
		CNetMsg_Sv_CommandInfo *pMsg = (CNetMsg_Sv_CommandInfo *)pRawMsg;
		if(!m_ServerSupportsCommandInfo)
		{
			m_vServerCommands.clear();
			m_ServerSupportsCommandInfo = true;
		}
		RegisterCommand(pMsg->m_pName, pMsg->m_pArgsFormat, pMsg->m_pHelpText);
	}
	else if(MsgType == NETMSGTYPE_SV_COMMANDINFOREMOVE)
	{
		CNetMsg_Sv_CommandInfoRemove *pMsg = (CNetMsg_Sv_CommandInfoRemove *)pRawMsg;
		UnregisterCommand(pMsg->m_pName);
	}
}

void CChat::RequestGameChatObservation(CLine &Line)
{
	if(!Line.m_GameChatEligible || Line.m_GameChatLocalServer || Line.m_pGameChatObserve || Line.m_GameChatObserved || Client()->State() != IClient::STATE_ONLINE)
		return;
	char aAddress[NETADDR_MAXSTRSIZE];
	const NETADDR Address = Client()->ServerAddress();
	net_addr_str(&Address, aAddress, sizeof(aAddress), true);
	if(!Line.m_aGameChatObservationId[0])
	{
		sha256_str(sha256(Line.m_aOriginalText, str_length(Line.m_aOriginalText)), Line.m_aGameChatHash, sizeof(Line.m_aGameChatHash));
		unsigned char aNonce[16];
		secure_random_fill(aNonce, sizeof(aNonce));
		aNonce[6] = (aNonce[6] & 15) | 64;
		aNonce[8] = (aNonce[8] & 63) | 128;
		str_format(Line.m_aGameChatObservationId, sizeof(Line.m_aGameChatObservationId),
			"%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
			aNonce[0], aNonce[1], aNonce[2], aNonce[3], aNonce[4], aNonce[5], aNonce[6], aNonce[7],
			aNonce[8], aNonce[9], aNonce[10], aNonce[11], aNonce[12], aNonce[13], aNonce[14], aNonce[15]);
	}
	CJsonStringWriter Json;
	Json.BeginObject();
	Json.WriteAttribute("address");
	Json.WriteStrValue(aAddress);
	Json.WriteAttribute("client_id");
	Json.WriteIntValue(Line.m_ClientId);
	Json.WriteAttribute("author");
	Json.WriteStrValue(Line.m_aName);
	Json.WriteAttribute("text_hash");
	Json.WriteStrValue(Line.m_aGameChatHash);
	Json.WriteAttribute("tick");
	Json.WriteIntValue(Line.m_GameTick);
	Json.WriteAttribute("observation_id");
	Json.WriteStrValue(Line.m_aGameChatObservationId);
	Json.EndObject();
	const std::string Body = Json.GetOutputString();
	Line.m_pGameChatObserve = GameClient()->m_LocalProfile.Sync().GameChatRequest("/observe", &Body);
	if(Line.m_pGameChatObserve)
		Http()->Run(Line.m_pGameChatObserve);
	Line.m_GameChatObserveRetryAt = time_get() + 5 * time_freq();
}

void CChat::RequestGameChatAction(CLine &Line, const char *pEmoji)
{
	if(!Line.m_GameChatEligible)
		return;
	if(Line.m_GameChatLocalServer)
	{
		// Reiv only accepts public addresses. Keep this reaction on the client
		// and leave the LAN address and chat completely outside the API.
		if(!Line.m_vGameChatReactions.empty() && Line.m_vGameChatReactions.front().first == pEmoji)
			Line.m_vGameChatReactions.clear();
		else
			Line.m_vGameChatReactions = {{pEmoji, 1}};
		Line.m_aYOffset[0] = Line.m_aYOffset[1] = -1.0f;
		return;
	}
	if(!Line.m_GameChatObserved || Line.m_pGameChatAction || !Line.m_aGameChatHash[0])
	{
		Line.m_GameChatQueuedReaction = pEmoji;
		if(!Line.m_GameChatObserved && !Line.m_pGameChatObserve)
			RequestGameChatObservation(Line);
		return;
	}
	char aAddress[NETADDR_MAXSTRSIZE];
	const NETADDR Address = Client()->ServerAddress();
	net_addr_str(&Address, aAddress, sizeof(aAddress), true);
	CJsonStringWriter Json;
	Json.BeginObject();
	Json.WriteAttribute("target");
	Json.BeginObject();
	Json.WriteAttribute("address");
	Json.WriteStrValue(aAddress);
	Json.WriteAttribute("client_id");
	Json.WriteIntValue(Line.m_ClientId);
	Json.WriteAttribute("author");
	Json.WriteStrValue(Line.m_aName);
	Json.WriteAttribute("text_hash");
	Json.WriteStrValue(Line.m_aGameChatHash);
	Json.WriteAttribute("tick");
	Json.WriteIntValue(Line.m_GameTick);
	Json.EndObject();
	Json.WriteAttribute("emoji");
	Json.WriteStrValue(pEmoji);
	Json.EndObject();
	const std::string Body = Json.GetOutputString();
	Line.m_pGameChatAction = GameClient()->m_LocalProfile.Sync().GameChatRequest("/reaction", &Body);
	Line.m_GameChatActionEmoji = pEmoji;
	if(Line.m_pGameChatAction)
		Http()->Run(Line.m_pGameChatAction);
	else
	{
		Line.m_GameChatQueuedReaction = pEmoji;
		Line.m_GameChatActionRetryAt = time_get() + 5 * time_freq();
	}
}

void CChat::SendGameChatReplyAnnotation(CLine &Message)
{
	if(!Message.m_GameChatPendingReplyTargetSequence || !Message.m_GameChatObserved || Message.m_pGameChatReply || time_get() < Message.m_GameChatReplyRetryAt)
		return;
	const auto Target = FindChatLineBySequence(m_aLines, Message.m_GameChatPendingReplyTargetSequence);
	if(Target == m_aLines.end() || !Target->m_Initialized || !Target->m_GameChatEligible || !Target->m_GameChatObserved)
		return;
	CJsonStringWriter Json;
	Json.BeginObject();
	const auto WriteTarget = [&](const char *pKey, int ClientId, const char *pName, const char *pHash, int64_t Tick) {
		Json.WriteAttribute(pKey);
		Json.BeginObject();
		Json.WriteAttribute("address");
		char aAddress[NETADDR_MAXSTRSIZE];
		const NETADDR Address = Client()->ServerAddress();
		net_addr_str(&Address, aAddress, sizeof(aAddress), true);
		Json.WriteStrValue(aAddress);
		Json.WriteAttribute("client_id");
		Json.WriteIntValue(ClientId);
		Json.WriteAttribute("author");
		Json.WriteStrValue(pName);
		Json.WriteAttribute("text_hash");
		Json.WriteStrValue(pHash);
		Json.WriteAttribute("tick");
		Json.WriteIntValue(Tick);
		Json.EndObject();
	};
	WriteTarget("message", Message.m_ClientId, Message.m_aName, Message.m_aGameChatHash, Message.m_GameTick);
	WriteTarget("target", Target->m_ClientId, Target->m_aName, Target->m_aGameChatHash, Target->m_GameTick);
	Json.EndObject();
	const std::string Body = Json.GetOutputString();
	Message.m_pGameChatReply = GameClient()->m_LocalProfile.Sync().GameChatRequest("/reply", &Body);
	if(Message.m_pGameChatReply)
		Http()->Run(Message.m_pGameChatReply);
	else
		Message.m_GameChatReplyRetryAt = time_get() + 5 * time_freq();
}

void CChat::PollGameChatLinks()
{
	if(m_GameChatAwaitingEchoTargetSequence && time_get() >= m_GameChatPendingReplyUntil)
	{
		m_GameChatAwaitingEchoTargetSequence = 0;
		m_GameChatPendingLine.clear();
	}
	const size_t Start = m_aLines.size() > 128 ? m_aLines.size() - 128 : 0;
	const int64_t Now = time_get();
	bool RetriedObservation = false;
	for(size_t Index = m_aLines.size(); Index-- > Start;)
	{
		CLine &Line = m_aLines[Index];
		if(Line.m_GameChatLocalServer)
			continue;
		if(Line.m_pGameChatReply && (Line.m_pGameChatReply->State() == EHttpState::DONE || Line.m_pGameChatReply->State() == EHttpState::ERROR || Line.m_pGameChatReply->State() == EHttpState::ABORTED))
		{
			if(Line.m_pGameChatReply->State() == EHttpState::DONE && Line.m_pGameChatReply->StatusCode() >= 200 && Line.m_pGameChatReply->StatusCode() < 300)
				Line.m_GameChatPendingReplyTargetSequence = 0;
			else
				Line.m_GameChatReplyRetryAt = time_get() + 5 * time_freq();
			Line.m_pGameChatReply.reset();
		}
		if(Line.m_pGameChatObserve && (Line.m_pGameChatObserve->State() == EHttpState::DONE || Line.m_pGameChatObserve->State() == EHttpState::ERROR || Line.m_pGameChatObserve->State() == EHttpState::ABORTED))
		{
			Line.m_GameChatObserved = Line.m_pGameChatObserve->State() == EHttpState::DONE && Line.m_pGameChatObserve->StatusCode() >= 200 && Line.m_pGameChatObserve->StatusCode() < 300;
			Line.m_pGameChatObserve.reset();
		}
		if(!RetriedObservation && Line.m_GameChatEligible && !Line.m_GameChatObserved && !Line.m_pGameChatObserve &&
			Now >= Line.m_GameChatObserveRetryAt && Now - Line.m_Time < 60 * time_freq())
		{
			RequestGameChatObservation(Line);
			RetriedObservation = true;
		}
		if(Line.m_GameChatPendingReplyTargetSequence && Line.m_GameChatObserved)
			SendGameChatReplyAnnotation(Line);
		if(Line.m_pGameChatAction && (Line.m_pGameChatAction->State() == EHttpState::DONE || Line.m_pGameChatAction->State() == EHttpState::ERROR || Line.m_pGameChatAction->State() == EHttpState::ABORTED))
		{
			const bool Success = Line.m_pGameChatAction->State() == EHttpState::DONE &&
					     Line.m_pGameChatAction->StatusCode() >= 200 && Line.m_pGameChatAction->StatusCode() < 300;
			const int StatusCode = Line.m_pGameChatAction->StatusCode();
			const EHttpState State = Line.m_pGameChatAction->State();
			Line.m_pGameChatAction.reset();
			if(Success)
			{
				if(Line.m_GameChatOwnReaction != Line.m_GameChatActionEmoji)
				{
					auto &vReactions = Line.m_vGameChatReactions;
					const auto Previous = std::find_if(vReactions.begin(), vReactions.end(), [&](const auto &Reaction) {
						return Reaction.first == Line.m_GameChatOwnReaction;
					});
					if(Previous != vReactions.end() && --Previous->second == 0)
						vReactions.erase(Previous);
					const auto Selected = std::find_if(vReactions.begin(), vReactions.end(), [&](const auto &Reaction) {
						return Reaction.first == Line.m_GameChatActionEmoji;
					});
					if(Selected == vReactions.end())
						vReactions.emplace_back(Line.m_GameChatActionEmoji, 1);
					else
						++Selected->second;
					Line.m_GameChatOwnReaction = Line.m_GameChatActionEmoji;
					Line.m_aYOffset[0] = Line.m_aYOffset[1] = -1.0f;
				}
				Line.m_GameChatActionEmoji.clear();
				Line.m_GameChatResolved = false;
				if(Line.m_pGameChatResolve)
					Line.m_pGameChatResolve->Abort();
				Line.m_pGameChatResolve.reset();
				m_GameChatNextResolveRequest = std::min(m_GameChatNextResolveRequest, Now);
			}
			else
			{
				log_error("chat", "Reiv reaction request failed (HTTP %d)", StatusCode);
				if(State == EHttpState::ERROR || State == EHttpState::ABORTED || StatusCode == 429 || StatusCode >= 500)
				{
					if(Line.m_GameChatQueuedReaction.empty())
						Line.m_GameChatQueuedReaction = Line.m_GameChatActionEmoji;
					Line.m_GameChatActionRetryAt = Now + 5 * time_freq();
				}
				Line.m_GameChatActionEmoji.clear();
			}
		}
		if(Line.m_GameChatObserved && !Line.m_pGameChatAction && !Line.m_GameChatQueuedReaction.empty() && Now >= Line.m_GameChatActionRetryAt)
		{
			const std::string Emoji = std::move(Line.m_GameChatQueuedReaction);
			Line.m_GameChatQueuedReaction.clear();
			RequestGameChatAction(Line, Emoji.c_str());
		}
		if(Line.m_pGameChatResolve && (Line.m_pGameChatResolve->State() == EHttpState::DONE || Line.m_pGameChatResolve->State() == EHttpState::ERROR || Line.m_pGameChatResolve->State() == EHttpState::ABORTED))
		{
			Line.m_GameChatResolved = true;
			Line.m_GameChatResolvedAt = time_get();
			if(Line.m_pGameChatResolve->State() == EHttpState::DONE)
			{
				std::unique_ptr<json_value, decltype(&json_value_free)> Result(Line.m_pGameChatResolve->ResultJson(), json_value_free);
				const std::string OldQuote = Line.m_GameChatReplyQuote;
				const auto vOldReactions = Line.m_vGameChatReactions;
				Line.m_GameChatReplyClientId = -1;
				Line.m_GameChatReplyTick = 0;
				Line.m_GameChatReplyName.clear();
				Line.m_GameChatReplyHash.clear();
				if(!Line.m_GameChatLocalReply)
					Line.m_GameChatReplyQuote.clear();
				std::vector<std::pair<std::string, int>> vResolvedReactions;
				if(Result && (*Result)["reply"].type == json_object)
				{
					Line.m_GameChatReplyClientId = (*Result)["reply"]["client_id"].type == json_integer ? (*Result)["reply"]["client_id"].u.integer : -1;
					Line.m_GameChatReplyTick = (*Result)["reply"]["tick"].type == json_integer ? (*Result)["reply"]["tick"].u.integer : 0;
					Line.m_GameChatReplyName = (*Result)["reply"]["author"].type == json_string ? static_cast<const char *>((*Result)["reply"]["author"]) : "";
					Line.m_GameChatReplyHash = (*Result)["reply"]["text_hash"].type == json_string ? static_cast<const char *>((*Result)["reply"]["text_hash"]) : "";
					int Matches = 0;
					const CLine *pTarget = nullptr;
					for(const auto &Candidate : m_aLines)
					{
						if(!Candidate.m_Initialized || !Candidate.m_GameChatEligible || Candidate.m_ClientId != Line.m_GameChatReplyClientId ||
							str_comp(Candidate.m_aName, Line.m_GameChatReplyName.c_str()) != 0 ||
							str_comp(Candidate.m_aGameChatHash, Line.m_GameChatReplyHash.c_str()) != 0 ||
							(static_cast<int64_t>(Candidate.m_GameTick) - Line.m_GameChatReplyTick < -5 ||
								static_cast<int64_t>(Candidate.m_GameTick) - Line.m_GameChatReplyTick > 5))
							continue;
						++Matches;
						pTarget = &Candidate;
					}
					if(Matches == 0 && !Line.m_GameChatReplyHash.empty())
						for(const auto &Candidate : m_aLines)
							if(Candidate.m_Initialized && Candidate.m_ClientId == Line.m_GameChatReplyClientId &&
								str_comp(Candidate.m_aName, Line.m_GameChatReplyName.c_str()) == 0 &&
								str_comp(Candidate.m_aGameChatHash, Line.m_GameChatReplyHash.c_str()) == 0)
							{
								++Matches;
								pTarget = &Candidate;
							}
					if(Matches == 1 && pTarget)
					{
						const std::string Quote = std::string(pTarget->m_aName) + ": " + pTarget->m_aOriginalText;
						char aQuote[160];
						str_utf8_truncate(aQuote, sizeof(aQuote), Quote.c_str(), 112);
						Line.m_GameChatReplyQuote = aQuote;
					}
				}
				if(Result)
				{
					const auto &Reactions = (*Result)["reactions"];
					if(Reactions.type == json_array)
					{
						for(unsigned Index = 0; Index < Reactions.u.array.length; ++Index)
						{
							const auto &Reaction = Reactions[Index];
							if(Reaction["emoji"].type == json_string && Reaction["count"].type == json_integer)
								vResolvedReactions.emplace_back(static_cast<const char *>(Reaction["emoji"]), Reaction["count"].u.integer);
						}
					}
				}
				if(OldQuote != Line.m_GameChatReplyQuote || vOldReactions != vResolvedReactions)
					Line.m_aYOffset[0] = Line.m_aYOffset[1] = -1.0f;
				Line.m_vGameChatReactions = std::move(vResolvedReactions);
			}
			Line.m_pGameChatResolve.reset();
		}
		const bool Fresh = Now - Line.m_Time <= (m_PrevShowChat ? 90 : 16) * time_freq();
		const bool NeedsResolve = !Line.m_GameChatResolved || (Fresh && Now - Line.m_GameChatResolvedAt >= 8 * time_freq());
		if(Line.m_GameChatEligible && Line.m_GameChatObserved && NeedsResolve && !Line.m_pGameChatResolve && Now >= m_GameChatNextResolveRequest)
		{
			char aAddress[NETADDR_MAXSTRSIZE];
			const NETADDR Address = Client()->ServerAddress();
			net_addr_str(&Address, aAddress, sizeof(aAddress), true);
			CJsonStringWriter Json;
			Json.BeginObject();
			Json.WriteAttribute("address");
			Json.WriteStrValue(aAddress);
			Json.WriteAttribute("client_id");
			Json.WriteIntValue(Line.m_ClientId);
			Json.WriteAttribute("author");
			Json.WriteStrValue(Line.m_aName);
			Json.WriteAttribute("text_hash");
			Json.WriteStrValue(Line.m_aGameChatHash);
			Json.WriteAttribute("tick");
			Json.WriteIntValue(Line.m_GameTick);
			Json.EndObject();
			const std::string Body = Json.GetOutputString();
			Line.m_pGameChatResolve = GameClient()->m_LocalProfile.Sync().GameChatRequest("/resolve", &Body);
			if(Line.m_pGameChatResolve)
			{
				Http()->Run(Line.m_pGameChatResolve);
				m_GameChatNextResolveRequest = Now + time_freq() / 2;
			}
			else
			{
				Line.m_GameChatResolved = true;
				Line.m_GameChatResolvedAt = Now;
			}
			break;
		}
	}
}

CUi::EPopupMenuFunctionResult CChat::PopupGameChatContext(void *pContext, CUIRect View, bool Active)
{
	CChat *pChat = static_cast<CChat *>(pContext);
	const auto Line = FindChatLineBySequence(pChat->m_aLines, g_GameChatPopup.m_Sequence);
	if(Line == pChat->m_aLines.end() || !Line->m_Initialized || !Line->m_GameChatEligible)
		return CUi::POPUP_CLOSE_CURRENT;
	CUIRect Row;
	View.HSplitTop(22.0f, &Row, &View);
	SLabelProperties Title;
	Title.SetColor(ReivStyle::MINT);
	Title.m_MaxWidth = Row.w;
	pChat->Ui()->DoLabel(&Row, Line->m_aName, 10.0f, TEXTALIGN_ML, Title);
	View.HSplitTop(3.0f, nullptr, &View);
	View.HSplitTop(23.0f, &Row, &View);
	ReivStyle::DrawProfileButton(Row, false, pChat->Ui()->MouseInside(&Row), 4.0f);
	SLabelProperties Props;
	Props.SetColor(ReivStyle::TEXT);
	pChat->Ui()->DoLabel(&Row, Localize("Reply"), 10.0f, TEXTALIGN_MC, Props);
	if(pChat->Ui()->DoButtonLogic(&s_GameChatReplyButton, 0, &Row, BUTTONFLAG_LEFT))
	{
		pChat->m_GameChatReplySequence = Line->m_Sequence;
		pChat->m_GameChatReplyName = Line->m_aName;
		pChat->m_GameChatReplyHash = Line->m_aGameChatHash;
		pChat->m_GameChatReplyClientId = Line->m_ClientId;
		pChat->m_GameChatReplyTick = Line->m_GameTick;
		NETADDR Address = pChat->Client()->ServerAddress();
		char aAddress[NETADDR_MAXSTRSIZE];
		net_addr_str(&Address, aAddress, sizeof(aAddress), true);
		pChat->m_GameChatReplyAddress = aAddress;
		const std::string Prefix = pChat->m_GameChatReplyName + ": ";
		pChat->m_Input.Clear();
		pChat->m_Input.Set(Prefix.c_str());
		pChat->EnableMode(0);
		pChat->Ui()->SetActiveItem(&pChat->m_Input);
		return CUi::POPUP_CLOSE_CURRENT;
	}
	View.HSplitTop(4.0f, nullptr, &View);
	static constexpr const char *apReactions[] = {"👍", "❤️", "😂", "🔥"};
	View.HSplitTop(25.0f, &Row, &View);
	for(int Index = 0; Index < 4; ++Index)
	{
		CUIRect Cell;
		Row.VSplitLeft(Row.w / (5 - Index), &Cell, &Row);
		Cell.Margin(1.5f, &Cell);
		ReivStyle::DrawProfileButton(Cell, false, pChat->Ui()->MouseInside(&Cell), 4.0f);
		CUIRect EmojiRect;
		Cell.Margin(3.0f, &EmojiRect);
		pChat->GameClient()->m_Menus.DrawEmojiIcon(EmojiRect, apReactions[Index]);
		if(pChat->Ui()->DoButtonLogic(&s_aGameChatReactionButtons[Index], 0, &Cell, BUTTONFLAG_LEFT))
		{
			pChat->RequestGameChatAction(*Line, apReactions[Index]);
			return CUi::POPUP_CLOSE_CURRENT;
		}
	}
	static CButtonContainer s_More;
	if(pChat->Ui()->DoButtonLogic(&s_More, 0, &Row, BUTTONFLAG_LEFT))
	{
		s_GameChatEmojiQuery.Clear();
		SPopupMenuProperties Props;
		Props.m_Shadow = true;
		Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.93f);
		Props.m_BorderColor = ReivStyle::VIOLET.WithAlpha(0.30f);
		pChat->Ui()->DoPopupMenu(&s_GameChatReactionPickerId, View.x, View.y, 245.0f, 218.0f, pChat, [](void *pContext, CUIRect Box, bool) {
				auto *pSelf = static_cast<CChat *>(pContext);
				const auto It = FindChatLineBySequence(pSelf->m_aLines, g_GameChatPopup.m_Sequence);
				if(It == pSelf->m_aLines.end() || !It->m_Initialized || !It->m_GameChatEligible)
					return CUi::POPUP_CLOSE_CURRENT;
				CUIRect Search;
				Box.HSplitTop(23.0f, &Search, &Box);
				s_GameChatEmojiQuery.SetEmptyText(Localize("Search emoji"));
				pSelf->Ui()->DoEditBox(&s_GameChatEmojiQuery, &Search, 11.0f);
				static std::string s_Previous;
				static bool s_Initialized = false;
				static std::vector<const char *> s_vResults;
				static CScrollRegion s_Scroll;
				static char s_aIds[4096];
				if(!s_Initialized || s_Previous != s_GameChatEmojiQuery.GetString())
				{
					s_Initialized = true;
					s_Previous = s_GameChatEmojiQuery.GetString();
					s_vResults = pSelf->GameClient()->m_Menus.FindReivEmoji(s_Previous.c_str());
					s_Scroll.Reset();
				}
				CScrollRegionParams Params;
				Params.m_ForceShowScrollbar = true;
				Params.m_ScrollUnit = 25.0f;
				s_Scroll.Begin(&Box, &Params);
				constexpr size_t Columns = 8;
				const float Side = Box.w / Columns;
				CUIRect Line;
				for(size_t i = 0; i < std::min(s_vResults.size(), std::size(s_aIds)); ++i)
				{
					if(i % Columns == 0)
						Box.HSplitTop(Side, &Line, &Box);
					CUIRect Cell;
					Line.VSplitLeft(Side, &Cell, &Line);
					Cell.Margin(2.0f, &Cell);
					if(!s_Scroll.AddRect(Cell))
						continue;
					ReivStyle::DrawProfileButton(Cell, false, pSelf->Ui()->MouseHovered(&Cell), 4.0f);
					CUIRect Icon;
					Cell.Margin(4.0f, &Icon);
					pSelf->GameClient()->m_Menus.DrawEmojiIcon(Icon, s_vResults[i]);
					if(pSelf->Ui()->DoButtonLogic(&s_aIds[i], 0, &Cell, BUTTONFLAG_LEFT))
					{
						pSelf->RequestGameChatAction(*It, s_vResults[i]);
						s_Scroll.End();
						return CUi::POPUP_CLOSE_CURRENT_AND_DESCENDANTS;
					}
				}
				s_Scroll.End();
				return CUi::POPUP_KEEP_OPEN; }, Props);
	}
	Row.Margin(1.5f, &Row);
	ReivStyle::DrawProfileButton(Row, false, pChat->Ui()->MouseHovered(&Row), 4.0f);
	pChat->Ui()->DoLabel(&Row, "...", 11.0f, TEXTALIGN_MC);
	return CUi::POPUP_KEEP_OPEN;
}

static bool ChatMentionAt(const char *pLine, const char *pHit, size_t Length)
{
	return Length > 0 && (pLine == pHit || pHit[-1] == ' ') &&
	       (pHit[Length] == 0 || std::string_view(" .!,?:").find(pHit[Length]) != std::string_view::npos);
}

bool CChat::LineShouldHighlight(const char *pLine, const char *pName)
{
	const char *pHit = str_utf8_find_nocase(pLine, pName);

	while(pHit)
	{
		int Length = str_length(pName);

		if(ChatMentionAt(pLine, pHit, Length))
			return true;

		pHit = str_utf8_find_nocase(pHit + 1, pName);
	}

	return false;
}

static constexpr const char *SAVES_HEADER[] = {
	"Time",
	"Player",
	"Map",
	"Code",
};

// TODO: remove this in a few releases (in 2027 or later)
//       it got deprecated by CGameClient::StoreSave
void CChat::StoreSave(const char *pText)
{
	const char *pStart = str_find(pText, "Team successfully saved by ");
	const char *pMid = str_find(pText, ". Use '/load ");
	const char *pOn = str_find(pText, "' on ");
	const char *pEnd = str_find(pText, pOn ? " to continue" : "' to continue");

	if(!pStart || !pMid || !pEnd || pMid < pStart || pEnd < pMid || (pOn && (pOn < pMid || pEnd < pOn)))
		return;

	char aName[16];
	str_truncate(aName, sizeof(aName), pStart + 27, pMid - pStart - 27);

	char aSaveCode[64];

	str_truncate(aSaveCode, sizeof(aSaveCode), pMid + 13, (pOn ? pOn : pEnd) - pMid - 13);

	char aTimestamp[20];
	str_timestamp_format(aTimestamp, sizeof(aTimestamp), TimestampFormat::SPACE);

	const bool SavesFileExists = Storage()->FileExists(SAVES_FILE, IStorage::TYPE_SAVE);
	IOHANDLE File = Storage()->OpenFile(SAVES_FILE, IOFLAG_APPEND, IStorage::TYPE_SAVE);
	if(!File)
		return;

	const char *apColumns[4] = {
		aTimestamp,
		aName,
		GameClient()->Map()->BaseName(),
		aSaveCode,
	};

	if(!SavesFileExists)
	{
		CsvWrite(File, 4, SAVES_HEADER);
	}
	CsvWrite(File, 4, apColumns);
	io_close(File);
}

void CChat::AddLine(int ClientId, int Team, const char *pLine, bool TranslationHandled, bool Translated)
{
	AddLineWithTranslation(ClientId, Team, pLine, TranslationHandled, Translated, nullptr, nullptr, -1);
}

void CChat::AddLineWithTranslation(int ClientId, int Team, const char *pLine, bool TranslationHandled, bool Translated,
	const char *pOriginalLine, const char *pCachedTranslation, int CachedTranslationLanguage)
{
	if(*pLine == 0 ||
		(ClientId == SERVER_MSG && !g_Config.m_ClShowChatSystem) ||
		(ClientId >= 0 && (GameClient()->m_aClients[ClientId].m_aName[0] == '\0' || // unknown client
					  GameClient()->m_aClients[ClientId].m_ChatIgnore ||
					  (GameClient()->m_Snap.m_LocalClientId != ClientId && g_Config.m_ClShowChatFriends && !GameClient()->m_aClients[ClientId].m_Friend) ||
					  (GameClient()->m_Snap.m_LocalClientId != ClientId && g_Config.m_ClShowChatTeamMembersOnly && GameClient()->IsOtherTeam(ClientId) && GameClient()->m_Teams.Team(GameClient()->m_Snap.m_LocalClientId) != TEAM_FLOCK) ||
					  (GameClient()->m_Snap.m_LocalClientId != ClientId && GameClient()->m_aClients[ClientId].m_Foe))))
		return;

	// trim right and set maximum length to 256 utf8-characters
	int Length = 0;
	const char *pStr = pLine;
	const char *pEnd = nullptr;
	while(*pStr)
	{
		const char *pStrOld = pStr;
		int Code = str_utf8_decode(&pStr);

		// check if unicode is not empty
		if(!str_utf8_isspace(Code))
		{
			pEnd = nullptr;
		}
		else if(pEnd == nullptr)
		{
			pEnd = pStrOld;
		}

		if(++Length >= MAX_CHAT_LENGTH)
		{
			*(const_cast<char *>(pStr)) = '\0';
			break;
		}
	}
	if(pEnd != nullptr)
		*(const_cast<char *>(pEnd)) = '\0';

	if(*pLine == 0)
		return;

	std::string LocalizedSystemLine;
	if(ClientId == SERVER_MSG && str_endswith(g_Config.m_ClLanguagefile, "russian.txt"))
	{
		LocalizedSystemLine = ReivSystemChat::Russian(pLine);
		if(!LocalizedSystemLine.empty())
			pLine = LocalizedSystemLine.c_str();
	}
	const bool PlayerMessage = ClientId >= 0 && ClientId != GameClient()->m_Snap.m_LocalClientId &&
				   (Team == 0 || Team == 1 || Team == 3) && g_Config.m_ClReivChatTranslate;
	const bool MayTranslate = !TranslationHandled && PlayerMessage &&
				  Client()->State() == IClient::STATE_ONLINE && pLine[0] != '/';

	if(g_Config.m_ClChatBubbles && ClientId >= 0 && ClientId < MAX_CLIENTS &&
		(Team == 0 || Team == 1 || Team == 3) && pLine[0] != '/' && Client()->State() == IClient::STATE_ONLINE)
	{
		auto &Bubble = m_aBubbles[ClientId];
		m_aOutgoingBubbles[ClientId] = Bubble;
		Bubble.m_LineCount = 0;
		Bubble.m_LayoutLanguage = -1;
		Bubble.m_Sequence = m_NextLineSequence;
		str_utf8_truncate(Bubble.m_aText, sizeof(Bubble.m_aText), pOriginalLine ? pOriginalLine : pLine, MAX_CHAT_LENGTH);
		for(char &Character : Bubble.m_aText)
			if(Character == '\n' || Character == '\r' || Character == '\t')
				Character = ' ';
		Bubble.m_Start = time_get();
	}

	bool Highlighted = false;

	auto &&FChatMsgCheckAndPrint = [](const CLine &Line) {
		ColorRGBA ChatLogColor = ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f);
		if(Line.m_Highlighted)
		{
			ChatLogColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageHighlightColor));
		}
		else
		{
			if(Line.m_Friend && g_Config.m_ClMessageFriend)
				ChatLogColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageFriendColor));
			else if(Line.m_Team)
				ChatLogColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageTeamColor));
			else if(Line.m_ClientId == SERVER_MSG)
				ChatLogColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageSystemColor));
			else if(Line.m_ClientId == CLIENT_MSG)
				ChatLogColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageClientColor));
			else // regular message
				ChatLogColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageColor));
		}

		const char *pFrom;
		if(Line.m_Whisper)
			pFrom = "chat/whisper";
		else if(Line.m_Team)
			pFrom = "chat/team";
		else if(Line.m_ClientId == SERVER_MSG)
			pFrom = "chat/server";
		else if(Line.m_ClientId == CLIENT_MSG)
			pFrom = "chat/client";
		else
			pFrom = "chat/all";

		log_info_color(color_cast<LOG_COLOR>(ChatLogColor), pFrom, "%s%s%s", Line.m_aName, Line.m_ClientId >= 0 ? ": " : "", Line.m_aText);
	};

	// Custom color for new line
	std::optional<ColorRGBA> CustomColor = std::nullopt;
	if(ClientId == CLIENT_MSG)
		CustomColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageClientColor));

	CLine *pPreviousLine = m_aLines.empty() ? nullptr : &m_aLines.back();

	// Team Number:
	// 0 = global; 1 = team; 2 = sending whisper; 3 = receiving whisper

	// If it's a client message, m_aText will have ": " prepended so we have to work around it.
	if(!m_GameChatAwaitingEchoTargetSequence && pPreviousLine && pPreviousLine->m_Initialized &&
		pPreviousLine->m_TeamNumber == Team &&
		pPreviousLine->m_ClientId == ClientId &&
		pPreviousLine->m_Translated == Translated &&
		str_comp(pPreviousLine->m_aText, pLine) == 0 &&
		pPreviousLine->m_CustomColor == CustomColor)
	{
		if(ClientId >= 0 && ClientId < MAX_CLIENTS && m_aBubbles[ClientId].m_Sequence == m_NextLineSequence)
			m_aBubbles[ClientId].m_Sequence = pPreviousLine->m_Sequence;
		TextRender()->DeleteTextContainer(pPreviousLine->m_TextContainerIndex);
		Graphics()->DeleteQuadContainer(pPreviousLine->m_QuadContainerIndex);
		pPreviousLine->m_Time = time();
		if(pPreviousLine->m_GameChatEligible)
		{
			if(pPreviousLine->m_pGameChatObserve)
				pPreviousLine->m_pGameChatObserve->Abort();
			pPreviousLine->m_pGameChatObserve.reset();
			if(pPreviousLine->m_pGameChatResolve)
				pPreviousLine->m_pGameChatResolve->Abort();
			pPreviousLine->m_pGameChatResolve.reset();
			pPreviousLine->m_GameTick = Client()->GameTick(g_Config.m_ClDummy);
			pPreviousLine->m_GameChatObserved = pPreviousLine->m_GameChatResolved = false;
			pPreviousLine->m_aGameChatObservationId[0] = '\0';
			RequestGameChatObservation(*pPreviousLine);
		}
		pPreviousLine->m_aYOffset[0] = -1.0f;
		pPreviousLine->m_aYOffset[1] = -1.0f;

		FChatMsgCheckAndPrint(*pPreviousLine);
		return;
	}

	if(m_ChatScroll > 0)
		++m_ChatScroll;
	for(size_t Index : m_vPreparedLines)
	{
		TextRender()->DeleteTextContainer(m_aLines[Index].m_TextContainerIndex);
		Graphics()->DeleteQuadContainer(m_aLines[Index].m_QuadContainerIndex);
	}
	m_vPreparedLines.clear();
	m_aLines.emplace_back();
	CLine &CurrentLine = m_aLines.back();
	CurrentLine.m_Initialized = true;
	CurrentLine.m_Time = time();
	CurrentLine.m_aYOffset[0] = -1.0f;
	CurrentLine.m_aYOffset[1] = -1.0f;
	CurrentLine.m_ClientId = ClientId;
	CurrentLine.m_TeamNumber = Team;
	CurrentLine.m_Team = Team == 1;
	CurrentLine.m_Whisper = Team >= 2;
	CurrentLine.m_NameColor = -2;
	CurrentLine.m_CustomColor = CustomColor;

	// check for highlighted name
	if(Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		if(ClientId >= 0 && ClientId != GameClient()->m_aLocalIds[0] && ClientId != GameClient()->m_aLocalIds[1])
		{
			for(int LocalId : GameClient()->m_aLocalIds)
			{
				Highlighted |= LocalId >= 0 && LineShouldHighlight(pLine, GameClient()->m_aClients[LocalId].m_aName);
			}
		}
	}
	else
	{
		// on demo playback use local id from snap directly,
		// since m_aLocalIds isn't valid there
		Highlighted |= GameClient()->m_Snap.m_LocalClientId >= 0 && LineShouldHighlight(pLine, GameClient()->m_aClients[GameClient()->m_Snap.m_LocalClientId].m_aName);
	}
	CurrentLine.m_Highlighted = Highlighted;

	CurrentLine.m_Translated = Translated;
	CurrentLine.m_Sequence = m_NextLineSequence++;
	str_utf8_truncate(CurrentLine.m_aText, sizeof(CurrentLine.m_aText), pLine, MAX_CHAT_LENGTH);
	str_utf8_truncate(CurrentLine.m_aOriginalText, sizeof(CurrentLine.m_aOriginalText), pOriginalLine ? pOriginalLine : pLine, MAX_CHAT_LENGTH);
	if(MayTranslate)
		CurrentLine.m_TranslationPending = RequestTranslation(m_Translations, pLine, ClientId, Team, g_Config.m_ClReivChatLanguage, CurrentLine.m_Sequence);
	if(TranslationHandled)
	{
		CurrentLine.m_TranslationAttempted = true;
		CurrentLine.m_CachedTranslationLanguage = CachedTranslationLanguage;
		if(pCachedTranslation)
			str_utf8_truncate(CurrentLine.m_aCachedTranslation, sizeof(CurrentLine.m_aCachedTranslation), pCachedTranslation, MAX_CHAT_LENGTH);
	}

	if(CurrentLine.m_ClientId == SERVER_MSG)
	{
		str_copy(CurrentLine.m_aName, "*** ");
	}
	else if(CurrentLine.m_ClientId == CLIENT_MSG)
	{
		str_copy(CurrentLine.m_aName, "— ");
	}
	else
	{
		const auto &LineAuthor = GameClient()->m_aClients[CurrentLine.m_ClientId];

		if(LineAuthor.m_Active)
		{
			if(LineAuthor.m_Team == TEAM_SPECTATORS)
				CurrentLine.m_NameColor = TEAM_SPECTATORS;

			if(GameClient()->IsTeamPlay())
			{
				if(LineAuthor.m_Team == TEAM_RED)
					CurrentLine.m_NameColor = TEAM_RED;
				else if(LineAuthor.m_Team == TEAM_BLUE)
					CurrentLine.m_NameColor = TEAM_BLUE;
			}
		}

		if(Team == TEAM_WHISPER_SEND)
		{
			str_copy(CurrentLine.m_aName, "→");
			if(LineAuthor.m_Active)
			{
				str_append(CurrentLine.m_aName, " ");
				str_append(CurrentLine.m_aName, LineAuthor.m_aName);
			}
			CurrentLine.m_NameColor = TEAM_BLUE;
			CurrentLine.m_Highlighted = false;
			Highlighted = false;
		}
		else if(Team == TEAM_WHISPER_RECV)
		{
			str_copy(CurrentLine.m_aName, "←");
			if(LineAuthor.m_Active)
			{
				str_append(CurrentLine.m_aName, " ");
				str_append(CurrentLine.m_aName, LineAuthor.m_aName);
			}
			CurrentLine.m_NameColor = TEAM_RED;
			CurrentLine.m_Highlighted = true;
			Highlighted = true;
		}
		else
		{
			str_copy(CurrentLine.m_aName, LineAuthor.m_aName);
		}

		if(LineAuthor.m_Active)
		{
			CurrentLine.m_Friend = LineAuthor.m_Friend;
			CurrentLine.m_pManagedTeeRenderInfo = GameClient()->CreateManagedTeeRenderInfo(LineAuthor);
		}
	}
	CurrentLine.m_GameTick = Client()->GameTick(g_Config.m_ClDummy);
	if(Client()->State() == IClient::STATE_ONLINE)
	{
		const NETADDR Address = Client()->ServerAddress();
		CurrentLine.m_GameChatLocalServer = net_addr_is_local(&Address);
	}
	CurrentLine.m_GameChatEligible = (CurrentLine.m_GameChatLocalServer || GameClient()->m_LocalProfile.Sync().CloudGhostAccount()[0]) &&
					 Client()->State() == IClient::STATE_ONLINE && CurrentLine.m_ClientId >= 0 &&
					 CurrentLine.m_TeamNumber == 0 && CurrentLine.m_aName[0] && CurrentLine.m_aOriginalText[0] != '/' &&
					 CurrentLine.m_ClientId < MAX_CLIENTS && CurrentLine.m_aName[0] != '\0';
	if(CurrentLine.m_GameChatEligible)
		RequestGameChatObservation(CurrentLine);
	if(CurrentLine.m_GameChatEligible && CurrentLine.m_ClientId == GameClient()->m_Snap.m_LocalClientId &&
		m_GameChatAwaitingEchoTargetSequence && time_get() < m_GameChatPendingReplyUntil &&
		str_comp(CurrentLine.m_aOriginalText, m_GameChatPendingLine.c_str()) == 0)
	{
		CurrentLine.m_GameChatPendingReplyTargetSequence = m_GameChatAwaitingEchoTargetSequence;
		const auto Target = FindChatLineBySequence(m_aLines, m_GameChatAwaitingEchoTargetSequence);
		if(Target != m_aLines.end())
		{
			const std::string Quote = std::string(Target->m_aName) + ": " + Target->m_aOriginalText;
			char aQuote[160];
			str_utf8_truncate(aQuote, sizeof(aQuote), Quote.c_str(), 112);
			CurrentLine.m_GameChatReplyQuote = aQuote;
			CurrentLine.m_GameChatLocalReply = true;
		}
		m_GameChatAwaitingEchoTargetSequence = 0;
		m_GameChatPendingLine.clear();
	}

	FChatMsgCheckAndPrint(CurrentLine);

	// play sound
	int64_t Now = time();
	if(ClientId == SERVER_MSG)
	{
		if(Now - m_aLastSoundPlayed[CHAT_SERVER] >= time_freq() * 3 / 10)
		{
			if(g_Config.m_SndServerMessage)
			{
				GameClient()->m_Sounds.Play(CSounds::CHN_GUI, SOUND_CHAT_SERVER, 1.0f);
				m_aLastSoundPlayed[CHAT_SERVER] = Now;
			}
		}
	}
	else if(ClientId == CLIENT_MSG)
	{
		// No sound yet
	}
	else if(Highlighted && Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		if(Now - m_aLastSoundPlayed[CHAT_HIGHLIGHT] >= time_freq() * 3 / 10)
		{
			char aBuf[1024];
			str_format(aBuf, sizeof(aBuf), "%s: %s", CurrentLine.m_aName, CurrentLine.m_aText);
			Client()->Notify("DDNet Chat", aBuf);
			if(g_Config.m_SndHighlight)
			{
				GameClient()->m_Sounds.Play(CSounds::CHN_GUI, SOUND_CHAT_HIGHLIGHT, 1.0f);
				m_aLastSoundPlayed[CHAT_HIGHLIGHT] = Now;
			}

			if(g_Config.m_ClEditor)
			{
				GameClient()->Editor()->UpdateMentions();
			}
		}
	}
	else if(Team != TEAM_WHISPER_SEND)
	{
		if(Now - m_aLastSoundPlayed[CHAT_CLIENT] >= time_freq() * 3 / 10)
		{
			bool PlaySound = CurrentLine.m_Team ? g_Config.m_SndTeamChat : g_Config.m_SndChat;
#if defined(CONF_VIDEORECORDER)
			if(IVideo::Current())
			{
				PlaySound &= (bool)g_Config.m_ClVideoShowChat;
			}
#endif
			if(PlaySound)
			{
				GameClient()->m_Sounds.Play(CSounds::CHN_GUI, SOUND_CHAT_CLIENT, 1.0f);
				m_aLastSoundPlayed[CHAT_CLIENT] = Now;
			}
		}
	}
}

void CChat::OnPrepareLines(float y)
{
	float x = 5.0f;
	float FontSize = this->FontSize();

	const bool IsScoreBoardOpen = GameClient()->m_Scoreboard.IsActive() && (Graphics()->ScreenAspect() > 1.7f); // only assume scoreboard when screen ratio is widescreen(something around 16:9)
	const bool ShowLargeArea = m_Show || (m_Mode != MODE_NONE && g_Config.m_ClShowChat == 1) || g_Config.m_ClShowChat == 2;
	const bool ForceRecreate = IsScoreBoardOpen != m_PrevScoreBoardShowed;
	m_PrevScoreBoardShowed = IsScoreBoardOpen;
	if(ShowLargeArea && !m_PrevShowChat)
		m_ExpandedSince = time_get();
	m_PrevShowChat = ShowLargeArea;

	const int TeeSize = MessageTeeSize();
	float RealMsgPaddingX = MessagePaddingX();
	float RealMsgPaddingY = MessagePaddingY();
	float RealMsgPaddingTee = TeeSize + MESSAGE_TEE_PADDING_RIGHT;

	if(g_Config.m_ClChatOld)
	{
		RealMsgPaddingX = 0;
		RealMsgPaddingY = 0;
		RealMsgPaddingTee = 0;
	}

	int64_t Now = time();
	float LineWidth = (IsScoreBoardOpen ? std::max(85.0f, FontSize * 85.0f / 6.0f) : g_Config.m_ClChatWidth) - (RealMsgPaddingX * 1.5f) - RealMsgPaddingTee;

	float HeightLimit = IsScoreBoardOpen ? 180.0f : (m_PrevShowChat ? 50.0f : 200.0f);
	float Begin = x;
	float TextBegin = Begin + RealMsgPaddingX / 2.0f;
	int OffsetType = IsScoreBoardOpen ? 1 : 0;

	for(size_t i = (m_PrevShowChat ? static_cast<size_t>(m_ChatScroll) : 0); i < m_aLines.size(); ++i)
	{
		CLine &Line = m_aLines[m_aLines.size() - 1 - i];
		if(!Line.m_Initialized)
			break;
		if(Now > Line.m_Time + 16 * time_freq() && !m_PrevShowChat)
			break;

		if(Line.m_TextContainerIndex.Valid() && !ForceRecreate && Line.m_aYOffset[OffsetType] >= 0.0f)
		{
			y -= Line.m_aYOffset[OffsetType];
			if(y < HeightLimit)
				break;
			continue;
		}

		TextRender()->DeleteTextContainer(Line.m_TextContainerIndex);
		Graphics()->DeleteQuadContainer(Line.m_QuadContainerIndex);

		char aClientId[16] = "";
		if(g_Config.m_ClShowIds && Line.m_ClientId >= 0 && Line.m_aName[0] != '\0')
		{
			GameClient()->FormatClientId(Line.m_ClientId, aClientId, EClientIdFormat::INDENT_AUTO);
		}

		const char *pText = Line.m_aText;
		if(Config()->m_ClStreamerMode && Line.m_ClientId == SERVER_MSG)
		{
			if(str_startswith(Line.m_aText, "Team save in progress. You'll be able to load with '/load ") && str_endswith(Line.m_aText, "'"))
			{
				pText = "Team save in progress. You'll be able to load with '/load *** *** ***'";
			}
			else if(str_startswith(Line.m_aText, "Team save in progress. You'll be able to load with '/load") && str_endswith(Line.m_aText, "if it fails"))
			{
				pText = "Team save in progress. You'll be able to load with '/load *** *** ***' if save is successful or with '/load *** *** ***' if it fails";
			}
			else if(str_startswith(Line.m_aText, "Team successfully saved by ") && str_endswith(Line.m_aText, " to continue"))
			{
				pText = "Team successfully saved by ***. Use '/load *** *** ***' to continue";
			}
		}

		// get the y offset (calculate it if we haven't done that yet)
		if(Line.m_aYOffset[OffsetType] < 0.0f)
		{
			CTextCursor MeasureCursor;
			MeasureCursor.SetPosition(vec2(TextBegin, 0.0f));
			MeasureCursor.m_FontSize = FontSize;
			MeasureCursor.m_Flags = 0;
			MeasureCursor.m_LineWidth = LineWidth;

			if(Line.m_ClientId >= 0 && Line.m_aName[0] != '\0')
			{
				MeasureCursor.m_X += RealMsgPaddingTee;

				if(Line.m_Friend && g_Config.m_ClMessageFriend)
				{
					TextRender()->TextEx(&MeasureCursor, "♥ ");
				}
			}

			TextRender()->TextEx(&MeasureCursor, aClientId);
			TextRender()->TextEx(&MeasureCursor, Line.m_aName);
			if(Line.m_ClientId >= 0 && Line.m_aName[0] != '\0')
			{
				TextRender()->TextEx(&MeasureCursor, ": ");
			}

			CTextCursor AppendCursor = MeasureCursor;
			AppendCursor.m_LongestLineWidth = 0.0f;
			if(!IsScoreBoardOpen && !g_Config.m_ClChatOld)
			{
				AppendCursor.m_StartX = MeasureCursor.m_X;
				AppendCursor.m_LineWidth -= MeasureCursor.m_LongestLineWidth;
			}

			AppendChatText(TextRender(), nullptr, AppendCursor, pText, Line.m_Translated);

			const float QuoteHeight = Line.m_GameChatReplyQuote.empty() ? 0.0f : FontSize * 0.78f + 2.0f;
			const float ReactionHeight = Line.m_vGameChatReactions.empty() ? 0.0f : std::max(8.0f, FontSize * 0.72f) + 2.0f;
			Line.m_aYOffset[OffsetType] = AppendCursor.Height() + RealMsgPaddingY + QuoteHeight + ReactionHeight;
		}

		y -= Line.m_aYOffset[OffsetType];

		// cut off if msgs waste too much space
		if(y < HeightLimit)
			break;

		m_vPreparedLines.push_back(m_aLines.size() - 1 - i);
		// the position the text was created
		const float QuoteHeight = Line.m_GameChatReplyQuote.empty() ? 0.0f : FontSize * 0.78f + 2.0f;
		Line.m_TextYOffset = y + QuoteHeight + RealMsgPaddingY / 2.0f;

		int CurRenderFlags = TextRender()->GetRenderFlags();
		TextRender()->SetRenderFlags(CurRenderFlags | ETextRenderFlags::TEXT_RENDER_FLAG_NO_AUTOMATIC_QUAD_UPLOAD);

		// reset the cursor
		CTextCursor LineCursor;
		LineCursor.SetPosition(vec2(TextBegin, Line.m_TextYOffset));
		LineCursor.m_FontSize = FontSize;
		LineCursor.m_LineWidth = LineWidth;

		// Message is from valid player
		if(Line.m_ClientId >= 0 && Line.m_aName[0] != '\0')
		{
			LineCursor.m_X += RealMsgPaddingTee;

			if(Line.m_Friend && g_Config.m_ClMessageFriend)
			{
				TextRender()->TextColor(color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageFriendColor)).WithAlpha(1.0f));
				TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
				TextRender()->CreateOrAppendTextContainer(Line.m_TextContainerIndex, &LineCursor, FontIcon::HEART);
				TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
				TextRender()->CreateOrAppendTextContainer(Line.m_TextContainerIndex, &LineCursor, " ");
			}
		}

		// render name
		ColorRGBA NameColor;
		if(Line.m_CustomColor)
			NameColor = *Line.m_CustomColor;
		else if(Line.m_ClientId == SERVER_MSG)
			NameColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageSystemColor));
		else if(Line.m_ClientId == CLIENT_MSG)
			NameColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageClientColor));
		else if(Line.m_Team)
			NameColor = CalculateNameColor(ColorHSLA(g_Config.m_ClMessageTeamColor));
		else if(Line.m_NameColor == TEAM_RED)
			NameColor = ColorRGBA(1.0f, 0.5f, 0.5f, 1.0f);
		else if(Line.m_NameColor == TEAM_BLUE)
			NameColor = ColorRGBA(0.7f, 0.7f, 1.0f, 1.0f);
		else if(Line.m_NameColor == TEAM_SPECTATORS)
			NameColor = ColorRGBA(0.75f, 0.5f, 0.75f, 1.0f);
		else if(Line.m_ClientId >= 0 && g_Config.m_ClChatTeamColors && GameClient()->m_Teams.Team(Line.m_ClientId))
			NameColor = GameClient()->GetDDTeamColor(GameClient()->m_Teams.Team(Line.m_ClientId), 0.75f);
		else
			NameColor = ColorRGBA(0.8f, 0.8f, 0.8f, 1.0f);

		TextRender()->TextColor(NameColor);
		TextRender()->CreateOrAppendTextContainer(Line.m_TextContainerIndex, &LineCursor, aClientId);
		TextRender()->CreateOrAppendTextContainer(Line.m_TextContainerIndex, &LineCursor, Line.m_aName);

		if(Line.m_ClientId >= 0 && Line.m_aName[0] != '\0')
		{
			TextRender()->TextColor(NameColor);
			TextRender()->CreateOrAppendTextContainer(Line.m_TextContainerIndex, &LineCursor, ": ");
		}

		ColorRGBA Color;
		if(Line.m_CustomColor)
			Color = *Line.m_CustomColor;
		else if(Line.m_ClientId == SERVER_MSG)
			Color = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageSystemColor));
		else if(Line.m_ClientId == CLIENT_MSG)
			Color = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageClientColor));
		else if(Line.m_Highlighted)
			Color = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageHighlightColor));
		else if(Line.m_Team)
			Color = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageTeamColor));
		else // regular message
			Color = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClMessageColor));
		TextRender()->TextColor(Color);

		CTextCursor AppendCursor = LineCursor;
		AppendCursor.m_LongestLineWidth = 0.0f;
		if(!IsScoreBoardOpen && !g_Config.m_ClChatOld)
		{
			AppendCursor.m_StartX = LineCursor.m_X;
			AppendCursor.m_LineWidth -= LineCursor.m_LongestLineWidth;
		}

		AppendChatText(TextRender(), &Line.m_TextContainerIndex, AppendCursor, pText, Line.m_Translated);

		float FullWidth = RealMsgPaddingX * 1.5f;
		if(!IsScoreBoardOpen && !g_Config.m_ClChatOld)
			FullWidth += LineCursor.m_LongestLineWidth + AppendCursor.m_LongestLineWidth;
		else
			FullWidth += std::max(LineCursor.m_LongestLineWidth, AppendCursor.m_LongestLineWidth);
		Line.m_aGameChatHitWidth[OffsetType] = FullWidth;
		if(!g_Config.m_ClChatOld && (Line.m_aText[0] != '\0' || Line.m_aName[0] != '\0'))
		{
			Graphics()->SetColor(1, 1, 1, 1);
			Line.m_QuadContainerIndex = Graphics()->CreateRectQuadContainer(Begin, y, FullWidth, Line.m_aYOffset[OffsetType], MessageRounding(), IGraphics::CORNER_ALL);
		}

		TextRender()->SetRenderFlags(CurRenderFlags);
		if(Line.m_TextContainerIndex.Valid())
			TextRender()->UploadTextContainer(Line.m_TextContainerIndex);
	}

	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

float CChat::BubbleOpacity(int ClientId) const
{
	if(!g_Config.m_ClChatBubbles || ClientId < 0 || ClientId >= MAX_CLIENTS ||
		(!g_Config.m_ClShowOwnChatBubble && (ClientId == GameClient()->m_aLocalIds[0] || ClientId == GameClient()->m_aLocalIds[1])))
		return 0.0f;
	const auto &Bubble = m_aBubbles[ClientId];
	if(!Bubble.m_Start)
		return 0.0f;
	const float Age = (time_get() - Bubble.m_Start) / static_cast<float>(time_freq());
	const float In = std::clamp(Age / 0.18f, 0.0f, 1.0f);
	const float Out = std::clamp((g_Config.m_ClBubbleDuration - Age) / 0.4f, 0.0f, 1.0f);
	return In * (2.0f - In) * Out;
}

void CChat::RenderBubble(int ClientId, vec2 Position, float Alpha)
{
	const float Opacity = BubbleOpacity(ClientId);
	if(Opacity <= 0.0f)
		return;
	const auto &Bubble = m_aBubbles[ClientId];
	const auto &Outgoing = m_aOutgoingBubbles[ClientId];
	const float Age = (time_get() - Bubble.m_Start) / static_cast<float>(time_freq());
	const float In = std::clamp(Age / 0.18f, 0.0f, 1.0f);
	const float Out = std::clamp(Age / 0.24f, 0.0f, 1.0f);
	if(Outgoing.m_Start && Bubble.m_Start - Outgoing.m_Start < g_Config.m_ClBubbleDuration * time_freq() && Out < 1.0f)
		DrawWorldBubble(Outgoing, Position - vec2(0, 42.0f * Out * (2.0f - Out)), Alpha * (1.0f - Out), 1.0f);
	DrawWorldBubble(Bubble, Position, Alpha * Opacity, In * (2.0f - In));
}

void CChat::DrawWorldBubble(const SBubble &Bubble, vec2 Position, float Alpha, float Progress)
{
	const float Font = 18.0f;
	constexpr float MaxWidth = 358.0f;
	const CLine *pTranslated = nullptr;
	if(g_Config.m_ClReivChatTranslate)
	{
		const auto It = FindChatLineBySequence(m_aLines, Bubble.m_Sequence);
		if(It != m_aLines.end() &&
			It->m_CachedTranslationLanguage == g_Config.m_ClReivChatLanguage && It->m_aCachedTranslation[0])
			pTranslated = &*It;
	}
	const bool Translated = pTranslated != nullptr;
	const int Language = Translated ? g_Config.m_ClReivChatLanguage : -1;
	if(Bubble.m_LayoutLanguage != Language)
	{
		Bubble.m_LayoutLanguage = Language;
		Bubble.m_LineCount = 0;
	}
	const char *pNext = Bubble.m_LineCount == 0 ? (Translated ? pTranslated->m_aCachedTranslation : Bubble.m_aText) : "";
	while(*pNext && Bubble.m_LineCount < 2)
	{
		int End = 0;
		int WordEnd = 0;
		while(pNext[End])
		{
			const int Next = str_utf8_forward(pNext, End);
			if(TextRender()->TextWidth(Font, pNext, Next) > MaxWidth)
				break;
			if(pNext[End] == ' ')
				WordEnd = End;
			End = Next;
		}
		const bool Overflow = pNext[End] != '\0';
		if(Bubble.m_LineCount == 0 && Overflow && WordEnd > 0)
			End = WordEnd;
		if(End == 0)
			End = str_utf8_forward(pNext, 0);
		std::string &Line = Bubble.m_aLines[Bubble.m_LineCount++];
		Line.assign(pNext, End);
		pNext += End;
		while(*pNext == ' ')
			++pNext;
		if(Bubble.m_LineCount == 2 && *pNext)
		{
			const float EllipsisWidth = TextRender()->TextWidth(Font, "...");
			while(!Line.empty() && TextRender()->TextWidth(Font, Line.c_str()) + EllipsisWidth > MaxWidth)
				Line.resize(str_utf8_rewind(Line.c_str(), static_cast<int>(Line.size())));
			Line += "...";
		}
		Bubble.m_aWidths[Bubble.m_LineCount - 1] = TextRender()->TextWidth(Font, Line.c_str());
	}
	const float TextWidth = Bubble.m_LineCount == 2 ? std::max(Bubble.m_aWidths[0], Bubble.m_aWidths[1]) : Bubble.m_aWidths[0];
	const bool Minimal = g_Config.m_ClReivBubbleMinimal != 0;
	const float Padding = Minimal ? 4.0f : 6.0f;
	const float Width = std::max(14.0f, TextWidth) + (Minimal ? 12.0f : 20.0f);
	const float Height = Font * Bubble.m_LineCount + Padding * 2.0f;
	const float Y = Position.y - 52.0f - Height + 9.0f * (1.0f - Progress);
	const float Opacity = Alpha * g_Config.m_ClBubbleOpacity / 100.0f;
	const ColorRGBA Bg = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClBubbleColor)).WithAlpha(Opacity);
	const float Radius = std::min(Height / 2.0f, static_cast<float>(g_Config.m_ClBubbleRadius));
	const CUIRect Body{Position.x - Width / 2.0f, Y, Width, Height};
	if(Minimal)
		Body.Draw(ColorRGBA(0.035f, 0.045f, 0.065f, Opacity), IGraphics::CORNER_ALL, 4.0f);
	else if(g_Config.m_ClBubbleGradient)
		ReivStyle::DrawSmoothGradient(Graphics(), Body, Opacity, Radius, false, 0.48f);
	else
		Body.Draw(Bg, IGraphics::CORNER_ALL, Radius);
	if(!Minimal)
	{
		Graphics()->TextureClear();
		Graphics()->QuadsBegin();
		Graphics()->SetColor(g_Config.m_ClBubbleGradient ? ReivStyle::BLUE.WithAlpha(Opacity).Multiply(ColorRGBA(0.50f, 0.50f, 0.50f, 1.0f)) : Bg);
		const vec2 Tail(Position.x, Y + Height + 6.0f);
		const IGraphics::CFreeformItem Arrow(Tail, Tail + vec2(-5, -7), Tail + vec2(5, -7), Tail + vec2(5, -7));
		Graphics()->QuadsDrawFreeform(&Arrow, 1);
		Graphics()->QuadsEnd();
	}
	TextRender()->TextColor(0.94f, 0.98f, 1.0f, Alpha);
	TextRender()->TextOutlineColor(TextRender()->DefaultTextOutlineColor().WithMultipliedAlpha(!Minimal && g_Config.m_ClBubbleOutline ? Alpha : 0.0f));
	for(int Line = 0; Line < Bubble.m_LineCount; ++Line)
		TextRender()->Text(Position.x - Bubble.m_aWidths[Line] / 2.0f, Y + Padding + Font * Line, Font, Bubble.m_aLines[Line].c_str(), -1.0f);
	TextRender()->TextColor(TextRender()->DefaultTextColor());
	TextRender()->TextOutlineColor(TextRender()->DefaultTextOutlineColor());
}

namespace
{
	std::string ChatLower(std::string_view Text)
	{
		std::string Input(Text), Result(Text.size() * 2 + 1, '\0');
		str_utf8_tolower(Input.c_str(), Result.data(), Result.size());
		Result.resize(str_length(Result.c_str()));
		return Result;
	}

	bool ChatWord(int Code)
	{
		return (Code >= 'A' && Code <= 'Z') || (Code >= 'a' && Code <= 'z') ||
		       (Code >= 0x00c0 && Code <= 0x02af) || (Code >= 0x0370 && Code <= 0x052f) ||
		       (Code >= 0x0590 && Code <= 0x06ff) || (Code >= 0x0900 && Code <= 0x0e7f) ||
		       (Code >= 0x3040 && Code <= 0x30ff) || (Code >= 0x3400 && Code <= 0x9fff) ||
		       (Code >= 0xac00 && Code <= 0xd7af) ||
		       (Code >= '0' && Code <= '9') || Code == '_' || Code == '\'';
	}

	const char *WhisperBody(const char *pLine)
	{
		const char *pCommand = str_utf8_skip_whitespaces(pLine);
		const char *pRecipient = str_startswith(pCommand, "/w ");
		if(!pRecipient)
			pRecipient = str_startswith(pCommand, "/whisper ");
		if(!pRecipient)
			return nullptr;
		pRecipient = str_utf8_skip_whitespaces(pRecipient);
		const bool Quoted = *pRecipient == '"';
		const char *pEnd = Quoted ? str_find(pRecipient + 1, "\"") : str_find(pRecipient, " ");
		if(!pEnd || pEnd <= pRecipient + Quoted || (Quoted && pEnd[1] != ' '))
			return nullptr;
		const char *pBody = str_utf8_skip_whitespaces(pEnd + 1);
		return *pBody ? pBody : nullptr;
	}
}

std::string CChat::ProtectChatText(CTranslation &Translation, const char *pLine, int ClientId)
{
	// Keep player names outside the text sent to the translator. If the
	// translator changes a placeholder, discard its output.
	std::string Protected;
	std::string_view Original(pLine);
	if(ClientId == CLIENT_MSG)
	{
		const char *pWhisperBody = WhisperBody(pLine);
		size_t PrefixEnd = pWhisperBody ? pWhisperBody - pLine : 0;
		for(const auto &Player : GameClient()->m_aClients)
		{
			const std::string_view Name(Player.m_aName);
			if(!pWhisperBody && Player.m_Active && !Name.empty() && Original.starts_with(Name) &&
				Name.size() < Original.size() && Original[Name.size()] == ':')
				PrefixEnd = std::max(PrefixEnd, Name.size() + 1);
		}
		if(PrefixEnd)
		{
			const auto *pBody = str_utf8_skip_whitespaces(pLine + PrefixEnd);
			if(!*pBody)
				return {};
			PrefixEnd = pBody - pLine;
			Translation.m_AddressedPrefix = Original.substr(0, PrefixEnd);
			Original.remove_prefix(PrefixEnd);
		}
	}
	const auto IsBoundary = [](int Code) {
		return str_utf8_isspace(Code) || Code == 0 ||
		       (Code > 0 && Code < 128 && std::string_view("@,:;.!?()[]{}<>/|+=-\"'").find(static_cast<char>(Code)) != std::string_view::npos) ||
		       (Code >= 0x3000 && Code <= 0x303f) ||
		       Code == 0xff01 || Code == 0xff0c || Code == 0xff1a || Code == 0xff1f ||
		       Code == 0x2018 || Code == 0x2019 || Code == 0x201c || Code == 0x201d;
	};
	const auto MarkerFor = [&](std::string_view Value) {
		std::string Marker = "ZXQ" + std::to_string(Translation.m_vNames.size()) + "QXZ";
		while(Original.find(Marker) != std::string_view::npos)
			Marker += 'Z';
		Translation.m_vNames.emplace_back(Marker, Value);
		return Marker;
	};
	const std::string_view Map = Client()->ServerInfo().m_aMap;
	bool AtBoundary = true;
	for(size_t Offset = 0; Offset < Original.size();)
	{
		const auto Rest = Original.substr(Offset);
		std::string_view Match;
		if(AtBoundary)
		{
			const auto Consider = [&](std::string_view Name) {
				if(Name.size() <= Match.size() || !Rest.starts_with(Name))
					return;
				const char *pAfter = Rest.data() + Name.size();
				if(Name.size() == Rest.size() || IsBoundary(str_utf8_decode(&pAfter)))
					Match = Name;
			};
			Consider(Map);
			for(const auto &Player : GameClient()->m_aClients)
			{
				const std::string_view Name(Player.m_aName);
				if(!Player.m_Active || Name.size() <= Match.size() || Name.size() > Rest.size())
					continue;
				const bool Mention = ChatMentionAt(Original.data(), Rest.data(), Name.size()) ||
						     (Offset > 0 && Original[Offset - 1] == '@' && (Name.size() == Rest.size() || IsBoundary(static_cast<unsigned char>(Rest[Name.size()]))));
				if(Mention && ChatLower(Rest.substr(0, Name.size())) == ChatLower(Name))
					Match = Rest.substr(0, Name.size());
			}
			const auto Link = Rest.substr(0, Rest.find_first_of(" \t\r\n"));
			const bool Domain = Link.find('.') != std::string_view::npos &&
					    (Link.ends_with(".org") || Link.ends_with(".net") || Link.ends_with(".com") || Link.ends_with(".gg"));
			if(Domain || Rest.starts_with("https://") || Rest.starts_with("http://") || Rest.starts_with("www.") ||
				(Rest.size() > 1 && (Rest[0] == '/' || Rest[0] == '@') && ChatWord(Rest[1])))
			{
				if(Link.size() > Match.size())
					Match = Link;
			}
		}
		const char *pNext = Rest.data();
		const int Code = str_utf8_decode(&pNext);
		if(!Match.empty())
		{
			Protected += MarkerFor(Match);
			Offset += Match.size();
			AtBoundary = false;
			continue;
		}
		if(!ChatWord(Code))
		{
			constexpr std::string_view aEmoticons[] = {":-)", ":-(", ":-D", ":)", ":(", ":D", ";)", "xD", "<3", "^^"};
			std::string_view Emoticon;
			for(const auto Candidate : aEmoticons)
				if(Rest.starts_with(Candidate))
				{
					Emoticon = Candidate;
					break;
				}
			if(!Emoticon.empty())
			{
				Protected += MarkerFor(Emoticon);
				Offset += Emoticon.size();
				AtBoundary = true;
				continue;
			}
			const size_t Length = pNext - Rest.data();
			const bool Symbol = Code >= 0x1f000 || Code == 0xfe0f || Code == 0x200d ||
					    (Code >= 0x2600 && Code <= 0x27ff);
			const auto Segment = Rest.substr(0, Length);
			Protected += Symbol ? MarkerFor(Segment) : std::string(Segment);
			Offset += Length;
			AtBoundary = true;
			continue;
		}
		while(pNext < Original.data() + Original.size())
		{
			const char *pEnd = pNext;
			if(!ChatWord(str_utf8_decode(&pEnd)))
				break;
			pNext = pEnd;
		}
		const auto Word = Rest.substr(0, pNext - Rest.data());
		Protected += Word;
		Offset += Word.size();
		AtBoundary = false;
	}
	return Protected;
}

bool CChat::RequestTranslation(std::deque<CTranslation> &Queue, const char *pLine, int ClientId, int Team, int Language, uint64_t LineSequence)
{
	const std::string Origin = CReivSync::ResolveOrigin(g_Config.m_ClReivApiUrl);
	if(Queue.size() >= 32 || !Origin.starts_with("https://") || Language < 0 ||
		Language >= static_cast<int>(std::size(CHAT_TRANSLATION_LANGUAGES)))
		return false;
	CTranslation Translation{};
	Translation.m_Original = pLine;
	Translation.m_ClientId = ClientId;
	Translation.m_Team = Team;
	Translation.m_Language = Language;
	Translation.m_LineSequence = LineSequence;
	if(ClientId >= 0 && ClientId < MAX_CLIENTS)
		Translation.m_Name = GameClient()->m_aClients[ClientId].m_aName;

	const std::string Protected = ProtectChatText(Translation, pLine, ClientId);
	if(Protected.empty() || Protected.size() > 1024)
		return false;
	Translation.m_CacheKey = Origin + '\n' + CHAT_TRANSLATION_LANGUAGES[Language] + '\n' + Protected;
	Translation.m_Deadline = time_get() + 26 * time_freq();
	if(!m_TranslationCache.contains(Translation.m_CacheKey))
	{
		auto &Pending = m_TranslationInFlight[Translation.m_CacheKey];
		Translation.m_pRequest = Pending.lock();
		if(!Translation.m_pRequest || Translation.m_pRequest->Done())
		{
			CJsonStringWriter Json;
			Json.BeginObject();
			Json.WriteAttribute("text");
			Json.WriteStrValue(Protected.c_str());
			Json.WriteAttribute("target");
			Json.WriteStrValue(CHAT_TRANSLATION_LANGUAGES[Language]);
			Json.EndObject();
			const std::string Body = Json.GetOutputString();
			Translation.m_pRequest = HttpPostJson((Origin + "/v1/chat/translate").c_str(), Body.c_str());
			Translation.m_pRequest->Sensitive();
			Translation.m_pRequest->Timeout(CTimeout{1500, 26000, 0, 0});
			Translation.m_pRequest->MaxResponseSize(16384);
			Pending = Translation.m_pRequest;
			Http()->Run(Translation.m_pRequest);
		}
		if(m_TranslationInFlight.size() > 128)
			std::erase_if(m_TranslationInFlight, [](const auto &Item) { return Item.second.expired(); });
	}
	Queue.push_back(std::move(Translation));
	return true;
}

bool CChat::TranslationReady(const CTranslation &Translation) const
{
	return !Translation.m_pRequest || Translation.m_pRequest->Done() || time_get() >= Translation.m_Deadline;
}

std::string CChat::TranslationResult(const CTranslation &Translation)
{
	std::string Text;
	const auto Cached = m_TranslationCache.find(Translation.m_CacheKey);
	if(Cached != m_TranslationCache.end())
		Text = Cached->second;
	else
	{
		if(!Translation.m_pRequest || Translation.m_pRequest->State() != EHttpState::DONE)
			return {};
		std::unique_ptr<json_value, decltype(&json_value_free)> Result(Translation.m_pRequest->ResultJson(), json_value_free);
		if(!Result || (*Result)["text"].type != json_string)
			return {};
		Text = static_cast<const char *>((*Result)["text"]);
	}
	const std::string Raw = Text;
	for(const auto &[Marker, Name] : Translation.m_vNames)
	{
		std::string Folded = Text;
		for(char &Ch : Folded)
			if(Ch >= 'A' && Ch <= 'Z')
				Ch += 'a' - 'A';
		const auto Key = ChatLower(Marker);
		const size_t Position = Folded.find(Key);
		if(Position == std::string::npos || Folded.find(Key, Position + Marker.size()) != std::string::npos)
			return {};
		const bool Punctuation = !Name.empty() && (Name.front() == '!' || Name.front() == '?');
		const size_t Start = Punctuation && Position > 0 && Text[Position - 1] == ' ' ? Position - 1 : Position;
		Text.replace(Start, Position - Start + Marker.size(), Name);
	}
	if(!str_utf8_check(Text.c_str()) || *str_utf8_skip_whitespaces(Text.c_str()) == '\0' ||
		*str_utf8_skip_whitespaces(Text.c_str()) == '/')
		return {};
	for(char &Character : Text)
		if(Character == '\n' || Character == '\r' || Character == '\t')
			Character = ' ';
	if(Cached == m_TranslationCache.end())
	{
		if(m_TranslationCache.size() >= 256)
			m_TranslationCache.clear();
		m_TranslationCache.emplace(Translation.m_CacheKey, Raw);
	}
	return Translation.m_AddressedPrefix + Text;
}

void CChat::PollTranslations()
{
	bool Rebuild = false;
	for(size_t Index = 0; Index < m_Translations.size();)
	{
		if(!TranslationReady(m_Translations[Index]))
		{
			++Index;
			continue;
		}
		CTranslation Translation = std::move(m_Translations[Index]);
		m_Translations.erase(m_Translations.begin() + Index);
		std::string Text = g_Config.m_ClReivChatLanguage == Translation.m_Language ? TranslationResult(Translation) : std::string{};
		const bool Changed = !Text.empty() && Text != Translation.m_Original;
		if(Translation.m_LineSequence)
		{
			auto Line = FindChatLineBySequence(m_aLines, Translation.m_LineSequence);
			if(Line != m_aLines.end() && Line->m_Initialized)
			{
				Line->m_TranslationPending = false;
				Line->m_TranslationAttempted = true;
				Line->m_CachedTranslationLanguage = Translation.m_Language;
				Line->m_aCachedTranslation[0] = '\0';
				if(Changed)
					str_utf8_truncate(Line->m_aCachedTranslation, sizeof(Line->m_aCachedTranslation), Text.c_str(), MAX_CHAT_LENGTH);
				const bool Enabled = g_Config.m_ClReivChatTranslate && g_Config.m_ClReivChatLanguage == Translation.m_Language;
				Line->m_Translated = Enabled && Changed;
				str_utf8_truncate(Line->m_aText, sizeof(Line->m_aText), Line->m_Translated ? Text.c_str() : Line->m_aOriginalText, MAX_CHAT_LENGTH);
				Rebuild = true;
			}
			continue;
		}
		const bool Enabled = g_Config.m_ClReivChatTranslate;
		const bool ShowTranslation = Enabled && g_Config.m_ClReivChatLanguage == Translation.m_Language && Changed;
		AddLineWithTranslation(Translation.m_ClientId, Translation.m_Team, ShowTranslation ? Text.c_str() : Translation.m_Original.c_str(), true, ShowTranslation,
			Translation.m_Original.c_str(), Changed ? Text.c_str() : nullptr, Translation.m_Language);
	}
	if(Rebuild)
		RebuildChat();

	if(m_OutgoingTranslations.empty() || !TranslationReady(m_OutgoingTranslations.front()) ||
		m_LastChatSend + time_freq() >= time())
		return;
	CTranslation Translation = std::move(m_OutgoingTranslations.front());
	m_OutgoingTranslations.pop_front();
	const std::string Text = TranslationResult(Translation);
	if(Client()->State() == IClient::STATE_ONLINE)
	{
		char aMessage[MAX_CHAT_LENGTH];
		str_utf8_truncate(aMessage, sizeof(aMessage), Text.empty() ? Translation.m_Original.c_str() : Text.c_str(), MAX_CHAT_LENGTH);
		SendChatNow(Translation.m_Team, aMessage);
	}
}

void CChat::SyncChatTranslation()
{
	const bool Enabled = g_Config.m_ClReivChatTranslate != 0;
	const int Language = g_Config.m_ClReivChatLanguage;
	const bool LanguageChanged = Enabled && Language != m_LastChatTranslationLanguage;
	const bool ToggleChanged = Enabled != m_LastChatTranslationEnabled;
	m_LastChatTranslationEnabled = Enabled;
	m_LastChatTranslationLanguage = Language;

	if(!ToggleChanged && !LanguageChanged && !Enabled)
		return;

	bool Rebuild = false;
	if(!Enabled || LanguageChanged)
	{
		for(auto &Line : m_aLines)
		{
			if(!Line.m_Initialized)
				continue;
			if(Line.m_Translated)
			{
				str_utf8_truncate(Line.m_aText, sizeof(Line.m_aText), Line.m_aOriginalText, MAX_CHAT_LENGTH);
				Line.m_Translated = false;
				Rebuild = true;
			}
			if(!Enabled && !Line.m_aCachedTranslation[0])
				Line.m_TranslationAttempted = false;
		}
	}
	if(Enabled)
	{
		int Count = 0;
		for(size_t Offset = 0; Offset < m_aLines.size() && Offset < 128 && Count < 10; ++Offset)
		{
			const size_t Index = m_aLines.size() - 1 - Offset;
			CLine &Line = m_aLines[Index];
			if(!Line.m_Initialized || Line.m_ClientId < 0 || (Line.m_TeamNumber != 0 && Line.m_TeamNumber != 3) ||
				Line.m_ClientId == GameClient()->m_Snap.m_LocalClientId)
				continue;
			++Count;
			if(Line.m_CachedTranslationLanguage == Language && Line.m_aCachedTranslation[0])
			{
				if(!Line.m_Translated || str_comp(Line.m_aText, Line.m_aCachedTranslation) != 0)
				{
					str_utf8_truncate(Line.m_aText, sizeof(Line.m_aText), Line.m_aCachedTranslation, MAX_CHAT_LENGTH);
					Line.m_Translated = true;
					Rebuild = true;
				}
			}

			else if(!Line.m_TranslationPending &&
				(!Line.m_TranslationAttempted || Line.m_CachedTranslationLanguage != Language) &&
				RequestTranslation(m_Translations, Line.m_aOriginalText, Line.m_ClientId, Line.m_TeamNumber, Language, Line.m_Sequence))
			{
				Line.m_TranslationPending = true;
			}
		}
	}
	if(Rebuild)
		RebuildChat();
}

void CChat::OnRender()
{
	if(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusChat && m_Mode == MODE_NONE)
		return;
	SyncChatTranslation();
	PollTranslations();
	if(Client()->State() == IClient::STATE_ONLINE)
		PollGameChatLinks();
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;
	const auto OriginalScreen = Graphics()->GetScreen();
	const bool ContextPressed = m_GameChatContextPressed;
	m_GameChatContextPressed = false;

	// send pending chat messages
	if(m_OutgoingTranslations.empty() && m_PendingChatCounter > 0 && m_LastChatSend + time_freq() < time())
	{
		CHistoryEntry *pEntry = m_History.Last();
		for(int i = m_PendingChatCounter - 1; pEntry; --i, pEntry = m_History.Prev(pEntry))
		{
			if(i == 0)
			{
				if(pEntry->m_GameChatReplyTargetSequence)
					m_GameChatReplySequence = pEntry->m_GameChatReplyTargetSequence;
				SendChat(pEntry->m_Team, pEntry->m_aText);
				break;
			}
		}
		--m_PendingChatCounter;
	}

	const float Height = 300.0f;
	const float Width = Height * Graphics()->ScreenAspect();
	Graphics()->MapScreenToSize(Width, Height);

	float x = 5.0f;
	float y = 300.0f - 20.0f * FontSize() / 6.0f;
	float ScaledFontSize = FontSize() * (8.0f / 6.0f);
	if(m_Mode != MODE_NONE)
	{
		// render chat input
		CTextCursor InputCursor;
		InputCursor.SetPosition(vec2(x, y));
		InputCursor.m_FontSize = ScaledFontSize;
		InputCursor.m_LineWidth = Width - 190.0f;

		if(m_Mode == MODE_ALL)
			TextRender()->TextEx(&InputCursor, Localize("All"));
		else if(m_Mode == MODE_TEAM)
			TextRender()->TextEx(&InputCursor, Localize("Team"));
		else
			TextRender()->TextEx(&InputCursor, Localize("Chat"));

		if(g_Config.m_ClReivChatTranslateOutgoing)
		{
			TextRender()->TextColor(ReivStyle::MINT);
			TextRender()->TextEx(&InputCursor, " [A→]");
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}

		TextRender()->TextEx(&InputCursor, ": ");

		const float MessageMaxWidth = InputCursor.m_LineWidth - (InputCursor.m_X - InputCursor.m_StartX);
		const CUIRect ClippingRect = {InputCursor.m_X, InputCursor.m_Y, MessageMaxWidth, 2.25f * InputCursor.m_FontSize};
		const float XScale = Graphics()->ScreenWidth() / Width;
		const float YScale = Graphics()->ScreenHeight() / Height;
		m_Input.Activate(EInputPriority::CHAT);
		const float TopPadding = m_Input.TypingAnimationTopPadding(InputCursor.m_FontSize);
		const int ClipTop = (int)((ClippingRect.y - TopPadding) * YScale);
		const int ClipBottom = (int)((ClippingRect.y + ClippingRect.h) * YScale);
		Graphics()->ClipEnable((int)(ClippingRect.x * XScale), ClipTop, (int)(ClippingRect.w * XScale), ClipBottom - ClipTop);

		float ScrollOffset = m_Input.GetScrollOffset();
		float ScrollOffsetChange = m_Input.GetScrollOffsetChange();

		const CUIRect InputCursorRect = {InputCursor.m_X, InputCursor.m_Y - ScrollOffset, 0.0f, 0.0f};
		const bool WasChanged = m_Input.WasChanged();
		const bool WasCursorChanged = m_Input.WasCursorChanged();
		const bool Changed = WasChanged || WasCursorChanged;
		const STextBoundingBox BoundingBox = m_Input.Render(&InputCursorRect, InputCursor.m_FontSize, TEXTALIGN_TL, Changed, MessageMaxWidth, 0.0f);

		Graphics()->ClipDisable();

		// Scroll up or down to keep the caret inside the clipping rect
		const float CaretPositionY = m_Input.GetCaretPosition().y - ScrollOffsetChange;
		if(CaretPositionY < ClippingRect.y)
			ScrollOffsetChange -= ClippingRect.y - CaretPositionY;
		else if(CaretPositionY + InputCursor.m_FontSize > ClippingRect.y + ClippingRect.h)
			ScrollOffsetChange += CaretPositionY + InputCursor.m_FontSize - (ClippingRect.y + ClippingRect.h);

		Ui()->DoSmoothScrollLogic(&ScrollOffset, &ScrollOffsetChange, ClippingRect.h, BoundingBox.m_H);

		m_Input.SetScrollOffset(ScrollOffset);
		m_Input.SetScrollOffsetChange(ScrollOffsetChange);

		// Autocompletion hint
		if(m_Input.GetString()[0] == '/' && m_Input.GetString()[1] != '\0' && !m_vServerCommands.empty())
		{
			for(const auto &Command : m_vServerCommands)
			{
				if(str_startswith_nocase(Command.m_aName, m_Input.GetString() + 1))
				{
					InputCursor.m_X = InputCursor.m_X + TextRender()->TextWidth(InputCursor.m_FontSize, m_Input.GetString(), -1, InputCursor.m_LineWidth);
					InputCursor.m_Y = m_Input.GetCaretPosition().y;
					TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.5f);
					TextRender()->TextEx(&InputCursor, Command.m_aName + str_length(m_Input.GetString() + 1));
					TextRender()->TextColor(TextRender()->DefaultTextColor());
					break;
				}
			}
		}
	}

#if defined(CONF_VIDEORECORDER)
	if(!((g_Config.m_ClShowChat && !IVideo::Current()) || (g_Config.m_ClVideoShowChat && IVideo::Current())))
#else
	if(!g_Config.m_ClShowChat)
#endif
		return;

	y -= ScaledFontSize;

	OnPrepareLines(y);

	bool IsScoreBoardOpen = GameClient()->m_Scoreboard.IsActive() && (Graphics()->ScreenAspect() > 1.7f); // only assume scoreboard when screen ratio is widescreen(something around 16:9)

	int64_t Now = time();
	float HeightLimit = IsScoreBoardOpen ? 180.0f : (m_PrevShowChat ? 50.0f : 200.0f);
	int OffsetType = IsScoreBoardOpen ? 1 : 0;

	float RealMsgPaddingX = MessagePaddingX();
	float RealMsgPaddingY = MessagePaddingY();
	const ColorRGBA Background = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClChatBackgroundColor, true));
	const float Expand = m_PrevShowChat && m_ExpandedSince ?
				     std::clamp((time_get() - m_ExpandedSince) / (0.18f * time_freq()), 0.0f, 1.0f) :
				     1.0f;
	const vec2 UiToChat = vec2(Width, Height) / Ui()->Screen()->Size();
	const vec2 ChatMouse = Ui()->MousePos() * UiToChat;

	if(g_Config.m_ClChatOld)
	{
		RealMsgPaddingX = 0;
		RealMsgPaddingY = 0;
	}

	for(size_t i = (m_PrevShowChat ? static_cast<size_t>(m_ChatScroll) : 0); i < m_aLines.size(); ++i)
	{
		CLine &Line = m_aLines[m_aLines.size() - 1 - i];
		if(!Line.m_Initialized)
			break;
		if(Now > Line.m_Time + 16 * time_freq() && !m_PrevShowChat)
			break;

		y -= Line.m_aYOffset[OffsetType];

		// A line culled by the history viewport has no interactive area.
		if(y < HeightLimit)
			break;
		const CUIRect LineHit{x, y, Line.m_aGameChatHitWidth[OffsetType] + 2.0f, Line.m_aYOffset[OffsetType]};
		if(ContextPressed && m_Mode != MODE_NONE && !GameClient()->m_Menus.IsActive() && Line.m_GameChatEligible && LineHit.Inside(ChatMouse))
		{
			Ui()->ClosePopupMenu(&s_GameChatPopupId);
			g_GameChatPopup.m_Sequence = Line.m_Sequence;
			g_GameChatPopup.m_ClientId = Line.m_ClientId;
			g_GameChatPopup.m_Tick = Line.m_GameTick;
			g_GameChatPopup.m_Name = Line.m_aName;
			g_GameChatPopup.m_Text = Line.m_aOriginalText;
			g_GameChatPopup.m_Hash = Line.m_aGameChatHash;
			NETADDR Address = Client()->ServerAddress();
			char aAddress[NETADDR_MAXSTRSIZE];
			net_addr_str(&Address, aAddress, sizeof(aAddress), true);
			g_GameChatPopup.m_Address = aAddress;
			SPopupMenuProperties Props;
			Props.m_Shadow = true;
			Props.m_BackgroundColor = ReivStyle::SURFACE.WithAlpha(0.90f);
			Props.m_BorderColor = ReivStyle::VIOLET.WithAlpha(0.30f);
			Ui()->DoPopupMenu(&s_GameChatPopupId, Ui()->MouseX(), Ui()->MouseY(), 190.0f, 90.0f, this, PopupGameChatContext, Props);
		}

		const float Age = std::max(0.0f, (Now - Line.m_Time) / static_cast<float>(time_freq()));
		const float Entrance = std::clamp(Age / 0.18f, 0.0f, 1.0f);
		const float Fade = m_PrevShowChat ? 1.0f : std::clamp((16.0f - Age) / 2.0f, 0.0f, 1.0f);
		const float Blend = Entrance * (2.0f - Entrance) * Fade * Fade * Expand;
		const float QuoteHeight = Line.m_GameChatReplyQuote.empty() ? 0.0f : FontSize() * 0.78f + 2.0f;
		const float ReactionHeight = Line.m_vGameChatReactions.empty() ? 0.0f : std::max(8.0f, FontSize() * 0.72f) + 2.0f;
		const float TextTargetY = y + QuoteHeight + RealMsgPaddingY / 2.0f;

		// Draw backgrounds for messages in one batch
		if(!g_Config.m_ClChatOld)
		{
			Graphics()->TextureClear();
			if(Line.m_QuadContainerIndex != -1)
			{
				Graphics()->SetColor(Background.WithMultipliedAlpha(Blend));
				Graphics()->RenderQuadContainerEx(Line.m_QuadContainerIndex, 0, -1, 0, (TextTargetY + 5.0f * (1.0f - Entrance) * (1.0f - Entrance)) - Line.m_TextYOffset);
			}
		}

		if(Line.m_TextContainerIndex.Valid())
		{
			if(!g_Config.m_ClChatOld && Line.m_pManagedTeeRenderInfo != nullptr)
			{
				CTeeRenderInfo &TeeRenderInfo = Line.m_pManagedTeeRenderInfo->TeeRenderInfo();
				const int TeeSize = MessageTeeSize();
				TeeRenderInfo.m_Size = TeeSize;

				float RowHeight = FontSize() + RealMsgPaddingY;
				float OffsetTeeY = TeeSize / 2.0f;
				float FullHeightMinusTee = RowHeight - TeeSize;

				RenderTools()->RenderIdleTeeAtCenter(&TeeRenderInfo, vec2(x + (RealMsgPaddingX + TeeSize) / 2.0f, y + QuoteHeight + OffsetTeeY + FullHeightMinusTee / 2.0f), EMOTE_NORMAL, vec2(1, 0.1f), Blend);
			}

			const ColorRGBA TextColor = TextRender()->DefaultTextColor().WithMultipliedAlpha(Blend);
			const ColorRGBA TextOutlineColor = TextRender()->DefaultTextOutlineColor().WithMultipliedAlpha(Blend);
			TextRender()->RenderTextContainer(Line.m_TextContainerIndex, TextColor, TextOutlineColor, 0, (TextTargetY + 5.0f * (1.0f - Entrance) * (1.0f - Entrance)) - Line.m_TextYOffset);
		}
		if(!Line.m_GameChatReplyQuote.empty())
		{
			const float QuoteSize = FontSize() * 0.72f;
			const ColorRGBA PreviousColor = TextRender()->DefaultTextColor();
			TextRender()->TextColor(ReivStyle::MUTED.WithMultipliedAlpha(Blend));
			TextRender()->Text(x + MessageTeeSize() + MESSAGE_TEE_PADDING_RIGHT + 2.0f, y + RealMsgPaddingY / 2.0f, QuoteSize,
				(std::string("↪ ") + Line.m_GameChatReplyQuote).c_str());
			TextRender()->TextColor(PreviousColor);
		}
		if(!Line.m_vGameChatReactions.empty())
		{
			float ReactionX = x + RealMsgPaddingX / 2.0f;
			const float ReactionY = y + Line.m_aYOffset[OffsetType] - ReactionHeight + 1.0f;
			for(auto It = Line.m_vGameChatReactions.begin(); It != Line.m_vGameChatReactions.end(); ++It)
			{
				char aCount[12];
				str_format(aCount, sizeof(aCount), "%d", It->second);
				const float CountW = TextRender()->TextWidth(FontSize() * 0.72f, aCount);
				GameClient()->m_Menus.DrawEmojiIcon({ReactionX, ReactionY, 8.0f, 8.0f}, It->first.c_str(), Blend);
				ReactionX += 9.0f;
				const ColorRGBA PreviousColor = TextRender()->DefaultTextColor();
				TextRender()->TextColor(ReivStyle::MUTED.WithMultipliedAlpha(Blend));
				TextRender()->Text(ReactionX, ReactionY, FontSize() * 0.72f, aCount);
				TextRender()->TextColor(PreviousColor);
				ReactionX += CountW + 5.0f;
			}
		}
	}
	if(m_Mode != MODE_NONE && !GameClient()->m_Menus.IsActive())
	{
		Ui()->MapScreen();
		Ui()->RenderPopupMenus();
	}
	Graphics()->MapScreen(OriginalScreen);
}

void CChat::EnsureCoherentFontSize() const
{
	// Adjust font size based on width
	if(g_Config.m_ClChatWidth / (float)g_Config.m_ClChatFontSize >= CHAT_FONTSIZE_WIDTH_RATIO)
		return;

	// We want to keep a ration between font size and font width so that we don't have a weird rendering
	g_Config.m_ClChatFontSize = g_Config.m_ClChatWidth / CHAT_FONTSIZE_WIDTH_RATIO;
}

void CChat::EnsureCoherentWidth() const
{
	// Adjust width based on font size
	if(g_Config.m_ClChatWidth / (float)g_Config.m_ClChatFontSize >= CHAT_FONTSIZE_WIDTH_RATIO)
		return;

	// We want to keep a ration between font size and font width so that we don't have a weird rendering
	g_Config.m_ClChatWidth = CHAT_FONTSIZE_WIDTH_RATIO * g_Config.m_ClChatFontSize;
}

// ----- send functions -----

void CChat::SendChat(int Team, const char *pLine)
{
	if(m_GameChatReplySequence && Team == 0 && m_GameChatReplyName.size() && str_startswith(pLine, (m_GameChatReplyName + ": ").c_str()) &&
		str_utf8_skip_whitespaces(pLine + m_GameChatReplyName.size() + 2)[0])
	{
		m_GameChatAwaitingEchoTargetSequence = m_GameChatReplySequence;
		m_GameChatPendingLine = pLine;
		m_GameChatPendingReplyUntil = time_get() + 8 * time_freq();
		m_GameChatReplySequence = 0;
		SendChatNow(Team, pLine);
		return;
	}
	const char *pText = str_utf8_skip_whitespaces(pLine);
	const char *pBody = *pText == '/' ? WhisperBody(pLine) : pText;
	if(g_Config.m_ClReivChatTranslateOutgoing && pBody && *pBody && Client()->State() == IClient::STATE_ONLINE)
	{
		if(!RequestTranslation(m_OutgoingTranslations, pLine, CLIENT_MSG, Team, g_Config.m_ClReivChatOutgoingLanguage))
			SendChatNow(Team, pLine);
		return;
	}
	SendChatNow(Team, pLine);
}

void CChat::SendChatNow(int Team, const char *pLine)
{
	// don't send empty messages
	if(*str_utf8_skip_whitespaces(pLine) == '\0')
		return;

	m_LastChatSend = time();

	const char *pText = str_utf8_skip_whitespaces(pLine);
	bool Count = *pText != '/';
	const char *pWhisper = str_startswith(pText, "/w ");
	if(!pWhisper)
		pWhisper = str_startswith(pText, "/whisper ");
	if(pWhisper)
	{
		const char *pRecipient = str_utf8_skip_whitespaces(pWhisper);
		const bool Quoted = *pRecipient == '"';
		const char *pEnd = Quoted ? str_find(pRecipient + 1, "\"") : str_find(pRecipient, " ");
		Count = pEnd && pEnd > pRecipient + Quoted && (!Quoted || pEnd[1] == ' ') && *str_utf8_skip_whitespaces(pEnd + 1);
	}
	if(Count && Client()->State() == IClient::STATE_ONLINE)
		GameClient()->m_LocalProfile.RecordChatMessage();

	if(GameClient()->Client()->IsSixup())
	{
		protocol7::CNetMsg_Cl_Say Msg7;
		Msg7.m_Mode = Team == 1 ? protocol7::CHAT_TEAM : protocol7::CHAT_ALL;
		Msg7.m_Target = -1;
		if(const char *pBody = WhisperBody(pLine))
		{
			const char *pRecipient = pWhisper ? str_utf8_skip_whitespaces(pWhisper) : nullptr;
			if(pRecipient)
			{
				std::string_view Recipient(pRecipient, pBody - pRecipient);
				while(!Recipient.empty() && Recipient.back() == ' ')
					Recipient.remove_suffix(1);
				if(Recipient.size() >= 2 && Recipient.front() == '"' && Recipient.back() == '"')
				{
					Recipient.remove_prefix(1);
					Recipient.remove_suffix(1);
				}
				for(int Id = 0; Id < MAX_CLIENTS; ++Id)
					if(GameClient()->m_aClients[Id].m_Active && Recipient == GameClient()->m_aClients[Id].m_aName)
					{
						Msg7.m_Mode = protocol7::CHAT_WHISPER;
						Msg7.m_Target = Id;
						Msg7.m_pMessage = pBody;
						Client()->SendPackMsgActive(&Msg7, MSGFLAG_VITAL, true);
						return;
					}
				Echo(Localize("Whisper recipient not found"));
				return;
			}
		}
		Msg7.m_pMessage = pLine;
		Client()->SendPackMsgActive(&Msg7, MSGFLAG_VITAL, true);
		return;
	}

	// send chat message
	CNetMsg_Cl_Say Msg;
	Msg.m_Team = Team;
	Msg.m_pMessage = pLine;
	Client()->SendPackMsgActive(&Msg, MSGFLAG_VITAL);
}

void CChat::SendChatQueued(const char *pLine)
{
	if(!pLine || str_length(pLine) < 1)
		return;

	bool AddEntry = false;

	if(m_OutgoingTranslations.empty() && m_LastChatSend + time_freq() < time())
	{
		SendChat(m_Mode == MODE_ALL ? 0 : 1, pLine);
		AddEntry = true;
	}
	else if(m_PendingChatCounter < 3)
	{
		++m_PendingChatCounter;
		AddEntry = true;
	}

	if(AddEntry)
	{
		const int Length = str_length(pLine);
		CHistoryEntry *pEntry = m_History.Allocate(sizeof(CHistoryEntry) + Length);
		pEntry->m_Team = m_Mode == MODE_ALL ? 0 : 1;
		pEntry->m_GameChatReplyTargetSequence = pEntry->m_Team == 0 ? m_GameChatReplySequence : 0;
		str_copy(pEntry->m_aText, pLine, Length + 1);
	}
}
