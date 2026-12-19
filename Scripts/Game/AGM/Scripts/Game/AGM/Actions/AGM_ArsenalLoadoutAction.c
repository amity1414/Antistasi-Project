//------------------------------------------------------------------------------------------------
//! Interaction mode for an arsenal crate loadout action
enum EAGMArsenalActionMode
{
	SAVE_LOADOUT,
	EQUIP_SAVED_LOADOUT
}

//------------------------------------------------------------------------------------------------
//! User action attached to an arsenal crate to save or equip a player's custom loadout
class AGM_ArsenalLoadoutAction : ScriptedUserAction
{
	[Attribute("0", UIWidgets.ComboBox, "Action mode", "", ParamEnumArray.FromEnum(EAGMArsenalActionMode))]
	protected EAGMArsenalActionMode m_eActionMode;

	[Attribute("CustomKit", UIWidgets.EditBox, "Default label stored with saved loadout")]
	protected string m_sDefaultLoadoutName;

	[Attribute("0", UIWidgets.EditBox, "Optional currency cost to equip saved loadout (0 = free)")]
	protected int m_iEquipCost;

	//------------------------------------------------------------------------------------------------
	override bool CanBeShownScript(IEntity user)
	{
		if (!user)
			return false;

		return GetGame().GetPlayerManager().GetPlayerIdFromControlledEntity(user) > 0;
	}

	//------------------------------------------------------------------------------------------------
	override bool CanBePerformedScript(IEntity user)
	{
		if (!user)
			return false;

		int playerId = GetGame().GetPlayerManager().GetPlayerIdFromControlledEntity(user);
		if (playerId <= 0)
			return false;

		// Funds are replicated, so this check is valid on clients too.
		// The server re-checks authoritatively in PerformAction.
		if (m_eActionMode == EAGMArsenalActionMode.EQUIP_SAVED_LOADOUT && m_iEquipCost > 0)
		{
			AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
			if (!gm || gm.GetFunds() < m_iEquipCost)
				return false;
		}

		return true;
	}

	//------------------------------------------------------------------------------------------------
	override void PerformAction(IEntity pOwnerEntity, IEntity pUserEntity)
	{
		// Only run persistence/inventory mutations on the server/authority
		if (!Replication.IsServer() || !pUserEntity)
			return;

		int playerId = GetGame().GetPlayerManager().GetPlayerIdFromControlledEntity(pUserEntity);
		if (playerId <= 0)
			return;

		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (!gm)
			return;

		if (m_eActionMode == EAGMArsenalActionMode.SAVE_LOADOUT)
		{
			array<string> itemPrefabs = CollectCharacterItemPrefabs(pUserEntity);
			if (itemPrefabs.IsEmpty())
			{
				Print(string.Format("[GuerrillaMod] Player %1 has no items to save.", playerId), LogLevel.WARNING);
				return;
			}

			bool saved = gm.SavePlayerLoadout(playerId, m_sDefaultLoadoutName, itemPrefabs);
			if (saved)
				Print(string.Format("[GuerrillaMod] Saved loadout '%1' (%2 items) for player %3", m_sDefaultLoadoutName, itemPrefabs.Count(), playerId));
			else
				Print(string.Format("[GuerrillaMod] Failed to save loadout for player %1", playerId), LogLevel.ERROR);

			return;
		}

		// EQUIP_SAVED_LOADOUT: verify a loadout exists before charging anything
		if (!gm.HasPlayerLoadout(playerId))
		{
			Print(string.Format("[GuerrillaMod] Player %1 has no saved loadout to equip.", playerId), LogLevel.WARNING);
			return;
		}

		if (m_iEquipCost > 0 && !gm.SpendFunds(m_iEquipCost))
		{
			Print(string.Format("[GuerrillaMod] Player %1 could not afford equip cost (%2).", playerId, m_iEquipCost), LogLevel.WARNING);
			return;
		}

		bool applied = gm.ApplySavedLoadoutToPlayer(playerId);
		if (!applied && m_iEquipCost > 0)
		{
			// Refund if the loadout could not be applied
			gm.AddFunds(m_iEquipCost);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected array<string> CollectCharacterItemPrefabs(IEntity character)
	{
		array<string> prefabs = {};
		SCR_InventoryStorageManagerComponent inv = SCR_InventoryStorageManagerComponent.Cast(character.FindComponent(SCR_InventoryStorageManagerComponent));
		if (!inv)
			return prefabs;

		array<IEntity> items = {};
		inv.GetItems(items);

		foreach (IEntity item : items)
		{
			if (!item)
				continue;

			EntityPrefabData prefabData = item.GetPrefabData();
			if (!prefabData)
				continue;

			ResourceName prefabName = prefabData.GetPrefabName();
			if (!prefabName.IsEmpty())
				prefabs.Insert(prefabName);
		}

		return prefabs;
	}

	//------------------------------------------------------------------------------------------------
	override bool GetActionNameScript(out string outName)
	{
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		string symbol = "$";
		if (gm && !gm.GetCurrencySymbol().IsEmpty())
			symbol = gm.GetCurrencySymbol();

		if (m_eActionMode == EAGMArsenalActionMode.SAVE_LOADOUT)
		{
			outName = string.Format("Save Custom Loadout (%1)", m_sDefaultLoadoutName);
			return true;
		}

		if (m_iEquipCost > 0)
			outName = string.Format("Equip Saved Loadout (%1%2)", symbol, m_iEquipCost);
		else
			outName = "Equip Saved Loadout";

		return true;
	}

	//------------------------------------------------------------------------------------------------
	override bool HasLocalEffectOnlyScript()
	{
		return false;
	}
}
