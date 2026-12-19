//------------------------------------------------------------------------------------------------
//! Represents a capturable town, outpost, resource, or military base
enum EAGMZoneType
{
	TOWN,
	OUTPOST,
	RESOURCE,
	MILITARY_BASE
}

//! One garrison tier: used when the war level is at or above m_iMinWarLevel.
//! The tier with the highest matching m_iMinWarLevel wins.
[BaseContainerProps()]
class AGM_GarrisonTier
{
	[Attribute("1", UIWidgets.Slider, "Minimum war level for this tier", "1 10 1")]
	int m_iMinWarLevel;

	[Attribute("", UIWidgets.ResourcePickerThumbnail, "Group (or composition) prefabs for this tier", "et")]
	ref array<ResourceName> m_aGroupPrefabs;

	[Attribute("2", UIWidgets.Slider, "Number of groups spawned at this tier", "0 12 1")]
	int m_iGroups;
}

class AGM_ZoneControllerClass : ScriptComponentClass
{
}

class AGM_ZoneController : ScriptComponent
{
	protected static const int MAX_REGISTER_ATTEMPTS = 20;

	[Attribute("0", UIWidgets.ComboBox, "Type of location", "", ParamEnumArray.FromEnum(EAGMZoneType))]
	protected EAGMZoneType m_eZoneType;

	[Attribute("Outpost Name", UIWidgets.EditBox, "Display name for this zone (must be unique, used as the save key)")]
	protected string m_sZoneName;

	[Attribute("0", UIWidgets.CheckBox, "Does the Rebel faction currently own this zone?")]
	[RplProp()]
	protected bool m_bOwnedByRebels;

	[Attribute("150", UIWidgets.EditBox, "Capture radius in meters")]
	protected float m_fCaptureRadius;

	[Attribute("600", UIWidgets.EditBox, "Distance in meters at which garrisons activate")]
	protected float m_fActivationRadius;

	[Attribute("5000", UIWidgets.EditBox, "Polling interval in milliseconds")]
	protected int m_iCheckIntervalMs;

	[Attribute("FIA", UIWidgets.EditBox, "Rebel faction key in FactionManager")]
	protected string m_sRebelFactionKey;

	[Attribute("USSR", UIWidgets.EditBox, "Occupier faction key in FactionManager")]
	protected string m_sOccupierFactionKey;

	[Attribute("", UIWidgets.ResourcePickerThumbnail, "Group prefabs used for garrisons", "et")]
	protected ref array<ResourceName> m_aGarrisonGroupPrefabs;

	[Attribute("2", UIWidgets.Slider, "Number of groups to spawn for garrison (used when no tier matches)", "0 10 1")]
	protected int m_iDesiredGroups;

	[Attribute("", UIWidgets.Object, "Garrison tiers by war level. Overrides the fields above when one matches.")]
	protected ref array<ref AGM_GarrisonTier> m_aGarrisonTiers;

	[RplProp()]
	protected bool m_bDiscovered;

	protected IEntity m_OwnerEntity;
	protected bool m_bGarrisonSpawned;
	protected ref array<IEntity> m_aSpawnedGroups = {};

	// Scratch values used by the sphere query
	protected Faction m_RebelFaction;
	protected Faction m_OccupierFaction;
	protected int m_iRebelCount;
	protected int m_iOccupierCount;

	protected int m_iRegisterAttempts;

	//------------------------------------------------------------------------------------------------
	override void OnPostInit(IEntity owner)
	{
		super.OnPostInit(owner);

		// Do nothing while editing in the World Editor
		if (!GetGame().InPlayMode())
			return;

		m_OwnerEntity = owner;

		if (m_fCaptureRadius <= 0)
			m_fCaptureRadius = 150;

		if (m_fActivationRadius < m_fCaptureRadius)
			m_fActivationRadius = m_fCaptureRadius * 2;

		if (m_iCheckIntervalMs < 1000)
			m_iCheckIntervalMs = 5000;

		TryRegister();

		if (IsServerAuthority())
			GetGame().GetCallqueue().CallLater(EvaluateZoneTick, m_iCheckIntervalMs, true);
	}

