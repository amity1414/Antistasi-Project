//------------------------------------------------------------------------------------------------
//! Lightweight roadblock: place this on an entity sitting on a road. When players approach it
//! spawns a composition and guards chosen by war level, and pays out when cleared.
//! Reuses AGM_GarrisonTier (defined in AGM_ZoneController.c) for the per-war-level setup.
class AGM_RoadblockControllerClass : ScriptComponentClass
{
}

class AGM_RoadblockController : ScriptComponent
{
	[Attribute("", UIWidgets.Object, "Roadblock tiers by war level (highest matching min war level wins)")]
	protected ref array<ref AGM_GarrisonTier> m_aTiers;

	[Attribute("400", UIWidgets.EditBox, "Distance in meters at which the roadblock spawns")]
	protected float m_fActivationRadius;

	[Attribute("40", UIWidgets.EditBox, "Radius in meters checked for living occupiers to decide if it is cleared")]
	protected float m_fClearRadius;

	[Attribute("5000", UIWidgets.EditBox, "Polling interval in milliseconds")]
	protected int m_iCheckIntervalMs;

	[Attribute("USSR", UIWidgets.EditBox, "Occupier faction key in FactionManager")]
	protected string m_sOccupierFactionKey;

	[Attribute("100", UIWidgets.EditBox, "Funds awarded when cleared")]
	protected int m_iClearRewardFunds;

	[Attribute("0", UIWidgets.EditBox, "Minutes until a cleared roadblock returns (0 = never)")]
	protected int m_iRespawnMinutes;

	protected IEntity m_OwnerEntity;
	protected bool m_bActive;
	protected bool m_bCleared;
	protected float m_fClearedAtMs;
	protected ref array<IEntity> m_aSpawned = {};

	protected Faction m_OccupierFaction;
	protected int m_iOccupierCount;

	//------------------------------------------------------------------------------------------------
	override void OnPostInit(IEntity owner)
	{
		super.OnPostInit(owner);

		if (!GetGame().InPlayMode() || !Replication.IsServer())
			return;

		m_OwnerEntity = owner;

		if (m_fActivationRadius < 50)
			m_fActivationRadius = 400;

		if (m_fClearRadius <= 0)
			m_fClearRadius = 40;

		if (m_iCheckIntervalMs < 1000)
			m_iCheckIntervalMs = 5000;

		GetGame().GetCallqueue().CallLater(Tick, m_iCheckIntervalMs, true);
	}

	//------------------------------------------------------------------------------------------------
	override void OnDelete(IEntity owner)
	{
		if (GetGame() && GetGame().GetCallqueue())
			GetGame().GetCallqueue().Remove(Tick);

		Despawn();
		super.OnDelete(owner);
	}

