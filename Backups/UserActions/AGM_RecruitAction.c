//------------------------------------------------------------------------------------------------
//! User action that spends HR and funds to recruit an AI soldier into the player's group.
//! Add one instance per unit type to a recruitment flag/crate (e.g. Rifleman, Medic, AT).
class AGM_RecruitAction : ScriptedUserAction
{
	[Attribute("", UIWidgets.ResourcePickerThumbnail, "AI character prefab to recruit", "et")]
	protected ResourceName m_sRecruitPrefab;

	[Attribute("Rifleman", UIWidgets.EditBox, "Label shown in the action name")]
	protected string m_sUnitLabel;

	[Attribute("1", UIWidgets.EditBox, "Human Resources (HR) cost")]
	protected int m_iCostHR;

	[Attribute("100", UIWidgets.EditBox, "Funds cost")]
	protected int m_iCostFunds;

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
		if (!gm)
			return false;

		return gm.GetHR() >= m_iCostHR && gm.GetFunds() >= m_iCostFunds;
	}

	//------------------------------------------------------------------------------------------------
	override void PerformAction(IEntity pOwnerEntity, IEntity pUserEntity)
	{
		if (!Replication.IsServer() || !pUserEntity || m_sRecruitPrefab.IsEmpty())
			return;

		int playerId = GetGame().GetPlayerManager().GetPlayerIdFromControlledEntity(pUserEntity);
		if (playerId <= 0)
			return;

		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (!gm)
			return;

		// Pay funds first, then HR; refund funds if HR can't be paid
		if (!gm.SpendFunds(m_iCostFunds))
			return;

		if (!gm.SpendHR(m_iCostHR))
		{
			gm.AddFunds(m_iCostFunds);
			return;
		}

		IEntity recruit = SpawnRecruit(pUserEntity);
		if (!recruit)
		{
			// Spawn failed: give everything back
			gm.AddFunds(m_iCostFunds);
			gm.AddHR(m_iCostHR);
			Print("[GuerrillaMod] Recruit spawn failed, refunded.", LogLevel.ERROR);
			return;
		}

		// Give the AI a moment to finish initializing before joining the group
		GetGame().GetCallqueue().CallLater(JoinPlayerGroup, 500, false, playerId, recruit);
		Print(string.Format("[GuerrillaMod] Player %1 recruited %2", playerId, m_sUnitLabel));
	}

	//------------------------------------------------------------------------------------------------
	protected IEntity SpawnRecruit(IEntity user)
	{
		Resource res = Resource.Load(m_sRecruitPrefab);
		if (!res || !res.IsValid())
			return null;

		BaseWorld world = user.GetWorld();
		if (!world)
			return null;

		vector pos = user.GetOrigin() + user.GetTransformAxis(2) * 2.0;
		pos[1] = world.GetSurfaceY(pos[0], pos[2]);

		EntitySpawnParams spawnParams = new EntitySpawnParams();
		spawnParams.TransformMode = ETransformMode.WORLD;
		Math3D.MatrixIdentity4(spawnParams.Transform);
		spawnParams.Transform[3] = pos;

		return GetGame().SpawnEntityPrefab(res, world, spawnParams);
	}

	//------------------------------------------------------------------------------------------------
	protected void JoinPlayerGroup(int playerId, IEntity recruit)
	{
		if (!recruit)
			return;

		SCR_GroupsManagerComponent groups = SCR_GroupsManagerComponent.GetInstance();
		if (!groups)
			return;

		SCR_AIGroup group = groups.GetPlayerGroup(playerId);
		if (!group)
			return;

		group.AddAIEntityToGroup(recruit);
	}

	//------------------------------------------------------------------------------------------------
	override bool GetActionNameScript(out string outName)
	{
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		string symbol = "$";
		if (gm && !gm.GetCurrencySymbol().IsEmpty())
			symbol = gm.GetCurrencySymbol();

		outName = string.Format("Recruit %1 (%2 HR, %3%4)", m_sUnitLabel, m_iCostHR, symbol, m_iCostFunds);
		return true;
	}

	//------------------------------------------------------------------------------------------------
	override bool HasLocalEffectOnlyScript()
	{
		return false;
	}
}
