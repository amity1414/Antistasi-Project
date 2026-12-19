//------------------------------------------------------------------------------------------------
//! User action that sells one item for campaign funds.
//! Put one instance per item on a trader crate/NPC; the "catalog" is the list of actions you add.
class AGM_TraderAction : ScriptedUserAction
{
	[Attribute("", UIWidgets.ResourcePickerThumbnail, "Item prefab sold by this action", "et")]
	protected ResourceName m_sItemPrefab;

	[Attribute("Item", UIWidgets.EditBox, "Label shown in the action name")]
	protected string m_sItemLabel;

	[Attribute("100", UIWidgets.EditBox, "Price in funds")]
	protected int m_iPrice;

	[Attribute("1", UIWidgets.EditBox, "How many units one purchase gives")]
	protected int m_iQuantity;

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
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		return gm && gm.GetFunds() >= m_iPrice;
	}

	//------------------------------------------------------------------------------------------------
	override void PerformAction(IEntity pOwnerEntity, IEntity pUserEntity)
	{
		if (!Replication.IsServer() || !pUserEntity || m_sItemPrefab.IsEmpty())
			return;

		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (!gm)
			return;

		SCR_InventoryStorageManagerComponent inv = SCR_InventoryStorageManagerComponent.Cast(pUserEntity.FindComponent(SCR_InventoryStorageManagerComponent));
		if (!inv)
			return;

		if (!gm.SpendFunds(m_iPrice))
			return;

		int delivered = 0;
		int wanted = Math.Max(1, m_iQuantity);
		for (int i = 0; i < wanted; i++)
		{
			if (inv.TrySpawnPrefabToStorage(m_sItemPrefab))
				delivered++;
		}

		if (delivered == 0)
		{
			// Inventory full or spawn failed: refund
			gm.AddFunds(m_iPrice);
			Print(string.Format("[GuerrillaMod] Trader could not deliver '%1', refunded.", m_sItemLabel), LogLevel.WARNING);
			return;
		}

		// Partial delivery: refund the undelivered share
		if (delivered < wanted)
			gm.AddFunds(m_iPrice * (wanted - delivered) / wanted);

		Print(string.Format("[GuerrillaMod] Trader sold %1x %2", delivered, m_sItemLabel));
	}

	//------------------------------------------------------------------------------------------------
	override bool GetActionNameScript(out string outName)
	{
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		string symbol = "$";
		if (gm && !gm.GetCurrencySymbol().IsEmpty())
			symbol = gm.GetCurrencySymbol();

		if (m_iQuantity > 1)
			outName = string.Format("Buy %1x %2 (%3%4)", m_iQuantity, m_sItemLabel, symbol, m_iPrice);
		else
			outName = string.Format("Buy %1 (%2%3)", m_sItemLabel, symbol, m_iPrice);

		return true;
	}

	//------------------------------------------------------------------------------------------------
	override bool HasLocalEffectOnlyScript()
	{
		return false;
	}
}
