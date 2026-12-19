//------------------------------------------------------------------------------------------------
//! Runtime record of one player's saved loadout (plain class, serialized manually)
class AGM_PlayerLoadoutEntry
{
	string m_sPlayerId;
	string m_sLoadoutName;
	ref array<string> m_aItemPrefabs = {};
}

//------------------------------------------------------------------------------------------------
//! Core GameMode component tracking campaign state, currency, auto-save, and loadouts
[EntityEditorProps(category: "GameScripted/GameMode", description: "Guerrilla campaign game mode")]
class AGM_GuerrillaGameModeClass : SCR_BaseGameModeClass
{
}

class AGM_GuerrillaGameMode : SCR_BaseGameMode
{
}
{
	protected static const string ITEM_SEPARATOR = "|";
	protected static const string SLOT_NAME_ALLOWED = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";

	[Attribute("1", UIWidgets.Slider, "Starting War Level (1-10)", "1 10 1")]
	[RplProp()]
	protected int m_iWarLevel;

	[Attribute("10", UIWidgets.EditBox, "Starting Human Resources (HR)")]
	[RplProp()]
	protected int m_iHumanResources;

	[Attribute("500", UIWidgets.EditBox, "Starting Rebel Funds")]
	[RplProp()]
	protected int m_iFunds;

	[Attribute("Credits", UIWidgets.EditBox, "Display name for currency")]
	[RplProp()]
	protected string m_sCurrencyName;

	[Attribute("$", UIWidgets.EditBox, "Short symbol for currency")]
	[RplProp()]
	protected string m_sCurrencySymbol;

	[Attribute("250", UIWidgets.EditBox, "Funds awarded when rebels capture a zone")]
	protected int m_iCaptureRewardFunds;

	[Attribute("5", UIWidgets.EditBox, "HR awarded when rebels capture a zone")]
	protected int m_iCaptureRewardHR;

	[Attribute("100", UIWidgets.Slider, "HR gained from captures, in percent (10 = harsh, 100 = normal)", "0 200 5")]
	protected int m_iHRGainPercent;

	[Attribute("1", UIWidgets.CheckBox, "End the game on victory / loss conditions")]
	protected bool m_bEnableEndConditions;

	[Attribute("FIA", UIWidgets.EditBox, "Rebel faction key (used for the end-game result)")]
	protected string m_sRebelFactionKey;

	[Attribute("25", UIWidgets.EditBox, "Loss happens when HR is 0 and funds are at or below this")]
	protected int m_iLossFundsThreshold;

	[Attribute("0", UIWidgets.CheckBox, "Fog of war: zones stay hidden until scouted")]
	protected bool m_bFogOfWar;

	[Attribute("1", UIWidgets.CheckBox, "Auto-save campaign when a zone changes ownership")]
	protected bool m_bAutoSaveOnCapture;

	[Attribute("1", UIWidgets.CheckBox, "Load saved campaign shortly after startup")]
	protected bool m_bLoadOnStartup;

	[Attribute("1500", UIWidgets.EditBox, "Startup load delay in ms (lets zones register)")]
	protected int m_iStartupLoadDelayMs;

	[Attribute("0", UIWidgets.CheckBox, "Automatically equip a player's saved loadout when they spawn")]
	protected bool m_bAutoEquipOnSpawn;

	[Attribute("agm_campaign_save.json", UIWidgets.EditBox, "Campaign save file inside $profile:")]
	protected string m_sDefaultSaveFile;

	[Attribute("agm_player_loadouts.json", UIWidgets.EditBox, "Loadout save file inside $profile:")]
	protected string m_sLoadoutsSaveFile;

	protected float m_fHRRemainder;
	protected bool m_bGameEnded;

	protected ref array<AGM_ZoneController> m_aRegisteredZones = {};
	protected ref map<string, ref AGM_PlayerLoadoutEntry> m_mSavedLoadouts = new map<string, ref AGM_PlayerLoadoutEntry>();

	//------------------------------------------------------------------------------------------------
	static AGM_GuerrillaGameMode GetGuerrillaInstance()
	{
		return AGM_GuerrillaGameMode.Cast(GetGame().GetGameMode());
	}

	//------------------------------------------------------------------------------------------------
	//! True on the server (or in singleplayer), where state may be changed
	protected bool IsAuthority()
	{
		return Replication.IsServer();
	}

	//------------------------------------------------------------------------------------------------
	override void EOnInit(IEntity owner)
	{
		super.EOnInit(owner);

		if (!GetGame().InPlayMode() || !IsAuthority())
			return;

		LoadAllPlayerLoadouts();

		if (m_bLoadOnStartup)
		{
			int delay = Math.Max(250, m_iStartupLoadDelayMs);
			GetGame().GetCallqueue().CallLater(DelayedStartupLoad, delay, false);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void DelayedStartupLoad()
	{
		LoadCampaignState();
	}

	//------------------------------------------------------------------------------------------------
	override void OnPlayerSpawned(int playerId, IEntity controlledEntity)
	{
		super.OnPlayerSpawned(playerId, controlledEntity);

		if (!IsAuthority() || !m_bAutoEquipOnSpawn)
			return;

		if (!HasPlayerLoadout(playerId))
			return;

		// Small delay so the character's default inventory has finished initializing
		GetGame().GetCallqueue().CallLater(DelayedApplyLoadout, 1500, false, playerId);
	}

	//------------------------------------------------------------------------------------------------
	protected void DelayedApplyLoadout(int playerId)
	{
		ApplySavedLoadoutToPlayer(playerId);
	}

	//------------------------------------------------------------------------------------------------
	protected string SanitizeSlotName(string slotName)
	{
		string clean = "";
		for (int i = 0; i < slotName.Length(); i++)
		{
			string c = slotName.Get(i);
			if (SLOT_NAME_ALLOWED.Contains(c))
				clean += c;
		}
		return clean;
	}

	//------------------------------------------------------------------------------------------------
	protected string BuildSavePath(string slotName)
	{
		string fileName = m_sDefaultSaveFile;
		if (fileName.IsEmpty())
			fileName = "agm_campaign_save.json";

		string slot = SanitizeSlotName(slotName);
		if (!slot.IsEmpty() && slot != "default")
			fileName = string.Format("agm_save_%1.json", slot);

		return string.Format("$profile:%1", fileName);
	}

	//------------------------------------------------------------------------------------------------
	protected string BuildLoadoutsPath()
	{
		string fileName = m_sLoadoutsSaveFile;
		if (fileName.IsEmpty())
			fileName = "agm_player_loadouts.json";

		return string.Format("$profile:%1", fileName);
	}

	//------------------------------------------------------------------------------------------------
	void SetCurrencyConfig(string currencyName, string currencySymbol, int captureRewardFunds, int captureRewardHR)
	{
		if (!IsAuthority())
			return;

		if (!currencyName.IsEmpty())
			m_sCurrencyName = currencyName;

		m_sCurrencySymbol = currencySymbol;
		m_iCaptureRewardFunds = Math.Max(0, captureRewardFunds);
		m_iCaptureRewardHR = Math.Max(0, captureRewardHR);
		Replication.BumpMe();
		Print(string.Format("[GuerrillaMod] Currency set to %1 (%2), capture reward=%3, HR=%4", m_sCurrencyName, m_sCurrencySymbol, m_iCaptureRewardFunds, m_iCaptureRewardHR));
	}

	//------------------------------------------------------------------------------------------------
	bool SpendFunds(int cost)
	{
		if (!IsAuthority() || cost < 0)
			return false;

		if (m_iFunds < cost)
			return false;

		m_iFunds -= cost;
		Replication.BumpMe();
		Print(string.Format("[GuerrillaMod] Spent %1%2 (Remaining: %1%3)", m_sCurrencySymbol, cost, m_iFunds));
		CheckEndConditions();
		return true;
	}

	//------------------------------------------------------------------------------------------------
	void OnZoneOwnershipChanged(AGM_ZoneController zone, bool ownedByRebels)
	{
		if (!IsAuthority())
			return;

		if (ownedByRebels)
		{
			AddFunds(m_iCaptureRewardFunds);
			AddHR(ScaleHRGain(m_iCaptureRewardHR));
			CheckWarLevelEscalation();
		}

		if (m_bAutoSaveOnCapture)
			SaveCampaignState();

		CheckEndConditions();
	}

	//------------------------------------------------------------------------------------------------
	bool SaveCampaignState(string slotName = "default")
	{
		if (!IsAuthority())
			return false;

		array<string> zoneNames = {};
		array<bool> zoneOwned = {};
		array<bool> zoneDiscovered = {};

		foreach (AGM_ZoneController zone : m_aRegisteredZones)
		{
			if (!zone)
				continue;

			zoneNames.Insert(zone.GetZoneName());
			zoneOwned.Insert(zone.IsOwnedByRebels());
			zoneDiscovered.Insert(zone.IsDiscoveredRaw());
		}

		SCR_JsonSaveContext ctx = new SCR_JsonSaveContext();
		ctx.WriteValue("warLevel", m_iWarLevel);
		ctx.WriteValue("humanResources", m_iHumanResources);
		ctx.WriteValue("funds", m_iFunds);
		ctx.WriteValue("currencyName", m_sCurrencyName);
		ctx.WriteValue("currencySymbol", m_sCurrencySymbol);
		ctx.WriteValue("zoneNames", zoneNames);
		ctx.WriteValue("zoneOwned", zoneOwned);
		ctx.WriteValue("zoneDiscovered", zoneDiscovered);

		string path = BuildSavePath(slotName);
		bool ok = ctx.SaveToFile(path);
		if (ok)
			Print(string.Format("[GuerrillaMod] Saved campaign state to %1", path));
		else
			Print(string.Format("[GuerrillaMod] Failed writing save file: %1", path), LogLevel.ERROR);

		return ok;
	}

	//------------------------------------------------------------------------------------------------
	bool LoadCampaignState(string slotName = "default")
	{
		if (!IsAuthority())
			return false;

		string path = BuildSavePath(slotName);
		if (!FileIO.FileExists(path))
		{
			Print(string.Format("[GuerrillaMod] No save file found at %1", path), LogLevel.WARNING);
			return false;
		}

		SCR_JsonLoadContext ctx = new SCR_JsonLoadContext();
		if (!ctx.LoadFromFile(path))
		{
			Print(string.Format("[GuerrillaMod] Failed reading save file: %1", path), LogLevel.ERROR);
			return false;
		}

		int warLevel = m_iWarLevel;
		int humanResources = m_iHumanResources;
		int funds = m_iFunds;
		string currencyName;
		string currencySymbol;
		array<string> zoneNames = {};
		array<bool> zoneOwned = {};
		array<bool> zoneDiscovered = {};

		ctx.ReadValue("warLevel", warLevel);
		ctx.ReadValue("humanResources", humanResources);
		ctx.ReadValue("funds", funds);
		ctx.ReadValue("currencyName", currencyName);
		ctx.ReadValue("currencySymbol", currencySymbol);
		ctx.ReadValue("zoneNames", zoneNames);
		ctx.ReadValue("zoneOwned", zoneOwned);
		ctx.ReadValue("zoneDiscovered", zoneDiscovered);

		m_iWarLevel = Math.ClampInt(warLevel, 1, 10);
		m_iHumanResources = Math.Max(0, humanResources);
		m_iFunds = Math.Max(0, funds);

		if (!currencyName.IsEmpty())
			m_sCurrencyName = currencyName;

		if (!currencySymbol.IsEmpty())
			m_sCurrencySymbol = currencySymbol;

		Replication.BumpMe();

		map<string, bool> savedOwnership = new map<string, bool>();
		map<string, bool> savedDiscovered = new map<string, bool>();
		int count = Math.Min(zoneNames.Count(), zoneOwned.Count());
		for (int i = 0; i < count; i++)
		{
			if (zoneNames[i].IsEmpty())
				continue;

			savedOwnership.Set(zoneNames[i], zoneOwned[i]);
			if (i < zoneDiscovered.Count())
				savedDiscovered.Set(zoneNames[i], zoneDiscovered[i]);
		}

		foreach (AGM_ZoneController zone : m_aRegisteredZones)
		{
			if (!zone)
				continue;

			bool owned = false;
			if (savedOwnership.Find(zone.GetZoneName(), owned))
				zone.ApplySavedOwnership(owned);

			bool discovered = false;
			if (savedDiscovered.Find(zone.GetZoneName(), discovered))
				zone.ApplySavedDiscovered(discovered);
		}

		Print(string.Format("[GuerrillaMod] Loaded campaign (WarLevel=%1, HR=%2, Funds=%3%4, zones restored=%5)", m_iWarLevel, m_iHumanResources, m_sCurrencySymbol, m_iFunds, count));
		return true;
	}

	//------------------------------------------------------------------------------------------------
	bool HasPlayerLoadout(int playerId)
	{
		return m_mSavedLoadouts.Contains(ResolvePlayerKey(playerId));
	}

	//------------------------------------------------------------------------------------------------
	//! Save or overwrite a player's custom loadout item list (prefabs) and persist to JSON
	bool SavePlayerLoadout(int playerId, string loadoutName, array<string> itemPrefabs)
	{
		if (!IsAuthority() || !itemPrefabs)
			return false;

		string playerKey = ResolvePlayerKey(playerId);
		AGM_PlayerLoadoutEntry entry = new AGM_PlayerLoadoutEntry();
		entry.m_sPlayerId = playerKey;
		entry.m_sLoadoutName = loadoutName;

		foreach (string prefab : itemPrefabs)
		{
			if (!prefab.IsEmpty())
				entry.m_aItemPrefabs.Insert(prefab);
		}

		m_mSavedLoadouts.Set(playerKey, entry);
		return SaveAllPlayerLoadouts();
	}

	//------------------------------------------------------------------------------------------------
	//! Retrieve a saved player loadout's prefab list (returns true if found)
	bool GetPlayerLoadout(int playerId, out string loadoutName, out array<string> outItemPrefabs)
	{
		outItemPrefabs = {};
		loadoutName = "";

		string playerKey = ResolvePlayerKey(playerId);
		AGM_PlayerLoadoutEntry entry;
		if (!m_mSavedLoadouts.Find(playerKey, entry) || !entry)
			return false;

		loadoutName = entry.m_sLoadoutName;
		foreach (string prefab : entry.m_aItemPrefabs)
			outItemPrefabs.Insert(prefab);

		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! Replace the player's current inventory with their saved loadout
	bool ApplySavedLoadoutToPlayer(int playerId)
	{
		if (!IsAuthority())
			return false;

		string loadoutName;
		array<string> prefabs = {};
		if (!GetPlayerLoadout(playerId, loadoutName, prefabs))
			return false;

		IEntity character = GetGame().GetPlayerManager().GetPlayerControlledEntity(playerId);
		if (!character)
			return false;

		SCR_InventoryStorageManagerComponent inv = SCR_InventoryStorageManagerComponent.Cast(character.FindComponent(SCR_InventoryStorageManagerComponent));
		if (!inv)
			return false;

		// Clear current gear first so repeated equips can't duplicate items
		array<IEntity> existing = {};
		inv.GetItems(existing);
		foreach (IEntity old : existing)
		{
			if (old)
				SCR_EntityHelper.DeleteEntityAndChildren(old);
		}

		int added = 0;
		foreach (string prefabPath : prefabs)
		{
			if (inv.TrySpawnPrefabToStorage(prefabPath))
				added++;
		}

		Print(string.Format("[GuerrillaMod] Applied loadout '%1' (%2/%3 items) to player %4", loadoutName, added, prefabs.Count(), playerId));
		return added > 0;
	}

	//------------------------------------------------------------------------------------------------
	protected string ResolvePlayerKey(int playerId)
	{
		BackendApi backend = GetGame().GetBackendApi();
		if (backend)
		{
			string guid = backend.GetPlayerIdentityId(playerId);
			if (!guid.IsEmpty())
				return guid;
		}

		string playerName = GetGame().GetPlayerManager().GetPlayerName(playerId);
		if (!playerName.IsEmpty())
			return playerName;

		return string.Format("player_%1", playerId);
	}

	//------------------------------------------------------------------------------------------------
	bool SaveAllPlayerLoadouts()
	{
		if (!IsAuthority())
			return false;

		array<string> playerIds = {};
		array<string> loadoutNames = {};
		array<string> itemLists = {};

		for (int i = 0; i < m_mSavedLoadouts.Count(); i++)
		{
			AGM_PlayerLoadoutEntry entry = m_mSavedLoadouts.GetElement(i);
			if (!entry)
				continue;

			string joined = "";
			foreach (string prefab : entry.m_aItemPrefabs)
			{
				if (!joined.IsEmpty())
					joined += ITEM_SEPARATOR;
				joined += prefab;
			}

			playerIds.Insert(entry.m_sPlayerId);
			loadoutNames.Insert(entry.m_sLoadoutName);
			itemLists.Insert(joined);
		}

		SCR_JsonSaveContext ctx = new SCR_JsonSaveContext();
		ctx.WriteValue("playerIds", playerIds);
		ctx.WriteValue("loadoutNames", loadoutNames);
		ctx.WriteValue("itemLists", itemLists);

		bool ok = ctx.SaveToFile(BuildLoadoutsPath());
		if (!ok)
			Print("[GuerrillaMod] Failed writing player loadouts file", LogLevel.ERROR);

		return ok;
	}

	//------------------------------------------------------------------------------------------------
	bool LoadAllPlayerLoadouts()
	{
		if (!IsAuthority())
			return false;

		string path = BuildLoadoutsPath();
		if (!FileIO.FileExists(path))
			return false;

		SCR_JsonLoadContext ctx = new SCR_JsonLoadContext();
		if (!ctx.LoadFromFile(path))
		{
			Print(string.Format("[GuerrillaMod] Failed reading loadouts file: %1", path), LogLevel.ERROR);
			return false;
		}

		array<string> playerIds = {};
		array<string> loadoutNames = {};
		array<string> itemLists = {};
		ctx.ReadValue("playerIds", playerIds);
		ctx.ReadValue("loadoutNames", loadoutNames);
		ctx.ReadValue("itemLists", itemLists);

		m_mSavedLoadouts.Clear();

		int count = Math.Min(playerIds.Count(), Math.Min(loadoutNames.Count(), itemLists.Count()));
		for (int i = 0; i < count; i++)
		{
			if (playerIds[i].IsEmpty())
				continue;

			AGM_PlayerLoadoutEntry entry = new AGM_PlayerLoadoutEntry();
			entry.m_sPlayerId = playerIds[i];
			entry.m_sLoadoutName = loadoutNames[i];

			array<string> parts = {};
			itemLists[i].Split(ITEM_SEPARATOR, parts, true);
			foreach (string part : parts)
				entry.m_aItemPrefabs.Insert(part);

			m_mSavedLoadouts.Set(entry.m_sPlayerId, entry);
		}

		Print(string.Format("[GuerrillaMod] Loaded %1 saved player loadouts.", m_mSavedLoadouts.Count()));
		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! Applies the HR gain percentage. Fractions carry over so low percentages still pay out eventually.
	int ScaleHRGain(int baseAmount)
	{
		m_fHRRemainder += baseAmount * (m_iHRGainPercent / 100.0);
		int whole = Math.Floor(m_fHRRemainder);
		m_fHRRemainder -= whole;
		return whole;
	}

	//------------------------------------------------------------------------------------------------
	bool SpendHR(int amount)
	{
		if (!IsAuthority() || amount < 0)
			return false;

		if (m_iHumanResources < amount)
			return false;

		m_iHumanResources -= amount;
		Replication.BumpMe();
		Print(string.Format("[GuerrillaMod] Spent %1 HR (Remaining: %2)", amount, m_iHumanResources));
		CheckEndConditions();
		return true;
	}

	//------------------------------------------------------------------------------------------------
	bool IsFogOfWar() { return m_bFogOfWar; }

	//------------------------------------------------------------------------------------------------
	//! Victory: rebels own every registered zone. Loss: no HR left and funds exhausted.
	void CheckEndConditions()
	{
		if (!IsAuthority() || !m_bEnableEndConditions || m_bGameEnded)
			return;

		int total = 0;
		int rebelOwned = 0;
		foreach (AGM_ZoneController zone : m_aRegisteredZones)
		{
			if (!zone)
				continue;

			total++;
			if (zone.IsOwnedByRebels())
				rebelOwned++;
		}

		if (total > 0 && rebelOwned == total)
		{
			EndCampaign(true);
			return;
		}

		if (m_iHumanResources <= 0 && m_iFunds <= m_iLossFundsThreshold)
			EndCampaign(false);
	}

	//------------------------------------------------------------------------------------------------
	protected void EndCampaign(bool victory)
	{
		m_bGameEnded = true;

		int factionId = -1;
		FactionManager factionMgr = GetGame().GetFactionManager();
		if (factionMgr)
		{
			Faction rebels = factionMgr.GetFactionByKey(m_sRebelFactionKey);
			if (rebels)
				factionId = factionMgr.GetFactionIndex(rebels);
		}

		EGameOverTypes gameOverType = EGameOverTypes.EDITOR_FACTION_DEFEAT;
		if (victory)
			gameOverType = EGameOverTypes.EDITOR_FACTION_VICTORY;

		Print(string.Format("[GuerrillaMod] Campaign ended. Victory=%1", victory));
		EndGameMode(SCR_GameModeEndData.CreateSimple(gameOverType, -1, factionId));
	}

	//------------------------------------------------------------------------------------------------
	void RegisterZone(AGM_ZoneController zone)
	{
		if (!zone || m_aRegisteredZones.Contains(zone))
			return;

		foreach (AGM_ZoneController other : m_aRegisteredZones)
		{
			if (other && other.GetZoneName() == zone.GetZoneName())
				Print(string.Format("[GuerrillaMod] Duplicate zone name '%1' - saves will collide. Give each zone a unique name.", zone.GetZoneName()), LogLevel.WARNING);
		}

		m_aRegisteredZones.Insert(zone);
	}

	//------------------------------------------------------------------------------------------------
	void AddFunds(int amount)
	{
		if (!IsAuthority())
			return;

		m_iFunds = Math.Max(0, m_iFunds + amount);
		Replication.BumpMe();
		Print(string.Format("[GuerrillaMod] %1 updated: %2%3", m_sCurrencyName, m_sCurrencySymbol, m_iFunds));
	}

	//------------------------------------------------------------------------------------------------
	void AddHR(int amount)
	{
		if (!IsAuthority())
			return;

		m_iHumanResources = Math.Max(0, m_iHumanResources + amount);
		Replication.BumpMe();
		Print(string.Format("[GuerrillaMod] HR updated: %1", m_iHumanResources));
	}

	//------------------------------------------------------------------------------------------------
	void CheckWarLevelEscalation()
	{
		if (!IsAuthority())
			return;

		int rebelZones = 0;
		foreach (AGM_ZoneController zone : m_aRegisteredZones)
		{
			if (zone && zone.IsOwnedByRebels())
				rebelZones++;
		}

		int targetLevel = Math.ClampInt(1 + (rebelZones / 2), 1, 10);
		if (targetLevel > m_iWarLevel)
		{
			m_iWarLevel = targetLevel;
			Replication.BumpMe();
			Print(string.Format("[GuerrillaMod] War Level escalated to: %1", m_iWarLevel));
		}
	}

	//------------------------------------------------------------------------------------------------
	int GetWarLevel() { return m_iWarLevel; }
	int GetHR() { return m_iHumanResources; }
	int GetFunds() { return m_iFunds; }
	string GetCurrencyName() { return m_sCurrencyName; }
	string GetCurrencySymbol() { return m_sCurrencySymbol; }
}