	//------------------------------------------------------------------------------------------------
	protected void Tick()
	{
		if (!m_OwnerEntity)
			return;

		if (m_bCleared)
		{
			if (m_iRespawnMinutes <= 0)
				return;

			float now = GetGame().GetWorld().GetWorldTime();
			if (now - m_fClearedAtMs < m_iRespawnMinutes * 60000.0)
				return;

			m_bCleared = false;
		}

		vector center = m_OwnerEntity.GetOrigin();
		bool playerNear = IsAnyPlayerNear(center);

		if (playerNear && !m_bActive)
		{
			Spawn();

			// Give the freshly spawned guards a tick before judging "cleared"
			if (m_bActive)
				return;
		}
		else if (!playerNear && m_bActive)
		{
			Despawn();
			return;
		}

		if (!m_bActive)
			return;

		CountOccupiers(center);
		if (m_iOccupierCount == 0)
			OnCleared();
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsAnyPlayerNear(vector center)
	{
		array<int> playerIds = {};
		GetGame().GetPlayerManager().GetPlayers(playerIds);

		foreach (int playerId : playerIds)
		{
			IEntity controlled = GetGame().GetPlayerManager().GetPlayerControlledEntity(playerId);
			if (!controlled)
				continue;

			if (vector.Distance(center, controlled.GetOrigin()) <= m_fActivationRadius)
				return true;
		}

		return false;
	}

	//------------------------------------------------------------------------------------------------
	protected AGM_GarrisonTier PickTier()
	{
		int warLevel = 1;
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (gm)
			warLevel = gm.GetWarLevel();

		AGM_GarrisonTier best;
		if (!m_aTiers)
			return best;

		foreach (AGM_GarrisonTier tier : m_aTiers)
		{
			if (!tier || tier.m_iMinWarLevel > warLevel)
				continue;

			if (!best || tier.m_iMinWarLevel > best.m_iMinWarLevel)
				best = tier;
		}

		return best;
	}

	//------------------------------------------------------------------------------------------------
	protected void Spawn()
	{
		AGM_GarrisonTier tier = PickTier();
		if (!tier || !tier.m_aGroupPrefabs || tier.m_aGroupPrefabs.IsEmpty() || tier.m_iGroups <= 0)
			return;

		BaseWorld world = m_OwnerEntity.GetWorld();
		if (!world)
			return;

		vector transform[4];
		m_OwnerEntity.GetWorldTransform(transform);

		int spawned = 0;
		for (int i = 0; i < tier.m_iGroups; i++)
		{
			ResourceName prefab = tier.m_aGroupPrefabs[Math.RandomInt(0, tier.m_aGroupPrefabs.Count())];
			if (prefab.IsEmpty())
				continue;

			Resource res = Resource.Load(prefab);
			if (!res || !res.IsValid())
				continue;

			// First prefab sits on the roadblock marker; extras are scattered a little around it
			vector pos = transform[3];
			if (i > 0)
			{
				float angle = Math.RandomFloat(0, Math.PI * 2);
				float dist = Math.RandomFloat(4, 12);
				pos = pos + Vector(Math.Cos(angle) * dist, 0, Math.Sin(angle) * dist);
				pos[1] = world.GetSurfaceY(pos[0], pos[2]);
			}

			EntitySpawnParams spawnParams = new EntitySpawnParams();
			spawnParams.TransformMode = ETransformMode.WORLD;
			for (int axis = 0; axis < 3; axis++)
				spawnParams.Transform[axis] = transform[axis];
			spawnParams.Transform[3] = pos;

			IEntity ent = GetGame().SpawnEntityPrefab(res, world, spawnParams);
			if (ent)
			{
				m_aSpawned.Insert(ent);
				spawned++;
			}
		}

		m_bActive = spawned > 0;
	}

	//------------------------------------------------------------------------------------------------
	protected void Despawn()
	{
		foreach (IEntity ent : m_aSpawned)
		{
			if (ent)
				SCR_EntityHelper.DeleteEntityAndChildren(ent);
		}

		m_aSpawned.Clear();
		m_bActive = false;
	}

	//------------------------------------------------------------------------------------------------
	protected void CountOccupiers(vector center)
	{
		m_iOccupierCount = 0;

		FactionManager factionMgr = GetGame().GetFactionManager();
		if (!factionMgr)
			return;

		m_OccupierFaction = factionMgr.GetFactionByKey(m_sOccupierFactionKey);
		if (!m_OccupierFaction)
			return;

		m_OwnerEntity.GetWorld().QueryEntitiesBySphere(center, m_fClearRadius, QueryAddOccupier);
	}

	//------------------------------------------------------------------------------------------------
	protected bool QueryAddOccupier(IEntity ent)
	{
		SCR_ChimeraCharacter character = SCR_ChimeraCharacter.Cast(ent);
		if (!character)
			return true;

		CharacterControllerComponent controller = character.GetCharacterController();
		if (!controller || controller.GetLifeState() != ECharacterLifeState.ALIVE)
			return true;

		FactionAffiliationComponent affiliation = FactionAffiliationComponent.Cast(character.FindComponent(FactionAffiliationComponent));
		if (!affiliation)
			return true;

		if (affiliation.GetAffiliatedFaction() == m_OccupierFaction)
			m_iOccupierCount++;

		return true;
	}

	//------------------------------------------------------------------------------------------------
	protected void OnCleared()
	{
		m_bCleared = true;
		m_fClearedAtMs = GetGame().GetWorld().GetWorldTime();
		Despawn();

		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (gm && m_iClearRewardFunds > 0)
			gm.AddFunds(m_iClearRewardFunds);

		Print("[GuerrillaMod] Roadblock cleared.");
	}
}