	//------------------------------------------------------------------------------------------------
	//! The game mode may not exist yet when this component initializes, so retry for a while
	protected void TryRegister()
	{
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (gm)
		{
			gm.RegisterZone(this);
			return;
		}

		m_iRegisterAttempts++;
		if (m_iRegisterAttempts >= MAX_REGISTER_ATTEMPTS)
		{
			Print(string.Format("[GuerrillaMod] Zone '%1' could not find AGM_GuerrillaGameMode to register with.", m_sZoneName), LogLevel.ERROR);
			return;
		}

		GetGame().GetCallqueue().CallLater(TryRegister, 500, false);
	}

	//------------------------------------------------------------------------------------------------
	override void OnDelete(IEntity owner)
	{
		if (GetGame() && GetGame().GetCallqueue())
		{
			GetGame().GetCallqueue().Remove(EvaluateZoneTick);
			GetGame().GetCallqueue().Remove(TryRegister);
		}

		DespawnGarrison();
		super.OnDelete(owner);
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsServerAuthority()
	{
		return Replication.IsServer();
	}

	//------------------------------------------------------------------------------------------------
	protected void EvaluateZoneTick()
	{
		if (!m_OwnerEntity || !IsServerAuthority())
			return;

		BaseWorld world = m_OwnerEntity.GetWorld();
		if (!world)
			return;

		vector center = m_OwnerEntity.GetOrigin();
		bool playerNear = IsAnyPlayerNear(center);

		if (playerNear && !m_bDiscovered)
		{
			m_bDiscovered = true;
			Replication.BumpMe();
		}

		// Occupiers only garrison zones they still own
		if (playerNear && !m_bGarrisonSpawned && !m_bOwnedByRebels)
		{
			SpawnGarrison(center);

			// Give the freshly spawned garrison a tick before judging capture
			if (m_bGarrisonSpawned)
				return;
		}
		else if (!playerNear && m_bGarrisonSpawned)
		{
			DespawnGarrison();
		}

		CountCharactersInCaptureRadius(world, center);

		if (m_iRebelCount > 0 && m_iOccupierCount == 0 && !m_bOwnedByRebels)
			SetRebelOwnership(true);
		else if (m_iOccupierCount > 0 && m_iRebelCount == 0 && m_bOwnedByRebels)
			SetRebelOwnership(false);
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
	//! Counts living players AND AI of each faction inside the capture radius
	protected void CountCharactersInCaptureRadius(BaseWorld world, vector center)
	{
		m_iRebelCount = 0;
		m_iOccupierCount = 0;

		FactionManager factionMgr = GetGame().GetFactionManager();
		if (!factionMgr)
			return;

		m_RebelFaction = factionMgr.GetFactionByKey(m_sRebelFactionKey);
		m_OccupierFaction = factionMgr.GetFactionByKey(m_sOccupierFactionKey);

		world.QueryEntitiesBySphere(center, m_fCaptureRadius, QueryAddCharacter);
	}

	//------------------------------------------------------------------------------------------------
	protected bool QueryAddCharacter(IEntity ent)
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

		Faction f = affiliation.GetAffiliatedFaction();
		if (!f)
			return true;

		if (f == m_RebelFaction)
			m_iRebelCount++;
		else if (f == m_OccupierFaction)
			m_iOccupierCount++;

		return true; // keep querying
	}

	//------------------------------------------------------------------------------------------------
	protected void SpawnGarrison(vector center)
	{
		array<ResourceName> prefabs;
		int groupCount;
		ResolveGarrisonForWarLevel(prefabs, groupCount);

		if (!prefabs || prefabs.IsEmpty() || groupCount <= 0)
			return;

		BaseWorld world = m_OwnerEntity.GetWorld();
		if (!world)
			return;

		int spawned = 0;
		for (int i = 0; i < groupCount; i++)
		{
			int prefabIndex = Math.RandomInt(0, prefabs.Count());
			ResourceName groupPrefab = prefabs[prefabIndex];
			if (groupPrefab.IsEmpty())
				continue;

			Resource res = Resource.Load(groupPrefab);
			if (!res || !res.IsValid())
				continue;

			float angle = ((Math.PI * 2) / groupCount) * i;
			float radius = Math.RandomFloat(15.0, Math.Max(20.0, m_fCaptureRadius * 0.6));
			vector spawnPos = center + Vector(Math.Cos(angle) * radius, 0, Math.Sin(angle) * radius);
			spawnPos[1] = world.GetSurfaceY(spawnPos[0], spawnPos[2]);

			EntitySpawnParams spawnParams = new EntitySpawnParams();
			spawnParams.TransformMode = ETransformMode.WORLD;
			Math3D.MatrixIdentity4(spawnParams.Transform);
			spawnParams.Transform[3] = spawnPos;

			IEntity groupEnt = GetGame().SpawnEntityPrefab(res, world, spawnParams);
			if (groupEnt)
			{
				m_aSpawnedGroups.Insert(groupEnt);
				spawned++;
			}
		}

		m_bGarrisonSpawned = spawned > 0;
		Print(string.Format("[GuerrillaMod] Spawned %1 garrison groups at '%2'", spawned, m_sZoneName));
	}

	//------------------------------------------------------------------------------------------------
	//! Picks the garrison for the current war level. Bases and outposts get extra groups.
	protected void ResolveGarrisonForWarLevel(out array<ResourceName> prefabs, out int groupCount)
	{
		prefabs = m_aGarrisonGroupPrefabs;
		groupCount = m_iDesiredGroups;

		int warLevel = 1;
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (gm)
			warLevel = gm.GetWarLevel();

		AGM_GarrisonTier best;
		if (m_aGarrisonTiers)
		{
			foreach (AGM_GarrisonTier tier : m_aGarrisonTiers)
			{
				if (!tier || tier.m_iMinWarLevel > warLevel)
					continue;

				if (!best || tier.m_iMinWarLevel > best.m_iMinWarLevel)
					best = tier;
			}
		}

		if (best && best.m_aGroupPrefabs && !best.m_aGroupPrefabs.IsEmpty())
		{
			prefabs = best.m_aGroupPrefabs;
			groupCount = best.m_iGroups;
		}

		if (m_eZoneType == EAGMZoneType.MILITARY_BASE)
			groupCount += 2;
		else if (m_eZoneType == EAGMZoneType.OUTPOST)
			groupCount += 1;
	}

	//------------------------------------------------------------------------------------------------
	protected void DespawnGarrison()
	{
		foreach (IEntity groupEnt : m_aSpawnedGroups)
		{
			if (groupEnt)
				SCR_EntityHelper.DeleteEntityAndChildren(groupEnt);
		}

		m_aSpawnedGroups.Clear();
		m_bGarrisonSpawned = false;
	}

	//------------------------------------------------------------------------------------------------
	//! Used when loading a save. Does NOT notify the game mode (no rewards, no re-save).
	void ApplySavedOwnership(bool owned)
	{
		m_bOwnedByRebels = owned;
		Replication.BumpMe();

		if (owned)
			DespawnGarrison();
	}

	//------------------------------------------------------------------------------------------------
	void SetRebelOwnership(bool owned)
	{
		if (m_bOwnedByRebels == owned)
			return;

		m_bOwnedByRebels = owned;
		Replication.BumpMe();

		// A captured zone should lose its occupier garrison
		if (owned)
			DespawnGarrison();

		string factionName = "Occupier";
		if (owned)
			factionName = "Rebels";

		Print(string.Format("[GuerrillaMod] Zone '%1' captured by %2", m_sZoneName, factionName));

		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (gm)
			gm.OnZoneOwnershipChanged(this, owned);
	}

	//------------------------------------------------------------------------------------------------
	void ApplySavedDiscovered(bool discovered)
	{
		m_bDiscovered = discovered;
		Replication.BumpMe();
	}

	//------------------------------------------------------------------------------------------------
	bool IsDiscoveredRaw() { return m_bDiscovered; }

	//------------------------------------------------------------------------------------------------
	//! Map code should call this: with fog of war on, a zone shows only once scouted or captured
	bool IsVisibleToRebels()
	{
		AGM_GuerrillaGameMode gm = AGM_GuerrillaGameMode.GetGuerrillaInstance();
		if (!gm || !gm.IsFogOfWar())
			return true;

		return m_bDiscovered || m_bOwnedByRebels;
	}

	//------------------------------------------------------------------------------------------------
	bool IsOwnedByRebels() { return m_bOwnedByRebels; }
	string GetZoneName() { return m_sZoneName; }
	EAGMZoneType GetZoneType() { return m_eZoneType; }
}
