#ifndef GAME_CLIENT_REIV_WAR_H
#define GAME_CLIENT_REIV_WAR_H

#include <base/color.h>
#include <base/fs.h>
#include <base/io.h>
#include <base/str.h>

#include <engine/shared/config.h>
#include <engine/storage.h>

#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace ReivWar
{
	inline constexpr const char *FILE_NAME = "rise-war-list.txt";

	inline std::string Read(IStorage *pStorage, const char *pPath, int Type)
	{
		IOHANDLE File = pStorage->OpenFile(pPath, IOFLAG_READ, Type);
		if(!File)
			return {};
		const int64_t Size = io_length(File);
		std::string Data(Size > 0 && Size <= 1024 * 1024 ? Size : 0, '\0');
		if(!Data.empty() && io_read(File, Data.data(), Data.size()) != Data.size())
			Data.clear();
		io_close(File);
		return Data;
	}

	struct CListState
	{
		std::string m_Data;
		uint64_t m_Revision;
	};

	// Save is the only writer; consumers use the revision instead of
	// comparing the complete list every time they look up a player.
	inline CListState &ListState(IStorage *pStorage)
	{
		static CListState s_State{[pStorage] {
			std::string Loaded = Read(pStorage, FILE_NAME, IStorage::TYPE_SAVE);
			if(Loaded.starts_with("# Rise war list\n"))
				return Loaded;
			if(g_Config.m_ClReivWarList[0])
				return std::string(g_Config.m_ClReivWarList);
			char aDirectory[IO_MAX_PATH_LENGTH];
			std::vector<std::string> Paths;
			if(g_Config.m_ClReivWarImport[0])
				Paths.emplace_back(g_Config.m_ClReivWarImport);
			Paths.emplace_back("tclient_warlist.cfg");
			Paths.emplace_back("TClient/tclient_warlist.cfg");
			for(const char *pName : {"TClient", "TaterClient", "DDNet", "Teeworlds"})
				if(!fs_storage_path(pName, aDirectory, sizeof(aDirectory)))
				{
					Paths.push_back(std::string(aDirectory) + "/tclient_warlist.cfg");
					Paths.push_back(std::string(aDirectory) + "/settings.cfg");
				}
			Paths.emplace_back("TClient/settings.cfg");
			Paths.emplace_back("settings.cfg");
			for(const auto &Path : Paths)
			{
				Loaded = Read(pStorage, Path.c_str(), IStorage::TYPE_ALL_OR_ABSOLUTE);
				if(Loaded.find("add_war_entry ") != std::string::npos || Loaded.find("update_war_group ") != std::string::npos)
					return Loaded;
			}
			return std::string{};
		}(), 1};
		return s_State;
	}

	inline const std::string &Data(IStorage *pStorage)
	{
		return ListState(pStorage).m_Data;
	}

	inline bool Save(IStorage *pStorage, const std::string &Text)
	{
		const char *pTemp = "rise-war-list.txt.tmp";
		IOHANDLE File = pStorage->OpenFile(pTemp, IOFLAG_WRITE, IStorage::TYPE_SAVE);
		if(!File)
			return false;
		std::string Contents = "# Rise war list\n" + Text;
		const bool Written = Contents.size() <= 1024 * 1024 && io_write(File, Contents.data(), Contents.size()) == Contents.size() && io_sync(File) == 0;
		const bool Closed = io_close(File) == 0;
		if(!Written || !Closed || !pStorage->RenameFile(pTemp, FILE_NAME, IStorage::TYPE_SAVE))
			return false;
		auto &State = ListState(pStorage);
		State.m_Data = std::move(Contents);
		++State.m_Revision;
		return true;
	}

	inline void Initialize(IStorage *pStorage)
	{
		const auto &Loaded = Data(pStorage);
		if(Loaded.empty() || Loaded.starts_with("# Rise war list\n"))
			return;
		std::string Entries;
		std::istringstream Lines(Loaded);
		std::string Line;
		while(std::getline(Lines, Line))
		{
			if(!Line.empty() && Line.back() == '\r')
				Line.pop_back();
			if(Line.starts_with("add_war_entry ") || Line.starts_with("update_war_group "))
				Entries += Line + '\n';
		}
		if(!Entries.empty())
			Save(pStorage, Entries);
	}

	std::optional<ColorRGBA> Color(IStorage *pStorage, const char *pName, const char *pClan);
}

#endif
